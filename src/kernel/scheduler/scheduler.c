#include "paging.h"
#include <pmm.h>
#include <bootinfo.h>
#include <fb.h>
#include <tty.h>
#include <vfs.h>
#include <kprint.h>
#include <context.h>
#include <stdbool.h>
#include <task.h>
#include <scheduler.h>
#include <stdint.h>
#include <colors.h>
#include <stddef.h>
#include <proc.h>
#include <string.h>
#include <heap.h>
#include <atomic.h>
#include <spinlock.h>
#include <panic.h>
#include <gdt.h>
#include <config_kernel.h>
#include <storage.h>
#include <fat12.h>
#include <ramfs.h>
#include <devfs.h>
#include <partition.h>
#include <fat32.h>
#include <tsc.h>

static volatile bool scheduler_ready = false;

static uint64_t next_ngid = 1;

static struct task **tasks = NULL;

static size_t task_capacity = 0;
static size_t task_count = 0;

static struct task *current = 0;
static struct task *ready_queue = 0;
static spinlock_t scheduler_lock = SPINLOCK_INIT;

static int dns_sent = 0;
static int ping_sent = 0;
static uint8_t resolved[4];

extern char __user_start[];
extern char __user_text_end[];

extern void enter_user_mode(uint64_t rip, uint64_t rsp, uint64_t kernel_stack_top) __attribute__((noreturn));
extern void task_user_trampoline(void);
extern void entry_usr(void);

static uint64_t scheduler_alloc_ngid(void) {
    return __atomic_fetch_add(&next_ngid, 1, __ATOMIC_RELAXED);
}

size_t scheduler_get_task_count(void) {
    return task_count;
}

size_t scheduler_get_task_capacity(void) {
    return task_capacity;
}

struct task *scheduler_get_task(size_t index) {
    if (index >= task_capacity) {
        return NULL;
    }

    return tasks[index];
}

void scheduler_init(void) {
    scheduler_ready = false;

    tasks = kmalloc(INITIAL_TASK_CAPACITY * sizeof(*tasks));

    if (!tasks) {
        panic("Scheduler: Cannot allocate task table");

        for (;;) {
            __asm__ volatile("cli; hlt");
        }
    }

    memset(tasks, 0, INITIAL_TASK_CAPACITY * sizeof(*tasks));

    task_capacity = INITIAL_TASK_CAPACITY;
    task_count = 0;
    current = NULL;
    ready_queue = NULL;
}

static void enqueue_locked(struct task *task) {
    task->state = TASK_READY;
    task->next = NULL;

    if (!ready_queue) {
        ready_queue = task;
        return;
    }

    struct task *t = ready_queue;
    while (t->next) {
        t = t->next;
    }

    t->next = task;
}

static struct task *dequeue_locked(void) {
    struct task *task = ready_queue;

    if (!task) {
        return NULL;
    }

    ready_queue = task->next;
    task->next = NULL;

    return task;
}

static void scheduler_activate_task(struct task *task) {
    if (!task) {
        return;
    }

    if (task->type == TASK_USER) {
        if (!task->cr3) {
            panic("Scheduler: User task has no CR3!\n");
            return;
        }

        paging_switch_address_space(task->cr3);
    } else {
        paging_switch_address_space(0);
    }

    tss_set_kernel_stack(task->kernel_stack + task->kernel_stack_size);
}

static void scheduler_switch_next(void) {
    irq_flags_t flags;
    struct task *prev;
    struct task *next;

    spin_lock_irqsave(&scheduler_lock, flags);

    prev = current;

    if (prev) {
        enqueue_locked(prev);
    }

    next = dequeue_locked();

    if (!next) {
        if (prev) {
            prev->state = TASK_RUNNING;
        }

        spin_unlock_irqrestore(&scheduler_lock, flags);
        return;
    }

    current = next;
    next->state = TASK_RUNNING;

    if (prev && prev != next) {
        prev->voluntary_ctxt_switches++;
    }

    spin_unlock(&scheduler_lock);

    if (prev != next) {
        scheduler_activate_task(next);
        context_switch(prev, next);
    }

    local_irq_restore(flags);
}

void schedule(void) {
    scheduler_switch_next();
}

void yield(void) {
    scheduler_switch_next();
}

static void scheduler_preempt(void) {
    irq_flags_t flags;
    struct task *prev;
    struct task *next;

    spin_lock_irqsave(&scheduler_lock, flags);

    prev = current;

    if (!prev) {
        next = dequeue_locked();

        if (next) {
            current = next;
            next->state = TASK_RUNNING;
        }

        spin_unlock_irqrestore(&scheduler_lock, flags);

        if (next) {
            scheduler_activate_task(next);
            context_switch(NULL, next);
        }

        return;
    }

    if (!ready_queue) {
        spin_unlock_irqrestore(&scheduler_lock, flags);
        return;
    }

    enqueue_locked(prev);
    next = dequeue_locked();

    current = next;
    next->state = TASK_RUNNING;
    prev->nonvoluntary_ctxt_swichtes++;

    spin_unlock_irqrestore(&scheduler_lock, flags);

    scheduler_activate_task(next);
    context_switch(prev, next);
}

void scheduler_tick(void) {
    if (!scheduler_ready) {
        return;
    }

    scheduler_preempt();
}

__attribute__((noreturn))
void task_exit(void) {
    irq_flags_t flags;

    spin_lock_irqsave(&scheduler_lock, flags);

    struct task *old = current;
    struct task *next = dequeue_locked();

    if (!old) {
        spin_unlock_irqrestore(&scheduler_lock, flags);

        for (;;) {
            __asm__ volatile("cli; hlt");
        }
    }

    old->state = TASK_ZOMBIE;

    if (!next) {
        current = NULL;
        spin_unlock_irqrestore(&scheduler_lock, flags);

        for (;;) {
            __asm__ volatile("cli; hlt");
        }
    }

    current = next;
    next->state = TASK_RUNNING;

    spin_unlock(&scheduler_lock);

    scheduler_activate_task(next);
    context_switch(old, next);

    for (;;) {
        __asm__ volatile("cli; hlt");
    }
}

static int scheduler_grow_task_table(void) {
    size_t new_capacity = task_capacity ? task_capacity * 2 : INITIAL_TASK_CAPACITY;

    if (new_capacity < task_capacity ||
        new_capacity > SIZE_MAX / sizeof(*tasks)) {
        return -1;
    }

    struct task **new_tasks = kmalloc(new_capacity * sizeof(*new_tasks));

    if (!new_tasks) {
        return -1;
    }

    memset(new_tasks, 0, new_capacity * sizeof(*new_tasks));

    memcpy(new_tasks, tasks, task_capacity * sizeof(*tasks));

    kfree(tasks);

    tasks = new_tasks;
    task_capacity = new_capacity;

    return 0;
}

void scheduler_reap_zombies(void) {
    irq_flags_t flags;

    for (size_t i = 0; i < task_capacity; i++) {
        spin_lock_irqsave(&scheduler_lock, flags);

        struct task *task = tasks[i];

        if (!task || task->state != TASK_ZOMBIE || task == current) {
            spin_unlock_irqrestore(&scheduler_lock, flags);
            continue;
        }

        void *stack = (void *)(uintptr_t)task->kernel_stack;
        task->kernel_stack = 0;
        task->rsp = 0;

        spin_unlock_irqrestore(&scheduler_lock, flags);

        fd_destroy_task(task);

        if (stack) {
            kfree(stack);
        }

        spin_lock_irqsave(&scheduler_lock, flags);

        task->state = TASK_UNUSED;

        if (task_count > 0) {
            task_count--;
        }

        spin_unlock_irqrestore(&scheduler_lock, flags);
    }
}

struct task *current_task_get(void) {
    return current;
}

static struct scheduler_ops ops = {
    .init = scheduler_init,
    .schedule = schedule,
    .current_task = current_task_get,
};

static struct task *scheduler_alloc_task_slot(void) {
    for (size_t i = 0; i < task_capacity; i++) {
        if (tasks[i] && tasks[i]->state == TASK_UNUSED) {
            struct task *task = tasks[i];

            memset(task, 0, sizeof(*task));
            task->id = i;
            task->state = TASK_UNUSED;

            return task;
        }

        if (!tasks[i]) {
            struct task *task = kmalloc(sizeof(*task));

            if (!task) {
                return NULL;
            }

            memset(task, 0, sizeof(*task));
            task->id = i;
            task->state = TASK_UNUSED;

            tasks[i] = task;
            return task;
        }
    }

    size_t old_capacity = task_capacity;

    if (scheduler_grow_task_table() != 0) {
        return NULL;
    }

    struct task *task = kmalloc(sizeof(*task));

    if (!task) {
        return NULL;
    }

    memset(task, 0, sizeof(*task));
    task->id = old_capacity;
    task->state = TASK_UNUSED;

    tasks[old_capacity] = task;

    return task;
}

bool task_kernel_stack_create(struct task *task, size_t size) {
    if (!task || size == 0)
        return false;

    if (size > SIZE_MAX - (PAGE_SIZE - 1)) {
        return false;
    }

    size = (size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    void *stack = kmalloc(size);

    if (!stack) {
        return false;
    }

    memset(stack, 0, size);

    task->kernel_stack = (uint64_t)(uintptr_t)stack;
    task->kernel_stack_size = size;

    return true;
}

struct task *task_create_name(task_entry_t entry, const char *name) {
    if (!entry) {
        return NULL;
    }

    struct task *task = scheduler_alloc_task_slot();
    if (!task) {
        return NULL;
    }

    task->tgid = task->id;
    task->state = TASK_READY;
    task->entry = entry;
    task->next = NULL;

    task->parent_id = current ? current->id : 0;
    task->uid = current ? current->uid : 0;
    task->gid = current ? current->gid : 0;
    task->umask = current ? current->umask : 0022;

    task->ngid = scheduler_alloc_ngid();
    task->voluntary_ctxt_switches = 0;
    task->nonvoluntary_ctxt_swichtes = 0;

    if (name) {
        strncpy(task->name, name, sizeof(task->name) - 1);
    } else {
        strncpy(task->name, "unknown", sizeof(task->name) - 1);
    }

    task->name[sizeof(task->name) - 1] = '\0';

    size_t stack_size = 32 * 1024;

    if (!task_kernel_stack_create(task, stack_size)) {
        task->state = TASK_UNUSED;
        return NULL;
    }

    uint8_t *stack = (uint8_t *)task->kernel_stack;

    uint64_t *sp = (uint64_t *)(stack + task->kernel_stack_size);

    *(--sp) = (uint64_t)task->entry;
    *(--sp) = (uint64_t)task_trampoline;

    *(--sp) = 0x2; // rflags
    *(--sp) = 0; // rbx
    *(--sp) = 0; // rbp
    *(--sp) = 0; // r12
    *(--sp) = 0; // r13
    *(--sp) = 0; // r14
    *(--sp) = 0; // r15

    task->rsp = (uint64_t)sp;

    irq_flags_t flags;
    spin_lock_irqsave(&scheduler_lock, flags);

    enqueue_locked(task);
    task_count++;

    spin_unlock_irqrestore(&scheduler_lock, flags);

    return task;
}

struct task *task_create_user(task_entry_t entry, const char *name, uint64_t uid, uint64_t gid, uint16_t umask) {
    if (!entry) {
        return NULL;
    }

    struct task *task = scheduler_alloc_task_slot();

    if (!task) {
        return NULL;
    }

    task->type = TASK_USER;
    task->state = TASK_UNUSED;

    task->tgid = task->id;
    task->entry = entry;
    task->next = NULL;

    task->parent_id = current ? current->id : 0;
    task->uid = uid;
    task->gid = gid;
    task->umask = umask;
    task->ngid = scheduler_alloc_ngid();

    task->user_rip = (uint64_t)(uintptr_t)entry;

    if (name) {
        strncpy(task->name, name, sizeof(task->name) - 1);
    } else {
        strncpy(task->name, "user", sizeof(task->name) - 1);
    }

    task->name[sizeof(task->name) - 1] = '\0';

    if (task->user_rip < (uint64_t)__user_start ||
        task->user_rip >= (uint64_t)__user_text_end) {
        task->state = TASK_UNUSED;
        return NULL;
    }

    task->cr3 = address_space_create();

    if (!task->cr3) {
        task->state = TASK_UNUSED;
        return NULL;
    }

    if (!task_user_code_prepare(task)) {
        task->state = TASK_UNUSED;
        return NULL;
    }

    if (!user_stack_create(task, USER_STACK_TOP, USER_STACK_SIZE)) {
        task->state = TASK_UNUSED;
        return NULL;
    }

    if (!task_kernel_stack_create(task, 32 * 1024)) {
        task->state = TASK_UNUSED;
        return NULL;
    }

    task->user_mem.initialized = true;

    uint8_t *stack = (uint8_t *)(uintptr_t)task->kernel_stack;

    uint64_t *sp = (uint64_t *)(stack + task->kernel_stack_size);

    *(--sp) = (uint64_t)(uintptr_t)task;
    *(--sp) = (uint64_t)(uintptr_t)task_user_trampoline;

    *(--sp) = 0x2; // rflags
    *(--sp) = 0; // rbx
    *(--sp) = 0; // rbp
    *(--sp) = 0; // r12
    *(--sp) = 0; // r13
    *(--sp) = 0; // r14
    *(--sp) = 0; // r15

    task->rsp = (uint64_t)(uintptr_t)sp;

    irq_flags_t flags;

    spin_lock_irqsave(&scheduler_lock, flags);

    enqueue_locked(task);
    task_count++;

    spin_unlock_irqrestore(&scheduler_lock, flags);

    return task;
}

struct task *task_create(task_entry_t entry) {
    return task_create_name(entry, "unknown");
}

void systemmanager() {
    // Devfs
    vfs_register(&devfs);
    vfs_node_t *dev_dir = vfs_mkdir(vfs_root, "dev");
    if (!dev_dir) {
        log_error("Failed to create /dev!\n");
        return;
    }

    if (!vfs_mount("/dev", "devfs")) {
        log_error("Failed to mount DevFS");
        return;
    }

    devfs_init();
    log_kernel("DevFS mounted!\n");

    // tmp fs
    vfs_register(&ramfs_fs);
    vfs_mkdir(vfs_root, "tmp");
    vfs_mount("/tmp", "ramfs");
    log_kernel("TmpFS mounted!\n");

    // Root
    vfs_register(&fat32_fs);

    if (g_root_partition) {
        char device_path_root[64];
        snprintf(device_path_root, sizeof(device_path_root), "/dev/%s", g_root_partition->block.name);

        if (fat32_mount(device_path_root, "/")) {
            log_kernel("FAT32 mount successful!\n");
        } else {
            log_error("FAT32 mount failed!\n");
        }
    } else {
        log_error("No root partition, FAT32 skipped!\n");
    }

    // Boot
    vfs_mkdir(vfs_root, "boot");
    vfs_register(&fat12_fs);

    if (g_boot_partition) {
        char device_path_boot[64];
        snprintf(device_path_boot, sizeof(device_path_boot), "/dev/%s", g_boot_partition->block.name);

        if (fat12_mount(device_path_boot, "/boot")) {
            log_kernel("FAT12 mount successful!\n");
        } else {
            log_error("FAT12 mount failed!\n");
        }
    } else {
        log_error("No boot partition, FAT12 skipped!\n");
    }

    proc_init();

    while (1) {
        scheduler_reap_zombies();
        yield();
    }
}

void shell_start() {
    while (1) {
        shell_run();
        yield();
    }
}

void cursor_task(void) {
    while (1) {
        if (boot_info->video_mode == VIDEO_MODE_FB) {
            for (int i = 0; i < 5; i++) {
                fb_cursor_tick();
            }
        }

        yield();
    }
}

void tty_task(void) {
    while (1) {
        if (tty_active == true) {
            tty_proccess_pending_switch();
        }

        yield();
    }
}

void log_task(void) {
    log_run();

    logs_ready = true;

    while (1) {
        yield();
    }
}

void SystemModuleLauncher(void) {
    log_kernel("Launcher: start\n");

    bool saw_shell = false;
    bool saw_logs = false;

    while (!shell_ready || !logs_ready) {
        if (shell_ready && !saw_shell) {
            saw_shell = true;
            log_kernel("Launcher: shell ready\n");
        }

        if (logs_ready && !saw_logs) {
            saw_logs = true;
            log_kernel("Launcher: logs ready\n");
        }

        yield();
    }

    log_kernel("Launcher: apply\n");
    autostart_apply();

    while (1) {
        yield();
    }
}

__attribute__((noreturn))
void task_enter_user(struct task *task) {
    if (!task || task != current_task_get() || task->type != TASK_USER || !task->cr3 || !task->user_mem.initialized) {
        panic("Invalid user task entry");

        for (;;) {
            asm volatile("cli; hlt");
        }
    }

    uint64_t kernel_stack_top = task->kernel_stack + task->kernel_stack_size;

    tss_set_kernel_stack(kernel_stack_top);

    enter_user_mode(task->user_rip, task->user_rsp, kernel_stack_top);
}

void scheduler_start(void) {
    log_kernel("Scheduler loaded!\n");
    register_scheduler(&ops);

    scheduler_init();

    task_create_name(systemmanager, "SystemManager");
    task_create_name(SystemModuleLauncher, "SystemModuleLauncher");
    task_create_name(shell_start, "Shell");
    task_create_name(cursor_task, "Cursor");
    task_create_name(tty_task, "TTY");
    task_create_name(log_task, "SystemLogs");

    struct task *user = task_create_user(entry_usr, "UserSpace", 1000, 1000, 0022);

    if (!user) {
        log_error("Failed to create User Task!\n");
    } else {
        log_kernel("User Task created!\n");
    }

    scheduler_ready = true;
}

_Static_assert(offsetof(struct task, rsp) == 0x10, "struct task: rsp offset mismatch");