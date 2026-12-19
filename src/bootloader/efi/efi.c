#include <bootinfo.h>
#include <elfefi.h>
#include <efi.h>
#include <colorsefi.h>
#include <stdint.h>
#include <gopefi.h>
#include <uefi_fs.h>
#include <stringefi.h>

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

#define BOOT_INFO_ADDR 0x3000
#define PAGE_SIZE      0x1000ULL

#define BL_ERR(st, msg) \
    efi_print(st, EFI_COLOR_WHITE "<" EFI_COLOR_RED " ERROR " EFI_COLOR_WHITE "> " msg "\r\n")

#define BL_INFO(st, msg) \
    efi_print(st, EFI_COLOR_WHITE "<" EFI_COLOR_LIGHTBLUE " BOOTLOADER " EFI_COLOR_WHITE "> " msg "\r\n")

typedef void (*KERNEL_ENTRY)(void);

static EFI_GUID gop_guid = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;

UINT64 efi_prepare_stack(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
    (void)ImageHandle;

    const UINTN pages = 16;

    UINT64 max_address = 0x5FFFF;

    EFI_STATUS status = SystemTable->BootServices->AllocatePages(AllocateMaxAddress, EfiLoaderData, pages, &max_address);

    if (status != EFI_SUCCESS) {
        BL_ERR(SystemTable, "Failed to allocate bootloader stack!");
        return 0;
    }

    return max_address + pages * 0x1000;
}

static void efi_zero_memory(void *ptr, UINT64 size) {
    UINT8 *p = (UINT8 *)ptr;

    while (size && ((UINTN)p & 7)) {
        *p++ = 0;
        size--;
    }

    UINT64 qwords = size / 8;
    UINT64 rest   = size % 8;

    void *dst     = p;

    __asm__ volatile("rep stosq" : "+D"(dst), "+c"(qwords) : "a"((UINT64)0) : "memory");

    p = (UINT8 *)dst;

    for (UINT64 i = 0; i < rest; i++) {
        p[i] = 0;
    }
}

EFI_STATUS EFIAPI efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
    efi_clear_screen(SystemTable);

    efi_print(SystemTable, EFI_COLOR_WHITE "Copyright (C) LambdaOS64\r\n");

    EFI_FILE_PROTOCOL *Root = 0;

    EFI_STATUS status = efi_open_volume(ImageHandle, SystemTable, &Root);

    if (status != EFI_SUCCESS) {
        BL_ERR(SystemTable, "Failed to open volume!");
        return status;
    }

    BL_INFO(SystemTable, "FAT12 volume opened!");
    BL_INFO(SystemTable, "Reading Kernel...");

    EFI_FILE_PROTOCOL *KernelFile = 0;

    status = efi_open_file(Root, L"kernel.elf", &KernelFile);

    if (status != EFI_SUCCESS) {
        BL_ERR(SystemTable, "Failed to load kernel!");
        return status;
    }

    BL_INFO(SystemTable, "Kernel opened!");

    ELF64_HEADER elf;

    status = KernelFile->SetPosition(KernelFile, 0);

    if (status != EFI_SUCCESS) {
        BL_ERR(SystemTable, "Failed to seek kernel!");
        return status;
    }

    UINTN read_size = sizeof(ELF64_HEADER);

    status = KernelFile->Read(KernelFile, &read_size, &elf);

    if (status != EFI_SUCCESS || read_size != sizeof(ELF64_HEADER)) {
        BL_ERR(SystemTable, "Failed to read ELF header!");
        return status != EFI_SUCCESS ? status : EFI_LOAD_ERROR;
    }

    if (elf.e_ident[0] != 0x7F || elf.e_ident[1] != 'E' || elf.e_ident[2] != 'L' || elf.e_ident[3] != 'F') {
        BL_ERR(SystemTable, "Kernel is not an ELF file!");
        return EFI_LOAD_ERROR;
    }

    BL_INFO(SystemTable, "Valid ELF64 kernel!");

    if (elf.e_ident[4] != 2) {
        BL_ERR(SystemTable, "Kernel is not ELF64!");
        return EFI_LOAD_ERROR;
    }

    if (elf.e_machine != 0x3E) {
        BL_ERR(SystemTable, "Kernel is not x86_64!");
        return EFI_LOAD_ERROR;
    }

    BL_INFO(SystemTable, "ELF header parsed!");

    UINT64 entry_phys   = elf.e_entry;
    UINT64 last_alloc_end = 0;
    UINT64 loaded_segments = 0;

    for (UINT16 i = 0; i < elf.e_phnum; i++) {
        ELF64_PROGRAM_HEADER ph;

        status = KernelFile->SetPosition(KernelFile, elf.e_phoff + (UINT64)i * elf.e_phentsize);

        if (status != EFI_SUCCESS) {
            BL_ERR(SystemTable, "Failed to seek program header!");
            return status;
        }

        read_size = sizeof(ELF64_PROGRAM_HEADER);

        status = KernelFile->Read(KernelFile, &read_size, &ph);

        if (status != EFI_SUCCESS || read_size != sizeof(ELF64_PROGRAM_HEADER)) {
            BL_ERR(SystemTable, "Failed to read program header!");
            return status != EFI_SUCCESS ? status : EFI_LOAD_ERROR;
        }

        if (ph.p_type != PT_LOAD) {
            continue;
        }

        if (ph.p_memsz < ph.p_filesz) {
            BL_ERR(SystemTable, "Invalid ELF segment sizes!");
            return EFI_LOAD_ERROR;
        }

        UINT64 seg_start = ph.p_paddr & ~(PAGE_SIZE - 1);
        UINT64 seg_end   = (ph.p_paddr + ph.p_memsz + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

        if (seg_start < last_alloc_end) {
            seg_start = last_alloc_end;
        }

        if (seg_end > seg_start) {
            EFI_PHYSICAL_ADDRESS addr = seg_start;
            UINTN pages = (UINTN)((seg_end - seg_start) / PAGE_SIZE);

            status = SystemTable->BootServices->AllocatePages(AllocateAddress, EfiLoaderData, pages, &addr);

            if (status != EFI_SUCCESS) {
                BL_ERR(SystemTable, "Failed to allocate memory for kernel segment!");
                return status;
            }

            last_alloc_end = seg_end;
        }

        if (ph.p_filesz > 0) {
            status = KernelFile->SetPosition(KernelFile, ph.p_offset);

            if (status != EFI_SUCCESS) {
                BL_ERR(SystemTable, "Failed to seek to kernel segment!");
                return status;
            }

            UINTN segment_size = (UINTN)ph.p_filesz;

            status = KernelFile->Read(KernelFile, &segment_size, (void *)(uintptr_t)ph.p_paddr);

            if (status != EFI_SUCCESS || segment_size != (UINTN)ph.p_filesz) {
                BL_ERR(SystemTable, "Failed to load kernel segment!");
                return status != EFI_SUCCESS ? status : EFI_LOAD_ERROR;
            }
        }

        // BSS nullen
        if (ph.p_memsz > ph.p_filesz) {
            efi_zero_memory((void *)(uintptr_t)(ph.p_paddr + ph.p_filesz), ph.p_memsz - ph.p_filesz);
        }

        if (elf.e_entry >= ph.p_vaddr && elf.e_entry < ph.p_vaddr + ph.p_memsz) {
            entry_phys = ph.p_paddr + (elf.e_entry - ph.p_vaddr);
        }

        loaded_segments++;
    }

    if (loaded_segments == 0) {
        BL_ERR(SystemTable, "No PT_LOAD segment found!");
        return EFI_LOAD_ERROR;
    }

    BL_INFO(SystemTable, "Kernel segments loaded!");

    // ---------------------------------------------------------------- GOP

    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = 0;

    status = SystemTable->BootServices->LocateProtocol(&gop_guid, 0, (void **)&gop);

    if (status != EFI_SUCCESS) {
        BL_ERR(SystemTable, "Failed to locate GOP!");
        return status;
    }

    BL_INFO(SystemTable, "GOP found!");

    // ---------------------------------------------------------------- BootInfo reservieren

    {
        EFI_PHYSICAL_ADDRESS bi_addr = BOOT_INFO_ADDR;
        UINTN bi_pages = (sizeof(BootInfo) + PAGE_SIZE - 1) / PAGE_SIZE;

        status = SystemTable->BootServices->AllocatePages(AllocateAddress, EfiLoaderData, bi_pages, &bi_addr);

        if (status != EFI_SUCCESS) {
            BL_ERR(SystemTable, "Failed to reserve BootInfo memory!");
            return status;
        }
    }

    BootInfo *boot_info = (BootInfo *)(UINTN)BOOT_INFO_ADDR;

    efi_zero_memory(boot_info, sizeof(BootInfo));

    boot_info->magic        = 0x4B545959;
    boot_info->version      = 1;
    boot_info->video_mode   = VIDEO_MODE_FB;
    boot_info->screen_width  = gop->Mode->Info->HorizontalResolution;
    boot_info->screen_height = gop->Mode->Info->VerticalResolution;
    boot_info->bpp          = 32;

    *(uint32_t *)(boot_info->fb_mode + 0x10) = gop->Mode->Info->PixelsPerScanLine;

    EFI_PHYSICAL_ADDRESS fb = gop->Mode->FrameBufferBase;

    if (fb > UINT32_MAX) {
        BL_ERR(SystemTable, "Framebuffer address exceeds 32-bit range!");
        return EFI_UNSUPPORTED;
    }

    boot_info->framebuffer = (uint32_t)fb;

    // ---------------------------------------------------------------- Memory Map Buffer allokieren

    UINTN memory_map_size = 0;
    UINTN map_key = 0;
    UINTN descriptor_size = 0;
    UINT32 descriptor_version = 0;

    status = SystemTable->BootServices->GetMemoryMap(&memory_map_size, 0, &map_key, &descriptor_size, &descriptor_version);

    if (status != EFI_BUFFER_TOO_SMALL) {
        BL_ERR(SystemTable, "Get Memory Map failed!");
        return status;
    }

    UINTN alloc_size = memory_map_size + 8 * descriptor_size;

    EFI_MEMORY_DESCRIPTOR *memory_map = 0;

    status = SystemTable->BootServices->AllocatePool(EfiLoaderData, alloc_size, (void **)&memory_map);

    if (status != EFI_SUCCESS) {
        BL_ERR(SystemTable, "Failed to allocate memory map buffer!");
        return status;
    }

    BL_INFO(SystemTable, "Exiting boot services...");

    for (;;) {
        memory_map_size = alloc_size;

        status = SystemTable->BootServices->GetMemoryMap(&memory_map_size, memory_map, &map_key, &descriptor_size, &descriptor_version);

        if (status != EFI_SUCCESS) {
            return status;
        }

        status = SystemTable->BootServices->ExitBootServices(ImageHandle, map_key);

        if (status == EFI_SUCCESS) {
            break;
        }
    }

    UINTN entry_count = memory_map_size / descriptor_size;
    uint32_t mem_count = 0;
    uint8_t *ptr = boot_info->mem;

    for (UINTN i = 0; i < entry_count; i++) {
        EFI_MEMORY_DESCRIPTOR *desc = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)memory_map + i * descriptor_size);

        if (mem_count >= MAX_MEMORY_ENTRIES) {
            break;
        }

        uint32_t type;

        switch (desc->Type) {
            case EfiConventionalMemory:
            case EfiLoaderCode:
            case EfiBootServicesCode:
            case EfiBootServicesData:
                type = 1; // usable (Loader/BootServices-Speicher ist nach dem Exit frei)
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
                type = 2; // reserved
                break;
        }

        *(uint64_t *)(ptr + 0)  = desc->PhysicalStart;
        *(uint64_t *)(ptr + 8)  = desc->NumberOfPages * 4096ULL;
        *(uint32_t *)(ptr + 16) = type;
        *(uint32_t *)(ptr + 20) = 0;

        ptr += 24;
        mem_count++;
    }

    boot_info->mem_entires = mem_count;

    // ---------------------------------------------------------------- Kernel Jump

    KERNEL_ENTRY kernel_entry = (KERNEL_ENTRY)(UINT64)entry_phys;

    kernel_entry();

    for (;;) {
        __asm__ volatile ("hlt");
    }

    return EFI_SUCCESS;
}