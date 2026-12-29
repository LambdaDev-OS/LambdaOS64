#include <cpu.h>
#include <vfs.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <proc.h>
#include <colors.h>
#include <scheduler.h>
#include <task.h>
#include <kprint.h>
#include <heap.h>
#include <string.h>
#include <tsc.h>
#include <proc.h>
#include <fd.h>
#include <mem.h>

typedef enum {
    PROC_ROOT,
    PROC_UPTIME,
    PROC_MEMINFO,
    PROC_CPUINFO,
    PROC_TASK_DIR,
    PROC_TASK_STATUS,
    PROC_TASK_CMDLINE,
    PROC_SELF,
    PROC_FD_DIR
} proc_type_t;

typedef struct {
    proc_type_t type;
    struct task *task;
} proc_node_t;

static uint64_t boot_tsc = 0;
static vfs_node_t* proc_root = NULL;

static vfs_node_t *proc_add_node(vfs_node_t *parent, const char *name, bool is_dir, proc_type_t type, struct task *task) {
    vfs_node_t *node = kmalloc(sizeof(vfs_node_t));

    if (!node) {
        return NULL;
    }

    memset(node, 0, sizeof(vfs_node_t));

    node->name = strdup(name);

    if (!node->name) {
        kfree(node);
        return NULL;
    }

    node->is_dir = is_dir;
    node->parent = parent;
    node->fs = parent->fs;

    proc_node_t *internal = kmalloc(sizeof(proc_node_t));

    if (!internal) {
        kfree(node->name);
        kfree(node);
        return NULL;
    }

    internal->type = type;
    internal->task = task;

    node->internal = internal;

    node->next = parent->children;
    parent->children = node;

    return node;
}

static void *proc_mount(void) {
    proc_node_t *internal = kmalloc(sizeof(proc_node_t));

    if (!internal) {
        return NULL;
    }

    internal->type = PROC_ROOT;
    internal->task = NULL;

    return internal;
}

static vfs_node_t *proc_create_file(vfs_node_t *dir, const char *name) {
    (void)dir;
    (void)name;

    return NULL;
}

static vfs_node_t *proc_create_dir(vfs_node_t *dir, const char *name) {
    (void)dir;
    (void)name;

    return NULL;
}

static size_t proc_copy_string(void *buf, size_t len, const char *str) {
    size_t size = strlen(str);

    if (size > len) {
        size = len;
    }

    memcpy(buf, str, size);

    return size;
}

static size_t proc_format_uptime(char *buf, size_t len, uint64_t seconds, uint64_t centiseconds) {
    if (!buf || len == 0) {
        return 0;
    }

    char tmp[32];
    size_t pos = 0;

    char digits[20];
    size_t digit_count = 0;

    if (seconds == 0) {
        digits[digit_count++] = '0';
    } else {
        while (seconds > 0 && digit_count < sizeof(digits)) {
            digits[digit_count++] = '0' + (seconds % 10);

            seconds /= 10;
        }
    }

    while (digit_count > 0 && pos + 1 < len) {
        buf[pos++] = digits[--digit_count];
    }
    
    if (pos + 1 < len) {
        buf[pos++] = '.';
    }

    if (pos + 1 < len) {
        buf[pos++] = '0' + (centiseconds / 10);
    }

    if (pos + 1 < len) {
        buf[pos++] = '0' + (centiseconds % 10);
    }

    if (pos + 1 < len) {
        buf[pos++] = ' ';
    }

    if (pos + 1 < len) {
        buf[pos++] = '0';
    }

    if (pos + 1 < len) {
        buf[pos++] = '.';
    }

    if (pos + 1 < len) {
        buf[pos++] = '0';
    }

    if (pos + 1 < len) {
        buf[pos++] = '0';
    }

    if (pos + 1 < len) {
        buf[pos++] = '\n';
    }

    buf[pos] = '\0';

    return pos;
}

static vfs_node_t *proc_lookup(vfs_node_t *dir, const char *name) {
    if (!dir || !name || !dir->internal) {
        return NULL;
    }

    proc_node_t *internal = dir->internal;

    for (vfs_node_t *child = dir->children; child; child = child->next) {
        if (strcmp(child->name, name) == 0) {
            return child;
        }
    }

    if (internal->type == PROC_ROOT) {
        uint64_t pid = 0;

        if (!name[0]) {
            return NULL;
        }

        for (size_t i = 0; name[i]; i++) {
            if (name[i] < '0' || name[i] > '9') {
                return NULL;
            }

            pid = pid * 10 + (name[i] - '0');
        }

        for (size_t i = 0; i < scheduler_get_task_capacity(); i++) {
            struct task *task = scheduler_get_task(i);

            if (!task || task->state == TASK_UNUSED) {
                continue;
            }

            if (task->id == pid) {
                vfs_node_t *node = proc_add_node(
                    dir, name, true, PROC_TASK_DIR, task
                );

                if (!node) {
                    return NULL;
                }

                proc_add_node(node, "status", false, PROC_TASK_STATUS, task);
                proc_add_node(node, "cmdline", false, PROC_TASK_CMDLINE, task);

                return node;
            }
        }

        return NULL;
    }

    if (internal->type != PROC_FD_DIR) {
        return NULL;
    }

    uint64_t fd = 0;

    if (!name[0]) {
        return NULL;
    }

    for (size_t i = 0; name[i]; i++) {
        if (name[i] < '0' || name[i] > '9') {
            return NULL;
        }

        fd = fd * 10 + (uint64_t)(name[i] - '0');

        if (fd >= FD_MAX) {
            return NULL;
        }
    }

    struct task *task = current_task_get();

    if (!task) {
        return NULL;
    }

    file_t *file = fd_get(task, (int)fd);

    if (!file || !file->node) {
        return NULL;
    }

    return file->node;
}

static void proc_putc(char *buf, size_t len, size_t *pos, const char c) {
    if (*pos + 1 >= len) {
        return;
    }

    buf[(*pos)++] = c;
}

static void proc_puts(char *buf, size_t len, size_t *pos, const char *str) {
    if (!str) {
        return;
    }

    while (*str && *pos + 1 < len) {
        buf[(*pos)++] = *str++;
    }
}

static void proc_uint_to_string(char *buf, size_t len, uint64_t value) {
    if (!buf || len == 0) {
        return;
    }

    size_t pos = 0;
    char tmp[32];
    size_t n = 0;

    if (value == 0) {
        buf[0] = '0';
        if (len > 1) {
            buf[1] = '\0';
        }
        return;
    }

    while (value > 0 && n < sizeof(tmp)) {
        tmp[n++] = '0' + (value % 10);
        value /= 10;
    }

    while (n > 0 && pos + 1 < len) {
        buf[pos++] = tmp[--n];
    }

    buf[pos] = '\0';
}

static void proc_put_uint(char *buf, size_t len, size_t *pos, uint64_t value) {
    char tmp[32];
    size_t n = 0;

    if (value == 0) {
        proc_putc(buf, len, pos, '0');
        return;
    }

    while (value > 0 && n < sizeof(tmp)) {
        tmp[n++] = '0' + (value % 10);
        value /= 10;
    }

    while (n > 0) {
        proc_putc(buf, len, pos, tmp[--n]);
    }
}

static void proc_put_octal(char *buf, size_t len, size_t *pos, uint16_t value) {
    char tmp[16];
    size_t n = 0;

    if (value == 0) {
        proc_putc(buf, len, pos, '0');
        proc_putc(buf, len, pos, '0');
        proc_putc(buf, len, pos, '0');
        proc_putc(buf, len, pos, '0');
        return;
    }

    while (value > 0 && n < sizeof(tmp)) {
        tmp[n++] = '0' + (value & 7);
        value >>= 3;
    }

    while (n < 4) {
        tmp[n++] = '0';
    }

    while (n > 0) {
        proc_putc(buf, len, pos, tmp[--n]);
    }
}

void proc_populate_tasks(vfs_node_t *root) {
    size_t capacity = scheduler_get_task_capacity();
    size_t count = scheduler_get_task_count();

    for (size_t i = 0; i < capacity; i++) {
        struct task *task = scheduler_get_task(i);

        if (!task || task->state == TASK_UNUSED) {
            continue;
        }

        char pid[32];

        size_t pos = 0;
        proc_put_uint(pid, sizeof(pid), &pos, task->id);
        proc_putc(pid, sizeof(pid), &pos, '\0');

        vfs_node_t *dir = proc_add_node(root, pid, true, PROC_TASK_DIR, task);

        if (!dir) {
            continue;
        }

        proc_add_node(dir, "status", false, PROC_TASK_STATUS, task);
        proc_add_node(dir, "cmdline", false, PROC_TASK_CMDLINE, task);
    }
}

static size_t proc_meminfo(char *buf, size_t len) {
    if (!buf || len == 0) {
        return 0;
    }

    size_t pos = 0;

    uint64_t total_mb = get_memory_mb();
    uint64_t total_kb = total_mb * 1024;

    uint64_t used_bytes = heap_used();
    uint64_t total_heap_bytes = heap_size();
    uint64_t free_bytes = heap_free();

    uint64_t used_kb = used_bytes / 1024;
    uint64_t heap_kb = total_heap_bytes / 1024;
    uint64_t free_kb = free_bytes / 1024;

    if (heap_kb > used_kb) {
        free_kb = heap_kb - used_kb;
    }

    proc_puts(buf, len, &pos, "MemTotal:       ");
    proc_put_uint(buf, len, &pos, total_kb);
    proc_puts(buf, len, &pos, " kB\n");

    proc_puts(buf, len, &pos, "MemFree:        ");
    proc_put_uint(buf, len, &pos, free_kb);
    proc_puts(buf, len, &pos, " kB\n");

    proc_puts(buf, len, &pos, "MemAvailable:   ");
    proc_put_uint(buf, len, &pos, free_kb);
    proc_puts(buf, len, &pos, " kB\n");

    proc_puts(buf, len, &pos, "Buffers:        0 kB\n");
    proc_puts(buf, len, &pos, "Cached:         0 kB\n");
    proc_puts(buf, len, &pos, "SwapCached:     0 kB\n");
    proc_puts(buf, len, &pos, "Active:         ");
    proc_put_uint(buf, len, &pos, used_kb);
    proc_puts(buf, len, &pos, " kB\n");

    proc_puts(buf, len, &pos, "Inactive:       0 kB\n");
    proc_puts(buf, len, &pos, "SwapTotal:      0 kB\n");
    proc_puts(buf, len, &pos, "SwapFree:       0 kB\n");

    return pos;
}

static size_t proc_cpuinfo(char *buf, size_t len) {
    if (!buf || len == 0) {
        return 0;
    }

    size_t pos = 0;

    uint32_t eax, ebx, ecx, edx;

    cpuid(1, 0, &eax, &ebx, &ecx, &edx);

    uint32_t stepping = eax &0xF;
    uint32_t model = (eax >> 4) &0xF;
    uint32_t family = (eax >> 8) & 0xF;
    uint32_t ext_model = (eax >> 16) & 0xF;
    uint32_t ext_family = (eax >> 30) & 0xFF;

    if (family == 0xF) {
        family += ext_family;
    }

    if (family == 0x6 || family == 0xF) {
        model += ext_model << 4;
    }

    uint32_t apicid = (ebx >> 24) & 0xFF;

    // CPU Name
    char vendor[13];
    char brand[49];

    memset(vendor, 0, sizeof(vendor));
    memset(brand, 0, sizeof(brand));

    cpu_vendor(vendor);
    cpu_brand(brand);

    proc_puts(buf, len, &pos, "processor    : 0\n");

    proc_puts(buf, len, &pos, "vendor_id    : ");
    proc_puts(buf, len, &pos, vendor);
    proc_putc(buf, len, &pos, '\n');

    proc_puts(buf, len, &pos, "cpu family   : ");
    proc_put_uint(buf, len, &pos, family);
    proc_putc(buf, len, &pos, '\n');

    proc_puts(buf, len, &pos, "model        : ");
    proc_put_uint(buf, len, &pos, model);
    proc_puts(buf, len, &pos, "\n");

    proc_puts(buf, len, &pos, "model name   : ");
    proc_puts(buf, len, &pos, brand);
    proc_putc(buf, len, &pos, '\n');

    proc_puts(buf, len, &pos, "stepping     : ");
    proc_put_uint(buf, len, &pos, stepping);
    proc_putc(buf, len, &pos, '\n');

    return pos;
}

static size_t proc_task_status(char *buf, size_t len, struct task *task) {
    if (!buf || len == 0 || !task) {
        return 0;
    }

    size_t pos = 0;

    proc_puts(buf, len, &pos, "Name:    ");
    proc_puts(buf, len, &pos, task->name);
    proc_puts(buf, len, &pos, "\n");
    proc_puts(buf, len, &pos, "Umask:   ");
    proc_put_octal(buf, len, &pos, task->umask);
    proc_puts(buf, len, &pos, "\n");

    proc_puts(buf, len, &pos, "State:   ");

    switch (task->state) {
        case TASK_RUNNING: {
            proc_puts(buf, len, &pos, "R (running)");
            break;
        }

        case TASK_READY: {
            proc_puts(buf, len, &pos, "R (ready)");
            break;
        }

        case TASK_BLOCKED: {
            proc_puts(buf, len, &pos, "S (sleeping)");
            break;
        }

        default: {
            proc_puts(buf, len, &pos, "I (idle)");
            break;
        }
    }


    proc_puts(buf, len, &pos, "\n");
    proc_puts(buf, len, &pos, "Tgid:    ");
    proc_put_uint(buf, len, &pos, task->tgid);
    proc_puts(buf, len, &pos, "\n");

    proc_puts(buf, len, &pos, "Ngid:    ");
    proc_put_uint(buf, len, &pos, task->ngid);
    proc_puts(buf, len, &pos, "\n");

    proc_puts(buf, len, &pos, "Pid:     ");
    proc_put_uint(buf, len, &pos, task->id);
    proc_puts(buf, len, &pos, "\n");

    proc_puts(buf, len, &pos, "PPid:    ");
    proc_put_uint(buf, len, &pos, task->parent_id);
    proc_puts(buf, len, &pos, "\n");

    proc_puts(buf, len, &pos, "Uid:     ");
    proc_put_uint(buf, len, &pos, task->uid);
    proc_puts(buf, len, &pos, "    ");
    proc_put_uint(buf, len, &pos, task->uid);
    proc_puts(buf, len, &pos, "    ");
    proc_put_uint(buf, len, &pos, task->uid);
    proc_puts(buf, len, &pos, "    ");
    proc_put_uint(buf, len, &pos, task->uid);
    proc_puts(buf, len, &pos, "\n");

    proc_puts(buf, len, &pos, "Gid:     ");
    proc_put_uint(buf, len, &pos, task->gid);
    proc_puts(buf, len, &pos, "    ");
    proc_put_uint(buf, len, &pos, task->gid);
    proc_puts(buf, len, &pos, "    ");
    proc_put_uint(buf, len, &pos, task->gid);
    proc_puts(buf, len, &pos, "    ");
    proc_put_uint(buf, len, &pos, task->gid);
    proc_puts(buf, len, &pos, "\n");

    return pos;
}

static size_t proc_read(vfs_node_t *node, void *buf, size_t len) {
    if (!node || !buf || len == 0) {
        return 0;
    }

    proc_node_t *internal = (proc_node_t*)node->internal;

    if (!internal) {
        return 0;
    }

    char content[PROC_BUFFER_SIZE];
    size_t content_size = 0;

    switch (internal->type) {
        case PROC_UPTIME: {
            uint64_t now = rdtsc();
            uint64_t freq = get_tsc_freq();

            if (freq == 0) {
                return 0;
            }

            uint64_t ticks = now - boot_tsc;
            uint64_t seconds = ticks / freq;
            uint64_t remainder = ticks % freq;
            uint64_t centiseconds = (remainder * 100) / freq;

            content_size = proc_format_uptime(content, sizeof(content), seconds, centiseconds);
            break;
        }

        case PROC_MEMINFO:
            content_size = proc_meminfo(content, sizeof(content));
            break;

        case PROC_CPUINFO:
            content_size = proc_cpuinfo(content, sizeof(content));
            break;

        case PROC_TASK_STATUS:
            content_size = proc_task_status(content, sizeof(content), internal->task);
            break;

        default:
            return 0;
    }

    if (node->read_offset >= content_size) {
        return 0;
    }

    size_t remaining = content_size - node->read_offset;

    if (len > remaining) {
        len = remaining;
    }

    memcpy(buf, content + node->read_offset, len);

    node->read_offset += len;

    return len;
}


static size_t proc_write(vfs_node_t *node, const void *buf, size_t len) {
    (void)node;
    (void)buf;
    (void)len;

    return 0;
}

static bool proc_delete(vfs_node_t *node) {
    (void)node;

    return true;
}

static filesystem_t procfs = {
    .name = "proc",
    .mount = proc_mount,
    .create_file = proc_create_file,
    .create_dir = proc_create_dir,
    .lookup = proc_lookup,
    .read = proc_read,
    .write = proc_write,
    .delete = proc_delete
};

void proc_populate(vfs_node_t *root) {
    if (!root) {
        return;
    }

    proc_add_node(root, "uptime", false, PROC_UPTIME, NULL);
    proc_add_node(root, "meminfo", false, PROC_MEMINFO, NULL);
    proc_add_node(root, "cpuinfo", false, PROC_CPUINFO, NULL);

    proc_populate_tasks(root);

    vfs_node_t *self = proc_add_node(root, "self", true, PROC_SELF, NULL);

    if (!self) {
        return;
    }

    proc_add_node(self, "fd", true, PROC_FD_DIR, NULL);
}

void proc_refresh_tasks(void) {
    if (!proc_root) {
        return;
    }

    for (size_t i = 0; i < scheduler_get_task_capacity(); i++) {
        struct task *task = scheduler_get_task(i);

        if (!task || task->state == TASK_UNUSED) {
            continue;
        }

        char pid[32] = {0};
        size_t pos = 0;

        proc_put_uint(pid, sizeof(pid), &pos, task->id);
        proc_putc(pid, sizeof(pid), &pos, '\0');

        bool exists = false;

        for (vfs_node_t *node = proc_root->children; node; node = node->next) {
            proc_node_t *internal = node->internal;

            if (internal && internal->type == PROC_TASK_DIR && strcmp(node->name, pid) == 0) {
                exists = true;
                break;
            }
        }

        if (exists) {
            continue;
        }

        vfs_node_t *dir = proc_add_node(proc_root, pid, true, PROC_TASK_DIR, task);

        if (!dir) {
            continue;
        }

        proc_add_node(dir, "status", false, PROC_TASK_STATUS, task);
        proc_add_node(dir, "cmdline", false, PROC_TASK_CMDLINE, task);
    }
}

void proc_init() {
    boot_tsc = rdtsc();

    vfs_register(&procfs);

    vfs_node_t *proc_dir = vfs_mkdir(vfs_get_root(), "proc");

    if (!proc_dir) {
        log_error("Failed to create /proc!\n");
        return;
    }

    vfs_node_t *proc = vfs_mount("/proc", "proc");

    proc_root = proc;

    if (!proc) {
        log_error("Failed to mount ProcFS!\n");
        return;
    }

    log_kernel("ProcFS loaded!\n");

    proc_populate(proc);
}