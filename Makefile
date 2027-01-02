NEWLIB_INC = /home/Kittyy/newlib/x86_64-elf/include
KERNEL_COMPILE = x86_64-elf-gcc -ffreestanding -m64 -mno-red-zone -fno-stack-protector -fno-pie -fno-pic -O1 -Isrc/include -fno-asynchronous-unwind-tables -mcmodel=kernel
APP_CFLAGS = -ffreestanding -m64 -mno-red-zone -fno-stack-protector -fno-pie -fno-pic -O1 -Isrc/include -fno-asynchronous-unwind-tables
NASMFLAGS = -f bin
UEFI_CFLAGS = -ffreestanding -fno-stack-protector -fno-pie -fshort-wchar -mno-red-zone -Isrc/include
UEFI_CC = x86_64-w64-mingw32-gcc
UEFI_LDFLAGS = -nostdlib -Wl,--subsystem,10 -Wl,--entry,efi_entry

OBJ_DIR = build/kernel/object

KERNEL_C_FILES = \
	src/kernel/kernel.c \
	src/kernel/header/string.c \
	src/kernel/arch/x86_64/gdt/gdt.c \
	src/kernel/arch/x86_64/handler/page_fault.c \
	src/kernel/arch/x86_64/idt/idt.c \
	src/kernel/arch/x86_64/irq/irq0.c \
	src/kernel/arch/x86_64/irq/irq1.c \
	src/kernel/arch/x86_64/irq/irq14.c \
	src/kernel/arch/x86_64/irq/irq15.c \
	src/kernel/arch/x86_64/isr/isr.c \
	src/kernel/arch/x86_64/mm/heap.c \
	src/kernel/arch/x86_64/mm/hhdm.c \
	src/kernel/arch/x86_64/mm/mem.c \
	src/kernel/arch/x86_64/mm/mmu.c \
	src/kernel/arch/x86_64/mm/pmm.c \
	src/kernel/arch/x86_64/mm/stack.c \
	src/kernel/arch/x86_64/panic/panic.c \
	src/kernel/arch/x86_64/pit/pit.c \
	src/kernel/config/autostart.c \
	src/kernel/driver/ports.c \
	src/kernel/driver/ahci/ahci.c \
	src/kernel/driver/ahci/fs.c \
	src/kernel/driver/ata/ata.c \
	src/kernel/driver/atapi/atapi.c \
	src/kernel/driver/dma/dma.c \
	src/kernel/driver/fd/fd.c \
	src/kernel/driver/filesystem/cd.c \
	src/kernel/driver/filesystem/disk.c \
	src/kernel/driver/filesystem/tools.c \
	src/kernel/driver/filesystem/vfs.c \
	src/kernel/driver/filesystem/devfs/devfs.c \
	src/kernel/driver/filesystem/fat12/fat12.c \
	src/kernel/driver/filesystem/fat32/fat32.c \
	src/kernel/driver/filesystem/fat32/find_part.c \
	src/kernel/driver/filesystem/procfs/procfs.c \
	src/kernel/driver/filesystem/ramfs/ramfs.c \
	src/kernel/driver/filesystem/storage/block.c \
	src/kernel/driver/filesystem/storage/fs_detect.c \
	src/kernel/driver/filesystem/storage/partition.c \
	src/kernel/driver/filesystem/storage/storage_init.c \
	src/kernel/driver/keyboard/keyboard.c \
	src/kernel/driver/output/bootinfo.c \
	src/kernel/driver/output/kcolors.c \
	src/kernel/driver/output/kprint.c \
	src/kernel/driver/output/fb/fb.c \
	src/kernel/driver/output/vga/vga.c \
	src/kernel/driver/pci/pci.c \
	src/kernel/driver/rom/rom.c \
	src/kernel/driver/tsc/tsc.c \
	src/kernel/driver/tty/tty.c \
	src/kernel/elf/elf.c \
	src/kernel/fadt/fadt.c \
	src/kernel/info/cpu.c \
	src/kernel/logs/log.c \
	src/kernel/scheduler/sched.c \
	src/kernel/scheduler/scheduler.c \
	src/kernel/shell/shell.c \
	src/kernel/driver/output/serial.c \
	src/kernel/driver/nvme/nvme.c \
	src/kernel/arch/x86_64/irq/irq_ahci.c \
	src/kernel/arch/x86_64/irq/irq_ehci.c \
	src/kernel/driver/ehci/ehci.c \
	src/kernel/driver/ehci/usb_storage.c \
	src/kernel/usr/entry.c

KERNEL_ASM_FILES = \
	src/kernel/start/start.asm \
	src/kernel/arch/x86_64/isr/isr.asm \
	src/kernel/arch/x86_64/gdt/gdt.asm \
	src/kernel/scheduler/context_switch.asm \
	src/kernel/scheduler/scheduler.asm \
	src/kernel/usr/entry.asm

KERNEL_ASM_OBJS = $(KERNEL_ASM_FILES:src/kernel/%.asm=$(OBJ_DIR)/%.asm.o)
KERNEL_C_OBJS = $(KERNEL_C_FILES:src/kernel/%.c=$(OBJ_DIR)/%.o)
KERNEL_LINK_FILES = $(KERNEL_ASM_OBJS) $(KERNEL_C_OBJS)

$(OBJ_DIR)/%.o: src/kernel/%.c
	@mkdir -p $(@D)
	$(KERNEL_COMPILE) -MMD -MP -c $< -o $@

$(OBJ_DIR)/%.asm.o: src/kernel/%.asm
	@mkdir -p $(@D)
	nasm -f elf64 $< -o $@
	

prepare:
	mkdir -p build/iso/boot
	mkdir -p build/iso/EFI/BOOT
	mkdir -p build/kernel/object
	mkdir -p build/bootloader/object

bootloader:
	@echo "Compiling bootloader..."
	nasm -f bin src/bootloader/stage1/stage1.asm -o build/stage1.bin
	nasm -f bin -I src/bootloader/stage2/ src/bootloader/stage2/entry.asm -o build/stage2.bin

	@echo "Compiling UEFI Bootloader"
 
	$(UEFI_CC) $(UEFI_CFLAGS) -c src/bootloader/efi/main.c -o build/bootloader/object/main.o
	$(UEFI_CC) $(UEFI_CFLAGS) -c src/bootloader/efi/elf.c -o build/bootloader/object/elf.o
	$(UEFI_CC) $(UEFI_CFLAGS) -c src/bootloader/efi/paging.c -o build/bootloader/object/paging.o
	$(UEFI_CC) $(UEFI_CFLAGS) -c src/bootloader/efi/memory.c -o build/bootloader/object/memory.o
	$(UEFI_CC) $(UEFI_CFLAGS) -c src/bootloader/efi/bootinfo.c -o build/bootloader/object/bootinfo.o
	$(UEFI_CC) $(UEFI_CFLAGS) -c src/bootloader/efi/gopefi.c -o build/bootloader/object/gopefi.o
	$(UEFI_CC) $(UEFI_CFLAGS) -c src/bootloader/efi/string.c -o build/bootloader/object/string.o
	$(UEFI_CC) $(UEFI_CFLAGS) -c src/bootloader/efi/uefi_fs.c -o build/bootloader/object/uefi_fs.o
	nasm -f win64 src/bootloader/efi/efi.asm -o build/bootloader/object/entry.o
 
	$(UEFI_CC) $(UEFI_LDFLAGS) \
	  build/bootloader/object/entry.o \
	  build/bootloader/object/main.o \
	  build/bootloader/object/elf.o \
	  build/bootloader/object/paging.o \
	  build/bootloader/object/memory.o \
	  build/bootloader/object/bootinfo.o \
	  build/bootloader/object/gopefi.o \
	  build/bootloader/object/string.o \
	  build/bootloader/object/uefi_fs.o \
	  -o build/BOOTX64.EFI
	
iso:
	dd if=build/stage1.bin of=build/boot.img bs=446 count=1 conv=notrunc
 
	lambdaiso build/lambdaos.iso LAMBDAOS64 \
		--bootloader build/stage1.bin \
		--bootimage build/boot.img \
		--stage2 build/stage2.bin \
		--stage2-lba 3 \
		--catalog-lba 24 \
		--boot-lba 25 \
		-p1:FAT32:64M:LAMBDAOS64 \
		-p2:FAT12:16M:LAMBDABOOT \
		--copy 2:build/kernel.elf \
		--efiboot build/BOOTX64.EFI --part 2

	printf '\x4c\x4f\x53\x49' | dd of=build/lambdaos.iso bs=1 seek=440 conv=notrunc


kernel: $(KERNEL_LINK_FILES)
	x86_64-elf-ld -m elf_x86_64 -T src/kernel/linker.ld $(KERNEL_LINK_FILES) -o build/kernel.elf
	@ls -l build/kernel.elf

fat:
	truncate -s 100M build/fat.img

	parted -s build/fat.img mklabel msdos
	parted -s build/fat.img mkpart primary fat32 1MiB 65MiB
	parted -s build/fat.img mkpart primary fat16 65MiB 81MiB

	sfdisk --part-type build/fat.img 1 c
	sfdisk --part-type build/fat.img 2 1

	mkfs.fat -F 32 -n LAMBDAOS64 --offset 2048 build/fat.img 65536
	mkfs.fat -F 12 -n LAMBDABOOT --offset 133120 build/fat.img 16384

	@LOOP=$$(sudo losetup -fP --show build/fat.img) && \
	{ sudo mount -t vfat $${LOOP}p2 /mnt && \
	  sudo cp build/kernel.elf /mnt/ && \
	  ls -l /mnt; \
	  sudo umount /mnt; \
	  sudo losetup -d $$LOOP; }

	dd if=build/stage1.bin of=build/fat.img bs=446 count=1 conv=notrunc
	dd if=build/stage2.bin of=build/fat.img bs=512 seek=3 conv=notrunc

	printf '\x4c\x4f\x53\x31' | dd of=build/fat.img bs=1 seek=440 conv=notrunc

config:
	bash config.sh

ahci:
	qemu-system-x86_64 -machine q35 -m 500M -drive file=build/lambdaos.iso,format=raw,if=none,id=disk0 -device ich9-ahci,id=ahci -device ide-hd,drive=disk0,bus=ahci.2 -serial stdio

hda:
	qemu-system-x86_64 -hda build/fat.img -serial stdio

uefi:
	qemu-system-x86_64 -machine q35 -m 512 -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE.fd -cdrom build/lambdaos.iso -serial stdio

rom:
	qemu-system-x86_64 -cdrom build/lambdaos.iso -serial stdio

nvme:
	qemu-system-x86_64 -machine q35 -m 500M -serial stdio -drive file=build/fat.img,format=raw,if=none,id=nvm0 -device nvme,drive=nvm0,serial=lambda0,bootindex=0

ehci:
	qemu-system-x86_64 -machine q35 -m 500M -serial stdio -device ich9-usb-ehci1,id=ehci -drive if=none,id=usbdisk,format=raw,readonly=on,file=build/lambdaos.iso -device usb-storage,bus=ehci.0,drive=usbdisk,bootindex=1 

update:
	git add .
	git commit -m "Update"
	git push

clean:
	rm -rf build