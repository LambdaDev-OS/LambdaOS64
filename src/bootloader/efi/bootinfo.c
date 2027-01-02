#include <efiboot.h>
#include <stringefi.h>

BootInfo *boot_info = (BootInfo *)BOOT_INFO_ADDR;

#define EfiReservedMemoryType      0
#define EfiLoaderCode              1
#define EfiBootServicesCode        3
#define EfiBootServicesData        4
#define EfiRuntimeServicesCode     5
#define EfiRuntimeServicesData     6
#define EfiConventionalMemory      7
#define EfiUnusableMemory          8
#define EfiACPIReclaimMemory       9
#define EfiACPIMemoryNVS           10
#define EfiMemoryMappedIO          11
#define EfiMemoryMappedIOPortSpace 12
#define EfiPalCode                 13
#define EfiPersistentMemory        14

EFI_STATUS bootinfo_init(EFI_SYSTEM_TABLE *SystemTable, EFI_GRAPHICS_OUTPUT_PROTOCOL *gop) {
    EFI_STATUS status;

    EFI_PHYSICAL_ADDRESS bi_addr = BOOT_INFO_ADDR;

    UINTN bi_pages = (sizeof(BootInfo) + PAGE_SIZE - 1) / PAGE_SIZE;

    status = SystemTable->BootServices->AllocatePages(AllocateAddress, EfiLoaderData, bi_pages, &bi_addr);

    if (status != EFI_SUCCESS) {
        BL_ERR(SystemTable, "BootInfo allocation failed!");
        return status;
    }

    boot_info = (BootInfo *)(UINTN)BOOT_INFO_ADDR;

    efi_zero_memory(boot_info, sizeof(BootInfo));

    boot_info->magic = 0x4B545959;
    boot_info->version = 1;
    boot_info->video_mode = VIDEO_MODE_FB;
    boot_info->screen_width = gop->Mode->Info->HorizontalResolution;
    boot_info->screen_height = gop->Mode->Info->VerticalResolution;
    boot_info->bpp = 32;
    boot_info->framebuffer = gop->Mode->FrameBufferBase;
    boot_info->fb_pitch = gop->Mode->Info->PixelsPerScanLine * 4;

    *(UINT32*)(boot_info->fb_mode + 0x10) = gop->Mode->Info->PixelsPerScanLine;

    if (gop->Mode->FrameBufferSize > UINT32_MAX) {
        BL_ERR(SystemTable, "Framebuffer too large!");

        return EFI_UNSUPPORTED;
    }

    return EFI_SUCCESS;
}

BOOLEAN setup_framebuffer(EFI_SYSTEM_TABLE *SystemTable, EFI_GRAPHICS_OUTPUT_PROTOCOL *gop) {
    UINT64 fb_phys = gop->Mode->FrameBufferBase;
    UINT64 fb_size = gop->Mode->FrameBufferSize;

    if (!fb_size || fb_size > ONE_GB) {
        return 0;
    }

    UINT64 aligned_fb = align_down(fb_phys, HUGE_SIZE);
    UINT64 offset = fb_phys - aligned_fb;

    UINT64 mapped_size = align_up(offset + fb_size, HUGE_SIZE);

    if (mapped_size > ONE_GB) {
        return 0;
    }

    UINT64 pd_phys = allocate_table_page(SystemTable);

    if (!pd_phys) {
        return 0;
    }

    UINT64 *pd = table_ptr(pd_phys);
    UINT64 pages = mapped_size / HUGE_SIZE;

    for (UINT64 i = 0; i < pages; i++) {
        pd[i] = ((aligned_fb + i * HUGE_SIZE) & ADDR_MASK) | PAGE_PRESENT | PAGE_RW | PAGE_HUGE;
    }

    boot_info->fb_pdpt_entry = pd_phys | PAGE_PRESENT | PAGE_RW;
    boot_info->fb_virt = FB_VIRT_BASE + offset;
    boot_info->fb_size = (UINT32)fb_size;

    return 1;
}

void fill_memory_map(EFI_MEMORY_DESCRIPTOR *map, UINTN map_size, UINTN descriptor_size) {
    boot_info->mem_entires = 0;

    UINTN count = map_size / descriptor_size;

    for (UINTN i = 0; i < count; i++) {
        EFI_MEMORY_DESCRIPTOR *desc = (EFI_MEMORY_DESCRIPTOR*)((UINT8 *)map + i * descriptor_size);

        UINT32 type = 2;

        switch (desc->Type) {
            case EfiConventionalMemory:
                type = 1;
                break;

            case EfiACPIReclaimMemory:
                type = 3;
                break;

            case EfiACPIMemoryNVS:
                type = 4;
                break;

            case EfiUnusableMemory:
                type = 5;
                break;

            default:
                type = 2;
                break;
        }

        UINT64 length = desc->NumberOfPages * PAGE_SIZE;

        if (!length) {
            continue;
        }

        UINT16 entries = boot_info->mem_entires;

        if (entries > 0) {
            UINT8 *last = boot_info->mem + (entries - 1) * 24;

            UINT64 last_base = *(UINT64 *)(last + 0);
            UINT64 last_size = *(UINT64 *)(last + 8);
            UINT32 last_type = *(UINT32 *)(last + 16);

            if (last_type == type &&
                last_base + last_size == desc->PhysicalStart) {
                *(UINT64 *)(last + 8) = last_size + length;
                continue;
            }
        }

        if (entries >= MAX_MEMORY_ENTRIES) {
            continue;
        }

        UINT8 *dst = boot_info->mem + entries * 24;

        *(UINT64*)(dst + 0) = desc->PhysicalStart;
        *(UINT64*)(dst + 8) = length;
        *(UINT32*)(dst + 16) = type;
        *(UINT32*)(dst + 20) = 0;

        boot_info->mem_entires++;
    }
}

UINT64 find_max_phys(EFI_MEMORY_DESCRIPTOR *map, UINTN map_size, UINTN descriptor_size) {
    UINT64 max = 0;

    if (!descriptor_size) {
        return 0;
    }

    UINTN count = map_size / descriptor_size;

    for (UINTN i = 0; i < count; i++) {
        EFI_MEMORY_DESCRIPTOR *desc = (EFI_MEMORY_DESCRIPTOR*)((UINT8*)map + i * descriptor_size);

        UINT64 end = desc->PhysicalStart + desc->NumberOfPages * PAGE_SIZE;

        if (end > max) {
            max = end;
        }
    }

    return max;
}