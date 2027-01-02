#include <heap.h>
#include <bootinfo.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <fb.h>
#include <font.h>
#include <paging.h>
#include <string.h>
#include <fbcolors.h>
#include <vga.h>
#include <stdarg.h>
#include <kprint.h>
#include <vfs.h>
#include <devfs.h>

#define CURSOR_ROWS 1
#define VGA_TEXT_MEMORY ((volatile uint16_t *)0xB8000)

FBInfo fb = {0};

fb_device_t fb_device = {0};

int fb_x = 0;
int fb_y = 0;

uint32_t fb_fg;
uint32_t fb_bg;

uint32_t FB_DEFAULT_FG = 0xFFFFFF;
uint32_t FB_DEFAULT_BG = 0x000000;

static int cursor_blink_ticks = 0;
static int cursor_drawn_x = 0;
static int cursor_drawn_y = 0;

static char cursor_old_char = ' ';

static uint32_t cursor_old_color = 0xFFFFFF;
static uint32_t cursor_saved[CURSOR_ROWS][CHAR_WIDTH];

static bool cursor_visible = false;
static bool cursor_drawn = false;

void fb_init(void) {
    fb.pitch    = boot_info->fb_pitch;
    fb.width    = boot_info->screen_width;
    fb.height   = boot_info->screen_height;
    fb.bpp      = boot_info->bpp;
    fb.physbase = boot_info->framebuffer;
    fb.base     = (volatile uint8_t *)boot_info->fb_virt;
}

uint32_t fb_color_from_kcolor(KColor color) {
    if (color >= 16) {
        return fb_colors[0];
    }

    return fb_colors[color];
}

void fb_test_rect(void) {
    volatile uint8_t *fb_addr =
        (volatile uint8_t *)(uintptr_t)fb.base;

    for (int y = 0; y < 100; y++) {
        for (int x = 0; x < 100; x++) {
            uint32_t offset = y * fb.pitch + x * (fb.bpp / 8);

            if (fb.bpp == 32) {
                *(volatile uint32_t *)(fb_addr + offset) = 0x00FF0000;
            } else if (fb.bpp == 24) {
                fb_addr[offset + 0] = 0x00;
                fb_addr[offset + 1] = 0x00;
                fb_addr[offset + 2] = 0xFF;
            } else if (fb.bpp == 16) {
                uint16_t color = (31 << 11);
                *(volatile uint16_t *)(fb_addr + offset) = color;
            }
        }
    }
}

void fb_set_fg(uint32_t fg) {
    fb_fg = fg;
    FB_DEFAULT_FG = fg;
} 

void fb_set_bg(uint32_t bg) {
    fb_bg = bg;
    FB_DEFAULT_BG = bg;
}

void fb_putpixel(int x, int y, uint32_t color) {
    if (x < 0 || y < 0 || x >= fb.width || y >= fb.height) {
        return;
    }

    volatile uint8_t *fb_addr =
        (volatile uint8_t *)(uintptr_t)fb.base;

    uint32_t offset = y * fb.pitch + x * (fb.bpp / 8);

    if (fb.bpp == 32) {
        *(volatile uint32_t *)(fb_addr + offset) = color;
    } else if (fb.bpp == 24) {
        uint8_t r = (color >> 16) & 0xFF;
        uint8_t g = (color >> 8) & 0xFF;
        uint8_t b = color & 0xFF;

        fb_addr[offset + 0] = b;
        fb_addr[offset + 1] = g;
        fb_addr[offset + 2] = r;
    } else if (fb.bpp == 16) {
        uint8_t r = (color >> 16) & 0xFF;
        uint8_t g = (color >> 8) & 0xFF;
        uint8_t b = color & 0xFF;

        uint16_t rgb565 = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);

        *(volatile uint16_t *)(fb_addr + offset) = rgb565;
    }
}

static uint32_t fb_getpixel(int x, int y) {
    if (x < 0 || y < 0 || x >= fb.width || y >= fb.height) {
        return 0;
    }

    volatile uint8_t *base = (volatile uint8_t*)(uintptr_t)fb.base;

    uint32_t offset = y * fb.pitch + x * (fb.bpp / 8);

    if (fb.bpp == 32) {
        return *(volatile uint32_t*)(base + offset) & 0xFFFFFF;
    }

    if (fb.bpp == 24) {
        return ((uint32_t)base[offset + 2] << 16) | ((uint32_t)base[offset + 1] << 8) | base[offset + 0];
    }

    if (fb.bpp == 16) {
        uint16_t v = *(volatile uint16_t*)(base + offset);
        uint32_t r = (v >> 11) & 0x1F;
        uint32_t g = (v >> 5) & 0x3F;
        uint32_t b = v & 0x1F;

        return (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
    }

    return 0;
}

void fb_cursor_draw(void) {
    if (cursor_drawn) {
        return;
    }

    cursor_drawn_x = fb_x;
    cursor_drawn_y = fb_y;

    int base = fb_y + CHAR_HEIGHT - CURSOR_ROWS;

    for (int r = 0; r < CURSOR_ROWS; r++) {
        for (int c = 0; c < CHAR_WIDTH; c++) {
            cursor_saved[r][c] = fb_getpixel(fb_x + c, base + r);
            fb_putpixel(fb_x + c, base + r, FB_DEFAULT_FG);
        }
    }

    cursor_drawn = true;
}

void fb_cursor_erase(void) {
    if (!cursor_drawn) {
        return;
    }

    int base = cursor_drawn_y + CHAR_HEIGHT - CURSOR_ROWS;

    for (int r = 0; r < CURSOR_ROWS; r++) {
        for (int c = 0; c < CHAR_WIDTH; c++) {
            fb_putpixel(cursor_drawn_x + c, base + r, cursor_saved[r][c]);
        }
    }

    cursor_drawn = false;
}

void fb_cursor_tick(void) {
    cursor_blink_ticks++;

    if (cursor_blink_ticks >= 50) {
        cursor_blink_ticks = 0;
        cursor_visible = !cursor_visible;

        if (cursor_visible) {
            fb_cursor_draw();
        } else {
            fb_cursor_erase();
        }
    }
}

void atom_putpixel(uint8_t *buffer, int x, int y, uint32_t color) {
    if (x < 0 || y < 0 || x >= fb.width || y >= fb.height) {
        return;
    }

    uint32_t offset = y * fb.pitch + x * (fb.bpp / 8);

    if (fb.bpp == 32) {
        *(uint32_t *)(buffer + offset) = color;
    } else if (fb.bpp == 24) {
        buffer[offset + 0] = color & 0xFF;
        buffer[offset + 1] = (color >> 8) & 0xFF;
        buffer[offset + 2] = (color >> 16) & 0xFF;
    } else if (fb.bpp == 16) {
        uint8_t r = (color >> 16) & 0xFF;
        uint8_t g = (color >> 8) & 0xFF;
        uint8_t b = color & 0xFF;

        uint16_t rgb565 = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);

        *(uint16_t *)(buffer + offset) = rgb565;
    }
}

void fb_draw_circle(int cx, int cy, int r, uint32_t color) {
    int r2 = r * r;

    for (int y = -r; y <= r; y++) {
        for (int x = -r; x <= r; x++) {
            if (x*x + y*y <= r2) {
                fb_putpixel(cx + x, cy + y, color);
            }
        }
    }
}

void fb_put_bg_at(int x, int y, uint32_t bg) {
    for (int row = 0; row < CHAR_HEIGHT; row++) {
        for (int col = 0; col < CHAR_WIDTH; col++) {
            fb_putpixel(x + col, y + row, bg);
        }
    }
}

void fb_putchar_at(int x, int y, char c, uint32_t color) {
    const uint8_t* glyph = &vgafont[(uint8_t)c * CHAR_HEIGHT];
    fb_put_bg_at(x, y, FB_DEFAULT_BG);

    for (int row = 0; row < CHAR_HEIGHT; row++) {
        uint8_t bits = glyph[row];

        for (int col = 0; col < CHAR_WIDTH; col++) {
            if (bits & (1 << (7 - col))) {
                fb_putpixel(x + col, y + row, color);
            }
        }
    }
}

void fb_print_at(int x, int y, const char *s, uint32_t color) {
    if (s == NULL) {
        return;
    }

    int cursor_x = x;
    int cursor_y = y;

    while (*s) {
        if (*s == '\n') {
            cursor_x = x;
            cursor_y += CHAR_HEIGHT;
            s++;
            continue;
        }

        fb_putchar_at(cursor_x, cursor_y, *s, color);

        cursor_x += CHAR_WIDTH;

        if (cursor_x + CHAR_WIDTH > fb.width) {
            cursor_x = x;
            cursor_y += CHAR_HEIGHT;
        }

        if (cursor_y + CHAR_HEIGHT > fb.height) {
            cursor_x = x;
            cursor_y += CHAR_HEIGHT;
        }

        if (cursor_y + CHAR_HEIGHT > fb.height) {
            break;
        }

        s++;
    }
}

void fb_move_cursor(int x, int y) {
    fb_cursor_erase();

    fb_x = x;
    fb_y = y;

    cursor_blink_ticks = 0;
    cursor_visible = 1;

    fb_cursor_draw();
}

void fb_clear_screen() {
    for (int y = 0; y < fb.height; y++) {
        for (int x = 0; x < fb.width; x++) {
            fb_putpixel(x, y, FB_DEFAULT_BG);
        }
    }
    
    fb_x = 0;
    fb_y = 0;
}

void fb_scroll_screen(void) {
    volatile uint8_t *fb_addr = (volatile uint8_t *)(uintptr_t)fb.base;

    uint32_t scroll_pixels = CHAR_HEIGHT;

    for (uint32_t y = 0; y < fb.height - scroll_pixels; y++) {
        volatile uint8_t *dst = fb_addr + y * fb.pitch;
        volatile uint8_t *src = fb_addr + (y + scroll_pixels) * fb.pitch;

        for (uint32_t x = 0; x < fb.pitch; x++) {
            dst[x] = src[x];
        }
    }

    for (uint32_t y = fb.height - scroll_pixels; y < fb.height; y++) {
        for (uint32_t x = 0; x < fb.width; x++) {
            fb_putpixel(x, y, FB_DEFAULT_BG);
        }
    }
}

void fb_putc(char c) {
    fb_cursor_erase();

    if (c == '\n') {
        fb_x = 0;
        fb_y += CHAR_HEIGHT;
        fb_cursor_erase();
    } else {
        fb_putchar_at(fb_x, fb_y, c, FB_DEFAULT_FG);
        fb_x += CHAR_WIDTH;
    }

    if (fb_x + CHAR_WIDTH > fb.width) {
        fb_x = 0;
        fb_y += CHAR_HEIGHT;
    }

    if (fb_y + CHAR_HEIGHT > fb.height) {
        fb_scroll_screen();
        fb_y -= CHAR_HEIGHT;
    }

    cursor_visible = 1;
    cursor_blink_ticks = 0;
    fb_cursor_draw();
}

void fb_device_init(void) {
    if (boot_info->video_mode == VIDEO_MODE_FB) {
        fb_device.mode = FB_DEVICE_FRAMEBUFFER;
        fb_device.cols = fb.width / CHAR_WIDTH;
        fb_device.rows = fb.height / CHAR_HEIGHT;
    } else {
        fb_device.mode = FB_DEVICE_TEXT;
        fb_device.cols = 80;
        fb_device.rows = 25;

        fb_device.text_buffer = kmalloc(80 * 25 * sizeof(uint16_t));

        if (!fb_device.text_buffer) {
            return;
        }

        for (size_t i = 0; i < 80 * 25; i++) {
            fb_device.text_buffer[i] = (uint16_t)0x0720;
        }
    }
}

size_t fb_device_read(vfs_node_t *node, void *buf, size_t len) {
    if (!node || !buf || len == 0) {
        return 0;
    }

    devfs_device_t *device = (devfs_device_t *)node->internal;
    if (!device || !device->private_data) {
        return 0;
    }

    fb_device_t *fbdev = (fb_device_t *)device->private_data;

    if (fbdev->mode == FB_DEVICE_TEXT) {
        if (!fbdev->text_buffer) {
            return 0;
        }

        size_t text_size = 80 * 25 * sizeof(uint16_t);

        if (len > text_size) {
            len = text_size;
        }

        memcpy(buf, fbdev->text_buffer, len);
        return len;
    }

    if (fbdev->mode == FB_DEVICE_FRAMEBUFFER) {
        if (!fb.base) {
            return 0;
        }

        size_t fb_size = (size_t)fb.pitch * fb.height;

        if (len > fb_size) {
            len = fb_size;
        }

        memcpy(buf, (const void *)fb.base, len);
        return len;
    }

    return 0;
}

size_t fb_device_write(vfs_node_t *node, const void *buf, size_t len) {
    if (!node || !buf || len == 0) {
        return 0;
    }

    devfs_device_t *device = (devfs_device_t *)node->internal;

    if (!device || !device->private_data) {
        return 0;
    }

    fb_device_t *fbdev = (fb_device_t *)device->private_data;

    if (fbdev->mode == FB_DEVICE_TEXT) {
        if (!fbdev->text_buffer) {
            return 0;
        }

        size_t text_size = 80 * 25 * sizeof(uint16_t);

        if (len > text_size) {
            len = text_size;
        }

        memcpy(fbdev->text_buffer, buf, len);

        volatile uint16_t *vga = (volatile uint16_t*)0xB8000;

        size_t cells = (len + sizeof(uint16_t) - 1) / sizeof(uint16_t);

        for (size_t i = 0; i < cells; i++) {
            vga[i] = fbdev->text_buffer[i];
        }

        return len;
    }

    if (fbdev->mode == FB_DEVICE_FRAMEBUFFER) {
        if (!fb.base) {
            return 0;
        }

        if (len == sizeof(fb_pixel_t)) {
            fb_pixel_t pixel;
            memcpy(&pixel, buf, sizeof(fb_pixel_t));

            if (pixel.magic == FB_PIXEL_MAGIC) {
                if (pixel.x >= fb.width || pixel.y >= fb.height) {
                    return 0;
                }

                if (fb.bpp != 16 &&
                    fb.bpp != 24 &&
                    fb.bpp != 32) {
                    return 0;
                }

                fb_putpixel(
                    (int)pixel.x,
                    (int)pixel.y,
                    pixel.color
                );

                return sizeof(fb_pixel_t);
            }
        }

        size_t fb_size = (size_t)fb.pitch * fb.height;

        if (len > fb_size) {
            len = fb_size;
        }

        memcpy((void *)fb.base, buf, len);

        return len;
    }

    return 0;
}

void fb_device_clear(void) {
    if (fb_device.mode == FB_DEVICE_FRAMEBUFFER) {
        fb_clear_screen();
        return;
    }

    if (fb_device.mode == FB_DEVICE_TEXT) {
        memset(fb_device.text_buffer, ' ', 80 * 25);

        for (int i = 0; i < 80 * 25; i++) {
            VGA_TEXT_MEMORY[i] = (uint16_t)' ' | ((uint16_t)0x07 << 8);
        }
    }
}

void fb_device_putc(int x, int y, char c, uint32_t color) {
    if (fb_device.mode == FB_DEVICE_FRAMEBUFFER) {
        if (x < 0 || x >= fb_device.cols || y < 0 || y >= fb_device.rows) {
            return;
        }

        fb_putchar_at(x * CHAR_WIDTH, y * CHAR_HEIGHT, c, fb_color_from_kcolor(color));

        return;
    }

    if (fb_device.mode == FB_DEVICE_TEXT) {
        if (x < 0 || x >= 80 || y < 0 || y >= 25) {
            return;
        }

        if (!fb_device.text_buffer) {
            return;
        }

        fb_device.text_buffer[y * 80 + x] = c;

        uint8_t attr = vga_colors[color & 0x0F];

        VGA_TEXT_MEMORY[y * 80 + x] = (uint16_t)(uint8_t)c | ((uint16_t)attr << 8);
    }
}

void fb_device_scroll(void) {
    if (fb_device.mode == FB_DEVICE_FRAMEBUFFER) {
        fb_scroll_screen();
        return;
    }

    if (fb_device.mode == FB_DEVICE_TEXT) {
        memmove(fb_device.text_buffer, fb_device.text_buffer + 80, 80 * 24);

        memset(fb_device.text_buffer + 80 * 24, ' ', 80);

        for (int y = 0; y < 25; y++) {
            for (int x = 0; x < 80; x++) {
                char c = fb_device.text_buffer[y * 80 + x];

                VGA_TEXT_MEMORY[y * 80 + x] = (uint16_t)(uint8_t)c | ((uint16_t)0x07 << 8);
            }
        }
    }
}