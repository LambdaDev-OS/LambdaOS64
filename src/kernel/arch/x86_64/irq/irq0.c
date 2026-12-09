#include <fb.h>
#include <pit.h>
#include <scheduler.h>
#include <stdint.h>
#include <ports.h>
#include <kprint.h>
#include <bootinfo.h>

void irq0_handler(void) {
    pit_tick_handler();
    scheduler_tick();
}