#include <string.h>
#include <stdint.h>

#ifndef KCOLOR_H
#define KCOLOR_H

#define KPRINT_BUFFER_SIZE 1024

#define KCOLOR_RESET "\033[0m"
#define KCOLOR_BLACK "\033[0;30m"
#define KCOLOR_RED "\033[0;31m"
#define KCOLOR_GREEN "\033[0;32m"
#define KCOLOR_YELLOW "\033[0;33m"
#define KCOLOR_BLUE "\033[0;34m"
#define KCOLOR_MAGENTA "\033[0;35m"
#define KCOLOR_CYAN "\033[0;36m"
#define KCOLOR_WHITE "\033[0;37m"

#define KCOLOR_BRIGHT_BLACK "\033[1;30m"
#define KCOLOR_BRIGHT_RED "\033[1;31m"
#define KCOLOR_BRIGHT_GREEN "\033[1;32m"
#define KCOLOR_BRIGHT_YELLOW "\033[1;33m"
#define KCOLOR_BRIGHT_BLUE "\033[1;34m"
#define KCOLOR_BRIGHT_MAGENTA "\033[1;35m"
#define KCOLOR_BRIGHT_CYAN "\033[1;36m"
#define KCOLOR_BRIGHT_WHITE "\033[1;37m"

int krpint_is_color_code(const char* str);
uint8_t kprint_ansi_to_fb(const char* str);

typedef enum {
    KCOLOR_BLACK_ID = 0,
    KCOLOR_RED_ID,
    KCOLOR_GREEN_ID,
    KCOLOR_YELLOW_ID,
    KCOLOR_BLUE_ID,
    KCOLOR_MAGENTA_ID,
    KCOLOR_CYAN_ID,
    KCOLOR_WHITE_ID,

    KCOLOR_BRIGHT_BLACK_ID,
    KCOLOR_BRIGHT_RED_ID,
    KCOLOR_BRIGHT_GREEN_ID,
    KCOLOR_BRIGHT_YELLOW_ID,
    KCOLOR_BRIGHT_BLUE_ID,
    KCOLOR_BRIGHT_MAGENTA_ID,
    KCOLOR_BRIGHT_CYAN_ID,
    KCOLOR_BRIGHT_WHITE_ID
} KColor;

static const uint32_t fb_colors[] = {
    0x000000, // black
    0xAA0000, // red
    0x00AA00, // green
    0xAA5500, // yellow
    0x0000AA, // blue
    0xAA00AA, // magenta
    0x00AAAA, // cyan
    0xAAAAAA, // white

    0x555555, // bright black
    0xFF5555, // bright red
    0x55FF55, // bright green
    0xFFFF55, // bright yellow
    0x5555FF, // bright blue
    0xFF55FF, // bright magenta
    0x55FFFF, // bright cyan
    0xFFFFFF  // bright white
};

static const uint8_t vga_colors[] = {
    0x00, // black
    0x04, // red
    0x02, // green
    0x06, // yellow / brown
    0x01, // blue
    0x05, // magenta
    0x03, // cyan
    0x07, // white

    0x08, // bright black
    0x0C, // bright red
    0x0A, // bright green
    0x0E, // bright yellow
    0x09, // bright blue
    0x0D, // bright magenta
    0x0B, // bright cyan
    0x0F  // bright white
};

#endif