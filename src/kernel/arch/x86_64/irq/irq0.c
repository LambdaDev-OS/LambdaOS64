#include <fb.h>
#include <pit.h>
#include <scheduler.h>
#include <stdint.h>
#include <ports.h>
#include <kprint.h>
#include <bootinfo.h>
#include <proc.h>

void irq0_handler(void) {
    pit_tick_handler();

    if (boot_info->video_mode == VIDEO_MODE_FB) {
        fb_cursor_tick();
    }

    proc_refresh_tasks();

    scheduler_tick();
}