#include <efiboot.h>
#include <elfefi.h>

EFI_STATUS load_kernel(EFI_SYSTEM_TABLE *SystemTable, EFI_FILE_PROTOCOL *KernelFile, kernel_image_t *kernel) {
    EFI_STATUS status;

    kernel->phys_start = UINT64_MAX;
    kernel->phys_end = KERNEL_LMA;
    kernel->entry = 0;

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

        if (ph.p_paddr < kernel->phys_start) {
            kernel->phys_start = ph.p_paddr;
        }

        if (ph.p_paddr + ph.p_memsz > kernel->phys_end) {
            kernel->phys_end = ph.p_paddr + ph.p_memsz;
        }

        if (elf.e_entry >= ph.p_vaddr &&
            elf.e_entry < ph.p_vaddr + ph.p_memsz) {
            kernel->entry = elf.e_entry;
            entry_found = 1;
        }

        loaded_segments++;
    }

    if (!loaded_segments || !entry_found) {
        BL_ERR(SystemTable, "Kernel entry or segments missing!");
        return EFI_LOAD_ERROR;
    }

    BL_INFO(SystemTable, "Kernel segments loaded!");

    return EFI_SUCCESS;
}