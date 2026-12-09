#include <stdint.h>
#include <kcolors.h>
#include <tty.h>

uint8_t vga_color_from_kcolor(KColor color);
uint32_t fb_color_from_kcolor(KColor color);

void check_video_mode(void);
void kputchar_at(int x, int y, char c, uint32_t color);
void kputc(char c);
void kprintf(const char* fmt, ...);
void kcursor(int x, int y);
void initcursor();
void kclear_screen();
void kscroll_screen(void);
void log_error(const char *fmt, ...);
void log_kernel(const char *fmt, ...);
void log_tty_ready(tty_t *t);

int height(void);
int width(void);
int get_cursor_x(void);
int get_cursor_y(void);

extern int fb_x;
extern int fb_y;

extern bool tty_active;