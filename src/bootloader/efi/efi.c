#include <bootinfo.h>
#include <elfefi.h>
#include <efi.h>
#include <colorsefi.h>
#include <stdint.h>
#include <stddef.h>
#include <gopefi.h>
#include <uefi_fs.h>
#include <stringefi.h>

#define PAGE_SIZE       0x1000ULL
#define HUGE_SIZE       0x200000ULL
#define ONE_GB          0x40000000ULL

#define BOOT_INFO_ADDR  0x3000ULL

#define KERNEL_LMA      0x00100000ULL
#define KERNEL_OFFSET   0xFFFFFFFF7FF00000ULL

#define HHDM_BASE       0xFFFF800000000000ULL
#define FB_VIRT_BASE    0xFFFFFFFF40000000ULL

#define PAGE_PRESENT    0x001ULL
#define PAGE_RW         0x002ULL
#define PAGE_HUGE       0x080ULL
#define ADDR_MASK       0x000FFFFFFFFFF000ULL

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

#define BL_ERR(st, msg) \
    efi_print(st, EFI_COLOR_WHITE "<" EFI_COLOR_RED " ERROR " EFI_COLOR_WHITE "> " msg "\r\n")

#define BL_INFO(st, msg) \
    efi_print(st, EFI_COLOR_WHITE "<" EFI_COLOR_LIGHTBLUE " BOOTLOADER " EFI_COLOR_WHITE "> " msg "\r\n")

typedef void (*KERNEL_ENTRY)(void);

static EFI_GUID gop_guid = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;

static UINT64 kernel_phys_end = KERNEL_LMA;
static UINT64 kernel_phys_start = UINT64_MAX;
static UINT64 kernel_entry = 0;

static UINT64 pml4_phys = 0;
static UINT64 max_phys_addr = 0;

BootInfo *boot_info = (BootInfo *)BOOT_INFO_ADDR;

UINT64 efi_prepare_stack(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
    (void)ImageHandle;

    const UINTN pages = 16;
    UINT64 address = 0x5FFFF;

    EFI_STATUS status = SystemTable->BootServices->AllocatePages(AllocateMaxAddress, EfiLoaderData, pages, &address);

    if (status != EFI_SUCCESS) {
        BL_ERR(SystemTable, "Failed to allocate bootloader stack!");
        return 0;
    }

    return address + pages * PAGE_SIZE;
}

static void efi_zero_memory(void *ptr, UINT64 size) {
    UINT8 *p = (UINT8 *)ptr;

    while (size && ((UINTN)p & 7)) {
        *p++ = 0;
        size--;
    }

    UINT64 qwords = size / 8;
    UINT64 rest = size % 8;

    void *dst = p;

    __asm__ volatile("rep stosq" : "+D"(dst), "+c"(qwords) : "a"((UINT64)0) : "memory");

    p = (UINT8 *)dst;

    for (UINT64 i = 0; i < rest; i++) {
        p[i] = 0;
    }
}


static UINT64 align_down(UINT64 value, UINT64 alignment) {
    return value & ~(alignment - 1);
}


static UINT64 align_up(UINT64 value, UINT64 alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

static UINT64 allocate_table_page(EFI_SYSTEM_TABLE *SystemTable) {
    EFI_PHYSICAL_ADDRESS address = max_phys_addr - PAGE_SIZE;
    EFI_STATUS status = SystemTable->BootServices->AllocatePages(AllocateMaxAddress, EfiLoaderData, 1, &address);

    if (status != EFI_SUCCESS) {
        return 0;
    }

    efi_zero_memory((void *)(UINTN)address, PAGE_SIZE);

    return address;
}


static UINT64 *table_ptr(UINT64 phys) {
    return (UINT64 *)(UINTN)phys;
}

static UINT64 *get_or_create_table(EFI_SYSTEM_TABLE *SystemTable, UINT64 *parent, UINT64 index) {
    UINT64 entry = parent[index];

    if (entry & PAGE_PRESENT) {
        if (entry & PAGE_HUGE) {
            return 0;
        }

        return table_ptr(entry & ADDR_MASK);
    }

    UINT64 phys = allocate_table_page(SystemTable);

    if (!phys) {
        return 0;
    }

    parent[index] = phys | PAGE_PRESENT | PAGE_RW;

    return table_ptr(phys);
}

static BOOLEAN map_2m(EFI_SYSTEM_TABLE *SystemTable, UINT64 virt, UINT64 phys) {
    if ((virt & (HUGE_SIZE - 1)) || (phys & (HUGE_SIZE - 1))) {
        return 0;
    }

    UINT64 *pml4 = table_ptr(pml4_phys);
    UINT64 *pdpt = get_or_create_table(SystemTable, pml4, (virt >> 39) & 0x1FF);

    if (!pdpt) {
        return 0;
    }

    UINT64 *pd = get_or_create_table(SystemTable, pdpt, (virt >> 30) & 0x1FF);

    if (!pd) {
        return 0;
    }

    UINT64 index = (virt >> 21) & 0x1FF;

    if (pd[index] & PAGE_PRESENT) {
        return 0;
    }

    pd[index] = (phys & ADDR_MASK) | PAGE_PRESENT | PAGE_RW | PAGE_HUGE;

    return 1;
}

static BOOLEAN map_4k(EFI_SYSTEM_TABLE *SystemTable, UINT64 virt, UINT64 phys) {
    if ((virt & (PAGE_SIZE - 1)) || (phys & (PAGE_SIZE - 1))) {
        return 0;
    }

    UINT64 *pml4 = table_ptr(pml4_phys);
    UINT64 *pdpt = get_or_create_table(SystemTable, pml4, (virt >> 39) & 0x1FF);

    if (!pdpt) {
        return 0;
    }

    UINT64 *pd = get_or_create_table(SystemTable, pdpt, (virt >> 30) & 0x1FF);

    if (!pd) {
        return 0;
    }

    UINT64 *pt = get_or_create_table(SystemTable, pd, (virt >> 21) & 0x1FF);

    if (!pt) {
        return 0;
    }

    UINT64 index = (virt >> 12) & 0x1FF;

    if (pt[index] & PAGE_PRESENT) {
        return 0;
    }

    pt[index] = (phys & ADDR_MASK) | PAGE_PRESENT | PAGE_RW;

    return 1;
}

static UINT64 find_max_phys(EFI_MEMORY_DESCRIPTOR *map, UINTN map_size, UINTN descriptor_size) {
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

static BOOLEAN setup_paging(EFI_SYSTEM_TABLE *SystemTable) {
    pml4_phys = allocate_table_page(SystemTable);

    if (!pml4_phys) {
        return 0;
    }

    UINT64 limit = align_up(max_phys_addr, HUGE_SIZE);

    for (UINT64 phys = 0; phys < limit; phys += HUGE_SIZE) {
        if (!map_2m(SystemTable, phys, phys)) {
            return 0;
        }
    }

    for (UINT64 phys = 0; phys < limit; phys += HUGE_SIZE) {
        if (!map_2m(SystemTable, HHDM_BASE + phys, phys)) {
            return 0;
        }
    }

    UINT64 start = align_down(kernel_phys_start, PAGE_SIZE);
    UINT64 end = align_up(kernel_phys_end, PAGE_SIZE);

    for (UINT64 phys = start; phys < end; phys += PAGE_SIZE) {
        if (!map_4k(SystemTable, KERNEL_OFFSET + phys, phys)) {
            return 0;
        }
    }

    return 1;
}

static BOOLEAN setup_framebuffer(EFI_SYSTEM_TABLE *SystemTable, EFI_GRAPHICS_OUTPUT_PROTOCOL *gop) {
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

static void fill_memory_map(EFI_MEMORY_DESCRIPTOR *map, UINTN map_size, UINTN descriptor_size) {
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

EFI_STATUS EFIAPI efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
    efi_clear_screen(SystemTable);

    efi_print(SystemTable, EFI_COLOR_WHITE "Copyright (C) LambdaOS64\r\n");

    EFI_FILE_PROTOCOL *Root = 0;
    EFI_FILE_PROTOCOL *KernelFile = 0;

    EFI_STATUS status = efi_open_volume(ImageHandle, SystemTable, &Root);

    if (status != EFI_SUCCESS) {
        BL_ERR(SystemTable, "Failed to open volume!");
        return status;
    }

    status = efi_open_file(Root, L"kernel.elf", &KernelFile);

    if (status != EFI_SUCCESS) {
        BL_ERR(SystemTable, "Failed to open kernel!");
        return status;
    }

    ELF64_HEADER elf;

    status = KernelFile->SetPosition(KernelFile, 0);

    if (status != EFI_SUCCESS) {
        return status;
    }

    UINTN read_size = sizeof(elf);

    status = KernelFile->Read(KernelFile, &read_size, &elf);

    if (status != EFI_SUCCESS || read_size != sizeof(elf)) {
        return EFI_LOAD_ERROR;
    }

    if (elf.e_ident[0] != 0x7F || elf.e_ident[1] != 'E' || elf.e_ident[2] != 'L' || elf.e_ident[3] != 'F' || elf.e_ident[4] != 2 || elf.e_machine != 0x3E || elf.e_phentsize < sizeof(ELF64_PROGRAM_HEADER)) {
        BL_ERR(SystemTable, "Invalid kernel ELF!");
        return EFI_LOAD_ERROR;
    }

    BL_INFO(SystemTable, "ELF header validated!");

    UINT32 loaded_segments = 0;
    BOOLEAN entry_found = 0;

    for (UINT16 i = 0; i < elf.e_phnum; i++) {
        ELF64_PROGRAM_HEADER ph;

        status = KernelFile->SetPosition(KernelFile, elf.e_phoff + (UINT64)i * elf.e_phentsize);

        if (status != EFI_SUCCESS) {
            return status;
        }

        read_size = sizeof(ph);

        status = KernelFile->Read(KernelFile, &read_size, &ph);

        if (status != EFI_SUCCESS || read_size != sizeof(ph)) {
            return EFI_LOAD_ERROR;
        }

        if (ph.p_type != PT_LOAD) {
            continue;
        }

        if (ph.p_memsz < ph.p_filesz || (ph.p_memsz == 0 && ph.p_filesz != 0) || ph.p_paddr > UINT64_MAX - ph.p_memsz || ph.p_vaddr > UINT64_MAX - ph.p_memsz || ph.p_offset > UINT64_MAX - ph.p_filesz) {

            BL_ERR(SystemTable, "Invalid ELF segment!");
            return EFI_LOAD_ERROR;
        }

        if (ph.p_memsz == 0) {
            continue;
        }

        UINT64 seg_start = align_down(ph.p_paddr, PAGE_SIZE);
        UINT64 seg_end = align_up(ph.p_paddr + ph.p_memsz, PAGE_SIZE);

        UINTN pages = (UINTN)((seg_end - seg_start) / PAGE_SIZE);

        EFI_PHYSICAL_ADDRESS address = seg_start;

        status = SystemTable->BootServices->AllocatePages(AllocateAddress, EfiLoaderData, pages, &address);

        if (status != EFI_SUCCESS) {
            BL_ERR(SystemTable, "Kernel segment allocation failed!");
            return status;
        }

        if (ph.p_filesz) {
            status = KernelFile->SetPosition(KernelFile, ph.p_offset);

            if (status != EFI_SUCCESS) {
                return status;
            }

            UINTN segment_size = (UINTN)ph.p_filesz;

            status = KernelFile->Read(KernelFile, &segment_size, (void *)(UINTN)ph.p_paddr);

            if (status != EFI_SUCCESS || segment_size != (UINTN)ph.p_filesz) {
                return EFI_LOAD_ERROR;
            }
        }

        if (ph.p_memsz > ph.p_filesz) {
            efi_zero_memory((void*)(UINTN)(ph.p_paddr + ph.p_filesz), ph.p_memsz - ph.p_filesz);
        }

        if (ph.p_paddr < kernel_phys_start) {
            kernel_phys_start = ph.p_paddr;
        }

        if (ph.p_paddr + ph.p_memsz > kernel_phys_end) {
            kernel_phys_end = ph.p_paddr + ph.p_memsz;
        }

        if (elf.e_entry >= ph.p_vaddr &&
            elf.e_entry < ph.p_vaddr + ph.p_memsz) {
            kernel_entry = elf.e_entry;
            entry_found = 1;
        }

        loaded_segments++;
    }

    if (!loaded_segments || !entry_found) {
        BL_ERR(SystemTable, "Kernel entry or segments missing!");
        return EFI_LOAD_ERROR;
    }

    BL_INFO(SystemTable, "Kernel segments loaded!");

    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = 0;

    status = SystemTable->BootServices->LocateProtocol(&gop_guid, 0, (void **)&gop);

    if (status != EFI_SUCCESS || !gop || !gop->Mode || !gop->Mode->Info) {
        BL_ERR(SystemTable, "GOP unavailable!");
        return EFI_UNSUPPORTED;
    }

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

    UINTN memory_map_size = 0;
    UINTN map_key = 0;
    UINTN descriptor_size = 0;
    UINT32 descriptor_version = 0;

    status = SystemTable->BootServices->GetMemoryMap(&memory_map_size, 0, &map_key, &descriptor_size, &descriptor_version);

    if (status != EFI_BUFFER_TOO_SMALL || !descriptor_size) {
        BL_ERR(SystemTable, "Initial memory map failed!");
        return status;
    }

    UINTN alloc_size = memory_map_size + 64 * descriptor_size;

    EFI_MEMORY_DESCRIPTOR *memory_map = 0;

    status = SystemTable->BootServices->AllocatePool(EfiLoaderData, alloc_size, (void **)&memory_map);

    if (status != EFI_SUCCESS) {
        return status;
    }

    memory_map_size = alloc_size;

    status = SystemTable->BootServices->GetMemoryMap(&memory_map_size, memory_map, &map_key, &descriptor_size, &descriptor_version);

    if (status != EFI_SUCCESS) {
        return status;
    }

    max_phys_addr = find_max_phys(memory_map, memory_map_size, descriptor_size);

    if (max_phys_addr < ONE_GB) {
        max_phys_addr = ONE_GB;
    }

    BL_INFO(SystemTable, "Building page tables...");

    if (!setup_paging(SystemTable)) {
        BL_ERR(SystemTable, "Page-table construction failed!");
        return EFI_LOAD_ERROR;
    }

    if (!setup_framebuffer(SystemTable, gop)) {
        BL_ERR(SystemTable, "Framebuffer mapping failed!");
        return EFI_LOAD_ERROR;
    }

    if (KernelFile) {
        KernelFile->Close(KernelFile);
    }

    if (Root) {
        Root->Close(Root);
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

    fill_memory_map(memory_map, memory_map_size, descriptor_size);

    __asm__ volatile("cli\n" "mov %0, %%cr3\n" :: "r"(pml4_phys) : "memory");

    KERNEL_ENTRY entry = (KERNEL_ENTRY)(UINTN)kernel_entry;

    entry();

    for (;;) {
        __asm__ volatile("cli; hlt");
    }

    return EFI_SUCCESS;
}
