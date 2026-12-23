#include <bootinfo.h>
#include <vfs.h>
#include <fb.h>
#include <font.h>
#include <tty.h>
#include <stdint.h>
#include <devfs.h>
#include <kprint.h>
#include <keyboard.h>
#include <stdbool.h>
#include <stdlib.h>
#include <colors.h>
#include <heap.h>
#include <serial.h>
#include <string.h>

static tty_t ttys[TTY_COUNT];
static int current_tty = 0;

static int tty_cols;
static int tty_rows;

bool tty_active = false;

static bool tty_init_one(int index) {
    if (index < 0 || index >= TTY_COUNT) {
        return false;
    }

    tty_t *tty = &ttys[index];

    if (tty->initialized) {
        return true;
    }

    tty->x = 0;
    tty->y = 0;
    tty->head = 0;
    tty->tail = 0;
    tty->active = false;
    tty->screen = kmalloc(tty_cols * tty_rows * sizeof(tty_cell_t));

    if (!tty->screen) {
        log_error("Failed to allocate TTY screen!\n");
        return false;
    }

    tty->history = kmalloc(TTY_SCROLLBACK * tty_cols * sizeof(tty_cell_t));

    if (!tty->history) {
        log_error("Failed to allocate TTY history!\n");
        kfree(tty->screen);
        tty->screen = NULL;
        return false;
    }

    tty->hist_head = 0;
    tty->hist_count = 0;
    tty->view_offset = 0;
    tty->color = KCOLOR_WHITE_ID;

    for (int j = 0; j < tty_cols * tty_rows; j++) {
        tty->screen[j].c = ' ';
        tty->screen[j].color = KCOLOR_WHITE_ID;
    }

    char name[16];

    snprintf(name, sizeof(name), "tty%d", index);

    if (!devfs_register_device(name, tty_read, tty_write, tty)) {
        log_error("Failed to register TTY device!\n");
        kfree(tty->screen);

        tty->screen = NULL;

        return false;
    }

    tty->initialized = true;

    return true;
}

static void tty_serial_text(const char *str) {
    if (!serial_is_initialized()) {
        return;
    }

    while (*str) {
        serial_putc(*str++);
    }
}

static void tty_serial_number(int value) {
    if (value >= 10) {
        tty_serial_number(value / 10);
    }

    serial_putc('0' + value % 10);
}

static void tty_serial_cursor(int x, int y) {
    if (!serial_is_initialized()) {
        return;
    }

    serial_putc('\033');
    serial_putc('[');

    tty_serial_number(y + 1);

    serial_putc(';');

    tty_serial_number(x + 1);

    serial_putc('H');
}

static void tty_serial_clear(void) {
    if (!serial_is_initialized()) {
        return;
    }

    tty_serial_text("\033[2J");
    tty_serial_text("\033[H");
}

static void tty_serial_color(int color) {
    if (!serial_is_initialized()) {
        return;
    }

    if (color < 0 || color > 15) {
        color = 7;
    }

    int ansi = color < 8 ? 30 + color : 90 + color - 8;

    serial_color(ansi);
}

static bool tty_color_code(tty_t *tty, char c) {
    uint8_t code = (uint8_t)c;

    if (code >= 0x01 && code <= 0x08) {
        tty->color = code - 1;
    } else if (code >= 0x11 && code <= 0x18) {
        tty->color = code - 0x11 + 8;
    } else {
        return false;
    }

    if (tty->active && serial_is_initialized()) {
        tty_serial_color(tty->color);
    }

    return true;
}

static void tty_put_cell(tty_t *tty, int x, int y, char c, uint32_t color) {
    if (!tty || !tty->screen) {
        return;
    }

    if (x < 0 || x >= tty_cols) {
        return;
    }

    if (y < 0 || y >= tty_rows) {
        return;
    }

    tty->screen[y * tty_cols + x].c = c;
    tty->screen[y * tty_cols + x].color = color;
}

static void tty_scroll(tty_t *tty) {
    if (!tty || !tty->screen) {
        return;
    }

    if (tty->history) {
        memcpy(&tty->history[tty->hist_head * tty_cols], tty->screen, tty_cols * sizeof(tty_cell_t));

        tty->hist_head = (tty->hist_head + 1) % TTY_SCROLLBACK;

        if (tty->hist_count < TTY_SCROLLBACK) {
            tty->hist_count++;
        }
    }

    bool draw = tty->active;

    if (draw && boot_info->video_mode == VIDEO_MODE_FB) {
        fb_cursor_erase();
    }

    for (int y = 1; y < tty_rows; y++) {
        for (int x = 0; x < tty_cols; x++) {
            tty_cell_t *dst = &tty->screen[(y - 1) * tty_cols + x];
            tty_cell_t *src = &tty->screen[y * tty_cols + x];

            bool changed = dst->c != src->c || dst->color != src->color;

            *dst = *src;

            if (draw && changed) {
                fb_device_putc(x, y - 1, dst->c, dst->color);
            }
        }
    }

    for (int x = 0; x < tty_cols; x++) {
        tty_cell_t *cell = &tty->screen[(tty_rows - 1) * tty_cols + x];

        bool changed = cell->c != ' ';

        cell->c = ' ';
        cell->color = KCOLOR_WHITE_ID;

        if (draw && changed) {
            fb_device_putc(x, tty_rows - 1, ' ', KCOLOR_WHITE_ID);
        }
    }

    tty->y = tty_rows - 1;
}

static tty_cell_t *tty_view_cell(tty_t *tty, int x, int y) {
    int v = y - tty->view_offset;

    if (v >= 0) {
        return &tty->screen[v * tty_cols + x];
    }

    int k = tty->hist_count + v;
    int idx = (tty->hist_head + TTY_SCROLLBACK - tty->hist_count + k) % TTY_SCROLLBACK;

    return &tty->history[idx * tty_cols + x];
}

static void tty_serial_redraw(tty_t *tty) {
    if (!serial_is_initialized() || !tty || !tty->screen) {
        return;
    }

    tty_serial_clear();

    int last_color = -1;

    for (int y = 0; y < tty_rows; y++) {
        tty_serial_cursor(0, y);

        for (int x = 0; x < tty_cols; x++) {
            tty_cell_t *cell = tty_view_cell(tty, x, y);

            if (last_color != (int)cell->color) {
                tty_serial_color(cell->color);
                last_color = cell->color;
            }

            serial_putc(cell->c);
        }
    }

    tty_serial_cursor(tty->x, tty->y);
    tty_serial_color(tty->color);
}

static void tty_draw_view(tty_t *tty) {
    if (!tty || !tty->screen) {
        return;
    }

    fb_device_clear();

    for (int y = 0; y < tty_rows; y++) {
        for (int x = 0; x < tty_cols; x++) {
            tty_cell_t *cell = tty_view_cell(tty, x, y);

            fb_device_putc(x, y, cell->c, cell->color);
        }
    }

    if (tty->view_offset == 0 &&
        fb_device.mode == FB_DEVICE_FRAMEBUFFER) {
        fb_move_cursor(tty->x * CHAR_WIDTH, tty->y * CHAR_HEIGHT);
    }

    if (tty->active && serial_is_initialized()) {
        tty_serial_redraw(tty);
    }
}

static void tty_redraw(tty_t *tty) {
    if (!tty || !tty->screen) {
        return;
    }

    fb_device_clear();

    for (int y = 0; y < tty_rows; y++) {
        for (int x = 0; x < tty_cols; x++) {
            tty_cell_t *cell = &tty->screen[y * tty_cols + x];

            fb_device_putc(x, y, cell->c, cell->color);
        }
    }

    kcursor(tty->x, tty->y);

    if (serial_is_initialized()) {
        tty_serial_redraw(tty);
    }
}

void tty_scroll_view(tty_t *tty, int delta) {
    if (!tty || !tty->screen || !tty->history || !tty->active) {
        return;
    }

    int old = tty->view_offset;
    int off = old + delta;

    if (off < 0) {
        off = 0;
    }

    if (off > tty->hist_count) {
        off = tty->hist_count;
    }

    if (off == old) {
        return;
    }

    tty->view_offset = off;
    tty_draw_view(tty);
}

void tty_show(tty_t *tty) {
    fb_device_clear();

    for (int y = 0; y < tty_rows; y++) {
        for (int x = 0; x < tty_cols; x++) {
            tty_cell_t *cell = &tty->screen[y * tty_cols + x];
            fb_device_putc(x, y, cell->c, cell->color);
        }
    }

    kcursor(tty->x, tty->y);
}

void tty_cursor_move(tty_t *tty, int delta) {
    if (!tty || !tty->screen) {
        return;
    }

    if (tty->view_offset != 0) {
        tty->view_offset = 0;

        if (tty->active) {
            tty_draw_view(tty);
        }
    }

    if (tty->active) {
        if (fb_device.mode == FB_DEVICE_FRAMEBUFFER) {
            fb_cursor_erase();
        }

        tty_cell_t *cell = &tty->screen[tty->y * tty_cols + tty->x];

        fb_device_putc(tty->x, tty->y, cell->c, cell->color);
    }

    int pos = tty->y * tty_cols + tty->x + delta;
    int max = tty_cols * tty_rows - 1;

    if (pos < 0) {
        pos = 0;
    }

    if (pos > max) {
        pos = max;
    }

    tty->x = pos % tty_cols;
    tty->y = pos / tty_cols;

    if (tty->active) {
        kcursor(tty->x, tty->y);
    }
}

static void tty_putc(tty_t *tty, char c) {
    if (!tty) {
        return;
    }

    if (tty_color_code(tty, c)) {
        return;
    }

    if (tty->view_offset != 0) {
        tty->view_offset = 0;

        if (tty->active) {
            tty_draw_view(tty);
        }
    }

    int old_x = tty->x;
    int old_y = tty->y;

    if (c == '\b') {
        if (tty->x > 0) {
            tty->x--;
        } else if (tty->y > 0) {
            tty->y--;
            tty->x = tty_cols - 1;
        } else {
            return;
        }

        tty_put_cell(tty, tty->x, tty->y, ' ', KCOLOR_WHITE_ID);

        if (tty->active) {
            fb_device_putc(tty->x, tty->y, ' ', KCOLOR_WHITE_ID);
        }
    } else if (c == '\n') {
        tty->x = 0;
        tty->y++;

        if (tty->y >= tty_rows) {
            tty_scroll(tty);
        }
    } else {
        tty_put_cell(tty, tty->x, tty->y, c, tty->color);

        if (tty->active) {
            fb_device_putc(tty->x, tty->y, c, tty->color);
        }

        tty->x++;

        if (tty->x >= tty_cols) {
            tty->x = 0;
            tty->y++;

            if (tty->y >= tty_rows) {
                tty_scroll(tty);
            }
        }
    }

    if (tty->active) {
        kcursor(tty->x, tty->y);

        if (serial_is_initialized()) {
            if (c == '\b') {
                tty_serial_text("\b \b");
            } else {
                tty_serial_color(tty->color);
                serial_putc(c);
            }
        }
    }
}

void tty_proccess_pending_switch(void) {
    if (pending_tty < 0) {
        return;
    }

    int index = pending_tty;
    pending_tty = -1;

    tty_switch_or_create(index);
}

void tty_init(void) {
    tty_cols = fb_device.cols;
    tty_rows = fb_device.rows;

    if (tty_cols <= 0 || tty_rows <= 0) {
        return;
    }

    for (int i = 0; i < TTY_COUNT; i++) {
        ttys[i].initialized = false;
    }

    if (!tty_init_one(0)) {
        return;
    }

    ttys[0].active = true;
    tty_active = true;
}

void tty_switch(int id) {
    if (id < 0 || id >= TTY_COUNT) {
        return;
    }

    if (id == current_tty) {
        return;
    }

    ttys[current_tty].active = false;

    current_tty = id;

    ttys[current_tty].active = true;

    tty_redraw(&ttys[current_tty]);
}

void tty_switch_or_create(int index) {
    if (index < 0 || index >= TTY_COUNT) {
        return;
    }

    if (!tty_init_one(index)) {
        return;
    }

    tty_switch(index);
}

tty_t *tty_get(int id) {
    if (id < 0 || id >= TTY_COUNT) {
        return NULL;
    }

    return &ttys[id];
}

tty_t *tty_current(void) {
    return &ttys[current_tty];
}

size_t tty_read(vfs_node_t *node, void *buf, size_t len) {
    if (!node || !buf || len == 0) {
        return 0;
    }

    devfs_device_t *device = (devfs_device_t *)node->internal;

    if (!device || !device->private_data) {
        return 0;
    }

    tty_t *tty = (tty_t *)device->private_data;

    char *out = (char *)buf;
    size_t count = 0;

    while (count < len) {
        if (tty->head == tty->tail) {
            break;
        }

        out[count++] = tty->input[tty->tail];

        tty->tail = (tty->tail + 1) % TTY_BUF_SIZE;
    }

    return count;
}

size_t tty_write(vfs_node_t *node, const void *buf, size_t len) {
    if (!node || !buf || len == 0) {
        return 0;
    }

    devfs_device_t *device = (devfs_device_t *)node->internal;

    if (!device || !device->private_data) {
        return 0;
    }

    tty_t *tty = (tty_t *)device->private_data;

    const char *data = (const char *)buf;

    for (size_t i = 0; i < len; i++) {
        if (data[i] == '\r' && boot_info->video_mode == VIDEO_MODE_FB) {
            fb_cursor_erase();
        }

        tty_putc(tty, data[i]);
    }

    return len;
}

size_t tty_read_buffer(tty_t *tty, void *buf, size_t len) {
    if (!tty || !buf || len == 0) {
        return 0;
    }

    char *out = buf;
    size_t count = 0;

    while (count < len && tty->head != tty->tail) {
        out[count++] = tty->input[tty->tail];
        tty->tail = (tty->tail + 1) % TTY_BUF_SIZE;
    }

    return count;
}

size_t tty_write_buffer(tty_t *tty, const void *buf, size_t len) {
    if (!tty || !buf) {
        return 0;
    }

    const char *data = buf;

    for (size_t i = 0; i < len; i++) {
        tty_putc(tty, data[i]);
    }

    return len;
}

void tty_clear(tty_t *tty) {
    if (!tty || !tty->screen) {
        return;
    }

    tty->x = 0;
    tty->y = 0;

    for (int i = 0; i < tty_cols * tty_rows; i++) {
        tty->screen[i].c = ' ';
        tty->screen[i].color = KCOLOR_WHITE_ID;
    }

    if (tty->active) {
        tty_redraw(tty);
    }
}

tty_t *create_tty(const char *path) {
    const char *prefix = "/dev/tty";
    size_t plen = strlen(prefix);

    if (!path || strncmp(path, prefix, plen) != 0) {
        return NULL;
    }

    const char *p = path + plen;

    if (*p < '0' || *p > '9') {
        return NULL;
    }

    int index = 0;

    while (*p >= '0' && *p <= '9') {
        index = index * 10 + (*p - '0');

        if (index >= TTY_COUNT) {
            return NULL;
        }

        p++;
    }

    if (*p != '\0') {
        return NULL;
    }

    if (!tty_init_one(index)) {
        return NULL;
    }

    return &ttys[index];
}