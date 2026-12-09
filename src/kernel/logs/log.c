#include <stdint.h>
#include <vfs.h>
#include <tty.h>
#include <devfs.h>
#include <kprint.h>
#include <colors.h>

void log_run(void) {
    tty_t *t0 = create_tty("/dev/tty0");

    if (!t0) {
        log_error("Creation of TTY1 failed!\n");
        return;
    }
    
    log_tty_ready(t0);
}