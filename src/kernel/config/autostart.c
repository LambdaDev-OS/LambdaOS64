#include <stdint.h>
#include <stddef.h>
#include <vfs.h>
#include <string.h>
#include <tty.h>
#include <kprint.h>
#include <config_kernel.h>

volatile bool shell_ready = false;
volatile bool logs_ready = false;

void autostart_apply(void) {
    vfs_node_t *file = vfs_resolve_path("/etc/autostart");

    if (!file || file->is_dir) {
        log_error("autostart: /etc/autostart not found!\n");
        return;
    }

    char buf[128];

    file->read_offset = 0;
    
    size_t n = vfs_read(file, buf, sizeof(buf) - 1);

    if (n >= sizeof(buf)) {
        return;
    }

    buf[n] = '\0';

    if (strncmp(buf, "autostart=", 10) != 0) {
        log_error("autostart: invalid config!\n");
        return;
    }

    char *path = buf + 10;

    for (char *p = path; *p; p++) {
        if (*p == '\n' || *p == '\r' || *p == ' ') {
            *p = '\0';
            break;
        }
    }

    tty_t *tty = create_tty(path);

    if (!tty) {
        log_error("autostart: Invalid TTY!\n");
        return;
    }

    tty_switch((int)(tty - tty_get(0)));
}
