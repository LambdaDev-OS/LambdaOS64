#include <bootinfo.h>
#include <devfs.h>
#include <fb.h>
#include <tty.h>
#include <keyboard.h>
#include <ports.h>
#include <vga.h>
#include <kprint.h>
#include <vfs.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define KEY_HIST_PREV 0x05
#define KEY_HIST_NEXT 0x06

#define HIST_SIZE 32
#define HIST_LEN  256

int ignore_first_enter = 0;

bool keyboard_enabled;
bool extended = false;

volatile int keyboard_debug_count = 0;
volatile int pending_tty = -1;

volatile uint8_t last_scancode = 0;

volatile bool shell_clear_requested = false;

static bool shift = false;
static bool ctrl = false;
static bool alt = false;

static char kbd_buf[KBD_BUF_SIZE];
static char history[HIST_SIZE][HIST_LEN];

static int hist_count = 0;
static int hist_next = 0;

static volatile int kbd_head = 0;
static volatile int kbd_tail = 0;

static const unsigned char layout[128] = {
    [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4',
    [0x06] = '5', [0x07] = '6', [0x08] = '7', [0x09] = '8',
    [0x0A] = '9', [0x0B] = '0',
    [0x0C] = 0xE1,
    [0x0D] = '\'',
    [0x0E] = '\b',
    [0x0F] = '\t',

    [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r',
    [0x14] = 't', [0x15] = 'z', [0x16] = 'u', [0x17] = 'i',
    [0x18] = 'o', [0x19] = 'p',
    [0x1A] = 0x81,
    [0x1B] = '+',
    [0x1C] = '\n',

    [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f',
    [0x22] = 'g', [0x23] = 'h', [0x24] = 'j', [0x25] = 'k',
    [0x26] = 'l',
    [0x27] = 0x94,
    [0x28] = 0x84,
    [0x29] = '#',

    [0x2B] = '<',
    [0x2C] = 'y', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v',
    [0x30] = 'b', [0x31] = 'n', [0x32] = 'm',
    [0x33] = ',', [0x34] = '.', [0x35] = '-',

    [0x39] = ' '
};

static const unsigned char layout_shift[128] = {
    [0x02] = '!', [0x03] = '"', [0x04] = 0x15,
    [0x05] = '$', [0x06] = '%', [0x07] = '&',
    [0x08] = '/', [0x09] = '(',
    [0x0A] = ')', [0x0B] = '=', [0x0C] = '?',
    [0x0D] = '`',

    [0x10] = 'Q', [0x11] = 'W', [0x12] = 'E', [0x13] = 'R',
    [0x14] = 'T', [0x15] = 'Z', [0x16] = 'U', [0x17] = 'I',
    [0x18] = 'O', [0x19] = 'P',
    [0x1A] = 0x9A,
    [0x1B] = '*',
    [0x1C] = '\n',

    [0x1E] = 'A', [0x1F] = 'S', [0x20] = 'D', [0x21] = 'F',
    [0x22] = 'G', [0x23] = 'H', [0x24] = 'J', [0x25] = 'K',
    [0x26] = 'L',
    [0x27] = 0x99,
    [0x28] = 0x8E,
    [0x29] = '\'',

    [0x2B] = '>',
    [0x2C] = 'Y', [0x2D] = 'X', [0x2E] = 'C', [0x2F] = 'V',
    [0x30] = 'B', [0x31] = 'N', [0x32] = 'M',
    [0x33] = ';', [0x34] = ':', [0x35] = '_',

    [0x39] = ' '
};

static void handle_tty_switch(uint8_t sc) {
    if (!ctrl || !alt)
        return;

    int index = -1;

    switch (sc) {
        case 0x1E: index = 0;  break; // A
        case 0x30: index = 1;  break; // B
        case 0x2E: index = 2;  break; // C
        case 0x20: index = 3;  break; // D
        case 0x12: index = 4;  break; // E
        case 0x21: index = 5;  break; // F
        case 0x22: index = 6;  break; // G
        case 0x23: index = 7;  break; // H
        case 0x17: index = 8;  break; // I
        case 0x24: index = 9;  break; // J
        case 0x25: index = 10; break; // K
        case 0x26: index = 11; break; // L
        case 0x32: index = 12; break; // M
        case 0x31: index = 13; break; // N
        case 0x18: index = 14; break; // O
        case 0x19: index = 15; break; // P
        case 0x10: index = 16; break; // Q
        case 0x13: index = 17; break; // R
        case 0x1F: index = 18; break; // S
        case 0x14: index = 19; break; // T
        case 0x16: index = 20; break; // U
        case 0x2F: index = 21; break; // V
        case 0x11: index = 22; break; // W
        case 0x2D: index = 23; break; // X
        case 0x15: index = 24; break; // Y
        case 0x2C: index = 25; break; // Z
    }

    if (index >= 0) {
        pending_tty = index;
    }
}

static void kbd_push(char c) {
    int next = (kbd_head + 1) % KBD_BUF_SIZE;

    if (next != kbd_tail) {
        kbd_buf[kbd_head] = c;
        kbd_head = next;
        keyboard_debug_count++;
    }
}

static char kbd_pop(void) {
    while (kbd_head == kbd_tail);

    char c = kbd_buf[kbd_tail];
    kbd_tail = (kbd_tail + 1) % KBD_BUF_SIZE;

    return c;
}

static void history_add(const char *line) {
    if (!line[0]) {
        return;
    }

    if (hist_count > 0) {
        int last = (hist_next - 1 + HIST_SIZE) % HIST_SIZE;

        if (strcmp(history[last], line) == 0) {
            return;
        }
    }

    int i = 0;

    for (; i < HIST_LEN - 1 && line[i]; i++) {
        history[hist_next][i] = line[i];
    }

    history[hist_next][i] = '\0';

    hist_next = (hist_next + 1) % HIST_SIZE;

    if (hist_count < HIST_SIZE) {
        hist_count++;
    }
}

static void replace_line(vfs_node_t *tty, char *out, int *len, const char *new_text, int max) {
    if (boot_info->video_mode == VIDEO_MODE_FB) {
        fb_cursor_erase();
    }

    for (int i = 0; i < *len; i++) {
        vfs_write(tty, "\b", 1);
    }

    int n = 0;

    while (new_text[n] && n < max - 1) {
        out[n] = new_text[n];
        n++;
    }

    out[n] = '\0';

    if (n > 0) {
        vfs_write(tty, out, n);
    }

    *len = n;
}

void keyboard_handle_scancode(uint8_t sc) {
    if (sc == 0x2A || sc == 0x36) {
        shift = true;
        return;
    }

    if (sc == 0xAA || sc == 0xB6) {
        shift = false;
        return;
    }

    if (sc == 0x1D) {
        ctrl = true;
        return;
    }

    if (sc == 0x9D) {
        ctrl = false;
        return;
    }

    if (sc == 0x38) {
        alt = true;
        return;
    }

    if (sc == 0xB8) {
        alt = false;
        return;
    }

    if (ctrl && sc == 0x26) {
        shell_clear_requested = true;
        return;
    }

    if (ctrl && alt) {
        handle_tty_switch(sc);
        return;
    }

    if (sc >= 128) {
        return;
    }

    char c = shift ? layout_shift[sc] : layout[sc];

    if (ignore_first_enter && (c == '\n' || c == '\r')) {
        ignore_first_enter = 0;
        return;
    }

    if (c) {
        kbd_push(c);
    }
}

void handle_extended_key(uint8_t sc) {
    switch (sc) {
        case 0x48:
            kbd_push(ctrl ? KEY_HIST_PREV : KEY_UP);
            break;

        case 0x50:
            kbd_push(ctrl ? KEY_HIST_NEXT : KEY_DOWN);
            break;

        case 0x4B:
            kbd_push(KEY_LEFT);
            break;

        case 0x4D:
            kbd_push(KEY_RIGHT);
            break;

        case 0x1D:
            ctrl = true;
            break;

        case 0x9D:
            ctrl = false;
            break;

        default:
            break;
    }
}

char get_char_from_keyboard(void) {
    return kbd_pop();
}

void flush_keyboard_buffer(void) {
    while (inb(0x64) & 1) {
        inb(0x60);
    }
}

bool keyboard_has_char(void) {
    return kbd_head != kbd_tail;
}

void shell_readline(vfs_node_t *tty, char *out, int max) {
    if (!tty || !out || max <= 0) {
        return;
    }

    tty_t *terminal = (tty_t*)((devfs_device_t*)tty->internal)->private_data;

    int len = 0;
    int pos = 0;
    out[0] = '\0';

    int hist_pos = 0;

    char saved[HIST_LEN];

    saved[0] = '\0';

    while (1) {
        if (shell_clear_requested) {
            shell_clear_requested = false;

            tty_clear(terminal);

            vfs_write(tty, prompt, 15);

            len = 0;
            pos = 0;
            out[0] = '\0';
            hist_pos = 0;

            continue;
        }

        if (!keyboard_has_char()) {
            continue;
        }

        char c = get_char_from_keyboard();

        if (c == '\n' || c == '\r') {
            if (boot_info->video_mode == VIDEO_MODE_FB) {
                fb_cursor_erase();
            }

            out[len] = '\0';
            history_add(out);
            vfs_write(tty, "\n", 1);
            return;
        }

        if (c == KEY_UP || c == KEY_DOWN) {
            tty_scroll_view(terminal, c == KEY_UP ? 1 : -1);
            continue;
        }

        if (c == KEY_LEFT) {
            if (pos > 0) {
                pos--;
                tty_cursor_move(terminal, -1);
            }

            continue;
        }

        if (c == KEY_RIGHT) {
            if (pos < len) {
                pos++;
                tty_cursor_move(terminal, 1);
            }

            continue;
        }

        if (c == KEY_HIST_PREV) {
            if (hist_pos < hist_count) {
                if (hist_pos == 0) {
                    int i = 0;

                    for (; i < HIST_LEN - 1 && out[i]; i++) {
                        saved[i] = out[i];
                    }

                    saved[i] = '\0';
                }

                hist_pos++;

                int idx = (hist_next - hist_pos + HIST_SIZE) % HIST_SIZE;

                tty_cursor_move(terminal, len - pos);
                replace_line(tty, out, &len, history[idx], max);
                pos = len;
            }

            continue;
        }

        if (c == KEY_HIST_NEXT) {
            if (hist_pos > 0) {
                hist_pos--;

                tty_cursor_move(terminal, len - pos);

                if (hist_pos == 0) {
                    replace_line(tty, out, &len, saved, max);
                } else {
                    int idx = (hist_next - hist_pos + HIST_SIZE) % HIST_SIZE;

                    replace_line(tty, out, &len, history[idx], max);
                }

                pos = len;
            }

            continue;
        }

        if (c == '\b') {
            if (pos > 0) {
                for (int i = pos - 1; i < len; i++) {
                    out[i] = out[i + 1];
                }

                pos--;
                len--;

                tty_cursor_move(terminal, -1);

                if (len > pos) {
                    vfs_write(tty, out + pos, len - pos);
                }

                vfs_write(tty, " ", 1);
                tty_cursor_move(terminal, -(len - pos + 1));
            }

            hist_pos = 0;
            continue;
        }

        if (c >= 32 && c <= 126 && len < max - 1) {
            for (int i = len; i > pos; i--) {
                out[i] = out[i - 1];
            }

            out[pos] = c;
            len++;
            out[len] = '\0';

            vfs_write(tty, out + pos, len - pos);
            pos++;

            if (len > pos) {
                tty_cursor_move(terminal, -(len - pos));
            }

            hist_pos = 0;
        }
    }
}

char get_char_from_keyboard_nonblocking(void) {
    if (kbd_head == kbd_tail) {
        return 0;
    }

    char c = kbd_buf[kbd_tail];
    kbd_tail = (kbd_tail + 1) % KBD_BUF_SIZE;

    return c;
}

void keyboard_poll(void) {
    if (inb(0x64) & 1) {
        uint8_t sc = inb(0x60);
        kputc('P');
    }
}