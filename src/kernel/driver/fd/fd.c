#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <heap.h>
#include <scheduler.h>
#include <task.h>
#include <fd.h>

void fd_init_task(struct task *task) {
    if (!task) {
        return;
    }

    memset(task->fds, 0, sizeof(task->fds));
}

void fd_destroy_task(struct task *task) {
    if (!task) {
        return;
    }

    for (int i = 0; i < FD_MAX; i++) {
        if (task->fds[i]) {
            kfree(task->fds[i]);
            task->fds[i] = NULL;
        }
    }
}

int fd_bind(struct task *task, int fd, vfs_node_t *node) {
    if (!task || !node || fd < 0 || fd >= FD_MAX) {
        return -1;
    }

    file_t *file = kmalloc(sizeof(file_t));

    if (!file) {
        return -1;
    }

    memset(file, 0, sizeof(file_t));

    file->node = node;

    if (task->fds[fd]) {
        kfree(task->fds[fd]);
    }

    task->fds[fd] = file;

    return fd;
}

int fd_install(struct task *task, vfs_node_t *node) {
    if (!task || !node) {
        return -1;
    }

    for (int i = 3; i < FD_MAX; i++) {
        if (!task->fds[i]) {
            return fd_bind(task, i, node);
        }
    }

    return -1;
}

file_t *fd_get(struct task *task, int fd) {
    if (!task || fd < 0 || fd >= FD_MAX) {
        return NULL;
    }

    return task->fds[fd];
}

int fd_close(struct task *task, int fd) {
    if (!task || fd < 0 || fd >= FD_MAX) {
        return -1;
    }

    if (!task->fds[fd]) {
        return -1;
    }

    kfree(task->fds[fd]);
    task->fds[fd] = NULL;

    return 0;
}

int64_t fd_write_task(struct task *task, int fd, const void *buffer, size_t count) {
    if (!task || !buffer) {
        return -1;
    }

    file_t *file = fd_get(task, fd);

    if (!file || !file->node) {
        return -1;
    }

    return (int64_t)vfs_write(file->node, buffer, count);
}

int64_t fd_read_task(struct task *task, int fd, void *buffer, size_t count) {
    if (!task || !buffer) {
        return -1;
    }

    file_t *file = fd_get(task, fd);

    if (!file || !file->node) {
        return -1;
    }

    return (int64_t)vfs_read(file->node, buffer, count);
}