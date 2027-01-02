#include <efiboot.h>
#include <uefi_fs.h>

typedef void (*KERNEL_ENTRY)(void);

static EFI_GUID gop_guid = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;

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

    kernel_image_t kernel;

    status = load_kernel(SystemTable, KernelFile, &kernel);

    if (status != EFI_SUCCESS) {
        return status;
    }

    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = 0;

    status = SystemTable->BootServices->LocateProtocol(&gop_guid, 0, (void **)&gop);

    if (status != EFI_SUCCESS || !gop || !gop->Mode || !gop->Mode->Info) {
        BL_ERR(SystemTable, "GOP unavailable!");
        return EFI_UNSUPPORTED;
    }

    status = bootinfo_init(SystemTable, gop);

    if (status != EFI_SUCCESS) {
        return status;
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

    UINT64 max_phys_addr = find_max_phys(memory_map, memory_map_size, descriptor_size);

    if (max_phys_addr < ONE_GB) {
        max_phys_addr = ONE_GB;
    }

    BL_INFO(SystemTable, "Building page tables...");

    UINT64 pml4_phys = setup_paging(SystemTable, max_phys_addr, &kernel);

    if (!pml4_phys) {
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

    KERNEL_ENTRY entry = (KERNEL_ENTRY)(UINTN)kernel.entry;

    entry();

    for (;;) {
        __asm__ volatile("cli; hlt");
    }

    return EFI_SUCCESS;
}