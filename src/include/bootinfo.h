#ifndef BOOTINFO_H
#define BOOTINFO_H

#include <stdint.h>
#include <stddef.h>

#define MAX_MEMORY_ENTRIES 64
#define BOOT_TYPE_ADDR 0x4FFC
#define BOOT_TYPE_BIOS 1
#define BOOT_TYPE_UEFI 2
#define BOOT_INFO_ADDR 0x3000
#define VIDEO_MODE_TEXT 0x0
#define VIDEO_MODE_FB  0x1
#define VIDEO_MODE_GOP 0x2

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t version;
    uint32_t video_mode;
    uint32_t screen_width;
    uint32_t screen_height;
    uint32_t bpp;
    uint32_t framebuffer;
    uint16_t mem_entires;

    uint8_t reserved[2];

    uint8_t fb_ctrl[0x200];
    uint8_t fb_mode[0x100];
    char fb_oem[0x100];

    uint8_t mem[64 * 24];
    uint8_t drive;

    uint64_t boot_partition_lba;

    uint32_t mbr_signature;

    uint8_t reserved2[3];

    uint32_t fb_pitch;
    uint32_t reserved3;
    uint64_t fb_virt;
    uint32_t fb_size;

    uint32_t reserved4;
    uint64_t fb_pdpt_entry;
} BootInfo;

_Static_assert(offsetof(BootInfo, drive) == 0xA20, "BootInfo drive offset mismatch");
_Static_assert(offsetof(BootInfo, boot_partition_lba) == 0xA21, "BootInfo partition LBA offset mismatch");
_Static_assert(offsetof(BootInfo, mbr_signature) == 0xA29, "BootInfo MBR signature offset mismatch");
_Static_assert(offsetof(BootInfo, fb_pitch) == 0xA30, "BootInfo fb_pitch offset mismatch");
_Static_assert(offsetof(BootInfo, fb_virt)  == 0xA38, "BootInfo fb_virt offset mismatch");
_Static_assert(offsetof(BootInfo, fb_size)  == 0xA40, "BootInfo fb_size offset mismatch");

extern BootInfo *boot_info;

void boot_info_relocate(void);

#endif