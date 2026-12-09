#include <stdint.h>

#define FB_BLACK        "\x01"
#define FB_RED          "\x02"
#define FB_GREEN        "\x03"
#define FB_YELLOW       "\x04"
#define FB_BLUE         "\x05"
#define FB_MAGENTA      "\x06"
#define FB_CYAN         "\x07"
#define FB_WHITE        "\x08"

#define FB_BRIGHT_BLACK   "\x11"
#define FB_BRIGHT_RED     "\x12"
#define FB_BRIGHT_GREEN   "\x13"
#define FB_BRIGHT_YELLOW  "\x14"
#define FB_BRIGHT_BLUE    "\x15"
#define FB_BRIGHT_MAGENTA "\x16"
#define FB_BRIGHT_CYAN    "\x17"
#define FB_BRIGHT_WHITE   "\x18"

static const uint32_t fb_dark_colors[] = {
    0x000000, // black
    0xAA0000, // red
    0x00AA00, // green
    0xAA5500, // yellow
    0x0000AA, // blue
    0xAA00AA, // magenta
    0x00AAAA, // cyan
    0xAAAAAA  // white (light gray)
};

static const uint32_t fb_bright_colors[] = {
    0x555555, // bright black (dark gray)
    0xFF5555, // bright red
    0x55FF55, // bright green
    0xFFFF55, // bright yellow
    0x5555FF, // bright blue
    0xFF55FF, // bright magenta
    0x55FFFF, // bright cyan
    0xFFFFFF  // bright white
};
