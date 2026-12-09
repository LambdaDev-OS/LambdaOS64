#ifndef FD_H
#define FD_H

#include <stdint.h>
#include <stddef.h>
#include <vfs.h>

#define FD_MAX 32

#define FD_STDIN  0
#define FD_STDOUT 1
#define FD_STDERR 2

typedef struct file {
    vfs_node_t *node;
    uint64_t offset;
    uint32_t flags;
} file_t;

struct task;

void fd_init_task(struct task *task);
void fd_destroy_task(struct task *task);

int fd_bind(struct task *task, int fd, vfs_node_t *node);
int fd_install(struct task *task, vfs_node_t *node);
int fd_close(struct task *task, int fd);

file_t *fd_get(struct task *task, int fd);

int64_t fd_write_task(struct task *task, int fd, const void *buffer, size_t count);
int64_t fd_read_task(struct task *task, int fd, void *buffer, size_t count);

#endif