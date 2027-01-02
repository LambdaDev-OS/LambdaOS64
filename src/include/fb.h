#ifndef FB_H
#define FB_H

#include <vfs.h>
#include <stdarg.h>
#include <stdint.h>
#include <stddef.h>

#define CURSOR_WIDTH 2
#define CURSOR_HEIGHT 16

#define FB_PIXEL_MAGIC 0x46504258u

typedef struct vfs_node vfs_node_t;

typedef enum {
    FB_DEVICE_TEXT,
    FB_DEVICE_FRAMEBUFFER
} fb_device_mode_t;

typedef struct {
    uint16_t pitch;
    uint16_t width;
    uint16_t height;
    uint8_t  bpp;
    uint64_t physbase;

    volatile uint8_t *base;

    uint8_t *backbuffer;
    uint32_t backbuffer_size;
} FBInfo;

typedef struct {
    fb_device_mode_t mode;

    uint16_t *text_buffer;
    uint32_t cols;
    uint32_t rows;
} fb_device_t;

typedef struct {
    uint32_t magic;
    uint32_t x;
    uint32_t y;
    uint32_t color;
} fb_pixel_t;

extern fb_device_t fb_device;

extern FBInfo fb;

extern uint32_t FB_DEFAULT_FG;
extern uint32_t FB_DEFAULT_BG;

extern uint32_t fb_fg;
extern uint32_t fb_bg;

void map_framebuffer();
void fb_init();
void fb_set_fg(uint32_t fg);
void fb_set_bg(uint32_t bg);
void fb_putpixel(int x, int y, uint32_t color);
void fb_draw_circle(int cx, int cy, int r, uint32_t color);
void fb_put_bg_at(int x, int y, uint32_t bg);
void fb_putchar_at(int x, int y, char c, uint32_t color);
void fb_putc(char c);
void fb_print(const char* s);
void fb_printf(const char* fmt, va_list args);
void fb_clear_screen();
void fb_debug_glyph(char c);
void fb_test_rect(void);
void fb_move_cursor(int x, int y);
void gradientTest(void);
void atom_putpixel(uint8_t *buffer, int x, int y, uint32_t color);
void fb_scroll_screen(void);
void fb_cursor_draw(void);
void fb_cursor_erase(void);
void fb_cursor_tick(void);
void fb_print_at(int x, int y, const char *s, uint32_t color);
void fb_device_init(void);
void fb_device_clear(void);
void fb_device_putc(int x, int y, char c, uint32_t);
void fb_device_scroll(void);

size_t fb_device_read(vfs_node_t *node, void *buf, size_t len);
size_t fb_device_write(vfs_node_t *node, const void *buf, size_t len);

#endif
