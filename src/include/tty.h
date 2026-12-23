#ifndef TTY_H
#define TTY_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define TTY_COUNT 26
#define TTY_BUF_SIZE 128
#define TTY_SCROLLBACK 1000

typedef struct vfs_node vfs_node_t;

typedef struct tty_cell {
    char c;
    uint32_t color;
} tty_cell_t;

typedef struct tty {
    int x;
    int y;
    int hist_head;
    int hist_count;
    int view_offset;

    tty_cell_t *history;
    tty_cell_t *screen;
    char input[TTY_BUF_SIZE];

    volatile int head;
    volatile int tail;

    bool active;
    bool initialized;

    uint32_t color;
} tty_t;

void tty_init(void);
void tty_clear(tty_t *tty);
void tty_switch(int id);
void tty_switch_or_create(int index);
void tty_proccess_pending_switch(void);
void tty_scroll_view(tty_t *tty, int delta);
void tty_cursor_move(tty_t *tty, int delta);
void tty_show(tty_t *tty);

tty_t *tty_get(int id);
tty_t *tty_current(void);
tty_t *create_tty(const char *path);

size_t tty_read(vfs_node_t *node, void *buf, size_t len);
size_t tty_write(vfs_node_t *node, const void *buf, size_t len);
size_t tty_read_buffer(tty_t *tty, void *buf, size_t len);
size_t tty_write_buffer(tty_t *tty, const void *buf, size_t len);

extern volatile int pending_tty;

#endif