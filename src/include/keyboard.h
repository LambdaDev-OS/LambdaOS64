#include <stdint.h>
#include <vfs.h>

#ifndef KEYBOARD_H
#define KEYBOARD_H

#define KEY_UP     ((char)0xF1)
#define KEY_DOWN   ((char)0xF2)
#define KEY_LEFT   ((char)0xF3)
#define KEY_RIGHT  ((char)0xF4)
#define KBD_BUF_SIZE 128

void keyboard_handler(void);
void flush_keyboard_buffer();
void keyboard_handle_scancode(uint8_t sc);
void shell_readline(vfs_node_t *tty, char *out, int max);
void keyboard_poll(void);
void handle_extended_key(uint8_t sc);

char get_char_from_keyboard();
char get_char_from_keyboard_nonblocking(void);

extern volatile uint8_t last_scancode;

extern volatile bool shell_clear_requested;

extern bool extended;
extern bool keyboard_enabled;
extern bool keyboard_enabled;

extern char prompt[15];

extern volatile int keyboard_debug_count;

#endif