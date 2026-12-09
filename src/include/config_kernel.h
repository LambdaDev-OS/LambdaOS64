#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <tty.h>
#include <kprint.h>

extern volatile bool shell_ready;
extern volatile bool logs_ready;

void autostart_apply(void);