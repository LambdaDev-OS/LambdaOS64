#include <devfs.h>
#include <vfs.h>
#include <bootinfo.h>
#include <colors.h>
#include <font.h>
#include <stdint.h>
#include <fb.h>
#include <vga.h>
#include <paging.h>
#include <kprint.h>
#include <kcolors.h>
#include <stdarg.h>
#include <fbcolors.h>
#include <tty.h>
#include <ports.h>

#define BOOT_INFO_ADDR 0x3000
#define EARLY_LOG_SIZE 16384

#define COM1 0x3F8
#define SERIAL_TIMEOUT 100000

static int serial_state = 0;

static bool serial_wait(uint8_t mask) {
    for (int i = 0; i < SERIAL_TIMEOUT; i++) {
        if (inb(COM1 + 5) & mask) {
            return true;
        }
    }

    return false;
}

static void serial_init(void) {
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1 + 0, 0x01);
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);
    outb(COM1 + 2, 0xC7);

    outb(COM1 + 4, 0x1E);
    outb(COM1 + 0, 0xAE);

    serial_state = (serial_wait(0x01) && inb(COM1 + 0) == 0xAE) ? 1 : -1;

    outb(COM1 + 4, 0x0F);
}

static void serial_write(char c) {
    if (serial_state != 1) {
        return;
    }

    if (!serial_wait(0x20)) {
        serial_state = -1;
        return;
    }

    outb(COM1, (uint8_t)c);
}

static void serial_putc(char c) {
    if (serial_state == 0) {
        serial_init();
    }

    if (c == '\n') {
        serial_write('\r');
    }

    serial_write(c);
}

static void serial_color(int ansi) {
    serial_putc('\033');
    serial_putc('[');
    serial_putc('0' + ansi / 10);
    serial_putc('0' + ansi % 10);
    serial_putc('m');
}

static char early_log[EARLY_LOG_SIZE];
static size_t early_len = 0;

static tty_t *log_tty = NULL;
static bool in_log = false;

int kcursor_x;
int kcursor_y;

void kputchar_at(int x, int y, char c, KColor color) {
    if (boot_info->video_mode == VIDEO_MODE_FB) {
        fb_putchar_at(x * CHAR_WIDTH, y * CHAR_HEIGHT, c, fb_color_from_kcolor(color));
    } else if (boot_info->video_mode == VIDEO_MODE_TEXT) {
        putchar_at(x, y, c, vga_color_from_kcolor(color));
    }
}

int get_cursor_x(void) {
    if (boot_info->video_mode == VIDEO_MODE_FB) {
        return fb_x / CHAR_WIDTH;
    }

    return cursor_x;
}

int get_cursor_y(void) {
    if (boot_info->video_mode == VIDEO_MODE_FB) {
        return fb_y / CHAR_HEIGHT;
    }

    return cursor_y;
}

void kcursor(int x, int y) {
    if (boot_info->video_mode == VIDEO_MODE_FB) {
        fb_x = x * CHAR_WIDTH;
        fb_y = y * CHAR_HEIGHT;
        fb_move_cursor(fb_x, fb_y);
    } else {
        move_cursor(x, y);
        cursor_x = x;
        cursor_y = y;
    }
}

void kclear_screen() {
    if (boot_info->video_mode == VIDEO_MODE_FB) {
        fb_clear_screen();
    } else if (boot_info->video_mode == VIDEO_MODE_TEXT) {
        clear_screen();
    }
}

void kputc(char c) {
    if (boot_info->video_mode == VIDEO_MODE_FB) {
        fb_putc(c);
    } else if (boot_info->video_mode == VIDEO_MODE_TEXT) {
        vga_putc(c);
    }
}

void log_tty_write(const char *prefix, const char *str) {
    if (in_log) {
        return;
    }

    in_log = true;

    size_t plen = strlen(prefix);
    size_t slen = strlen(str);

    if (log_tty) {
        tty_write_buffer(log_tty, prefix, plen);
        tty_write_buffer(log_tty, str, slen);
    } else if (early_len + plen + slen < EARLY_LOG_SIZE) {
        memcpy(early_log + early_len, prefix, plen);
        early_len += plen;

        memcpy(early_log + early_len, str, slen);
        early_len += slen;
    }

    in_log = false;
}

void kprint(const char *s) {
    const char *start = s;

    while (*s) {

        uint8_t code = (uint8_t)*s;

        if (code >= 0x01 && code <= 0x08) {
            serial_color(30 + code - 0x01);
        } else if (code >= 0x11 && code <= 0x18) {
            serial_color(90 + code - 0x11);
        } else {
            serial_putc(*s);
        }

        if (boot_info->video_mode == VIDEO_MODE_FB) {
            if (code >= 0x01 && code <= 0x08) {
                FB_DEFAULT_FG = fb_dark_colors[code - 1];
                s++;
                continue;
            }

            if (code >= 0x11 && code <= 0x18) {
                FB_DEFAULT_FG = fb_bright_colors[code - 0x11];
                s++;
                continue;
            }

            kputc(*s++);
        } else if (boot_info->video_mode == VIDEO_MODE_TEXT) {
            if (code >= 0x01 && code <= 0x08) {
                DEFAULT_COLOR = vga_colors[code - 1];
                s++;
                continue;
            }
            
            if (code >= 0x11 && code <= 0x18) {
                DEFAULT_COLOR = vga_colors[code - 0x11 + 8];
                s++;
                continue;
            }

            vga_putc(*s++);
        }
    }

    log_tty_write(WHITE, start);
}

void check_video_mode(void) {
    if (boot_info->video_mode == VIDEO_MODE_FB) {
        fb_init();

        fb_clear_screen();
        kprint("Copyright (C) LambdaOS64\n");
        kprint("Using FB Mode!\n");
    } else if (boot_info->video_mode == VIDEO_MODE_TEXT) {
        clear_screen();
        kprint("Copyright (C) LambdaOS64\n");
        kprint("Using VGA Textmode!\n");
    }
}

void kprintf(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);

    char *str = fmt_func(fmt, args);
    kprint(str);

    va_end(args);
}

int height(void) {
    if (boot_info->video_mode == VIDEO_MODE_FB) {
        return fb.height;
    } else if (boot_info->video_mode == VIDEO_MODE_TEXT) {
        return 25;
    }

    return 1;
}

int width(void) {
    if (boot_info->video_mode == VIDEO_MODE_FB) {
        return fb.width;
    } else if (boot_info->video_mode == VIDEO_MODE_TEXT) {
        return 80;
    }

    return 1;
}

void kscroll_screen(void) {
    if (boot_info->video_mode == VIDEO_MODE_FB) {
        fb_scroll_screen();
    } else if (boot_info->video_mode == VIDEO_MODE_TEXT) {
        scroll_screen();
    }
}

void log_tty_ready(tty_t *t) {
    log_tty = t;

    if (early_len > 0) {
        tty_write_buffer(t, early_log, early_len);
        early_len = 0;
    }
}

void log_kernel(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);

    char *str = fmt_func(fmt, args);

    va_end(args);

    static char out[BUF_SIZE];

    size_t i = 0;

    append_string(out, &i, WHITE "<" GREEN " KERNEL " WHITE "> ");
    append_string(out, &i, str);
    out[i] = '\0';

    kprint(out);
}

void log_error(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);

    char *str = fmt_func(fmt, args);

    va_end(args);

    static char out[BUF_SIZE];

    size_t i = 0;

    append_string(out, &i, WHITE "<" RED " ERROR " WHITE "> ");
    append_string(out, &i, str);
    out[i] = '\0';

    kprint(out);
}