NEWLIB_INC = /home/Kittyy/newlib/x86_64-elf/include
CFLAGS = -ffreestanding -m64 -mno-red-zone -fno-stack-protector -fno-pie -fno-pic -O1 -Isrc/include -fno-asynchronous-unwind-tables -mcmodel=kernel
APP_CFLAGS = -ffreestanding -m64 -mno-red-zone -fno-stack-protector -fno-pie -fno-pic -O1 -Isrc/include -fno-asynchronous-unwind-tables
NASMFLAGS = -f bin
UEFI_CFLAGS = -ffreestanding -fno-stack-protector -fno-pie -fshort-wchar -mno-red-zone -Isrc/include
UEFI_CC = x86_64-w64-mingw32-gcc
UEFI_LDFLAGS = -nostdlib -Wl,--subsystem,10 -Wl,--entry,efi_entry

KERNEL_LINK_FILES = build/kernel/object/start.o build/kernel/object/kernel.o build/kernel/object/isr_stub.o build/kernel/object/idt.o build/kernel/object/vga.o \
	build/kernel/object/mmu.o build/kernel/object/disk.o build/kernel/object/storage_init.o build/kernel/object/cd.o build/kernel/object/autostart.o \
	build/kernel/object/ata_dma.o build/kernel/object/fadt.o build/kernel/object/gdt.o build/kernel/object/gdt_load.o build/kernel/object/ports.o \
	build/kernel/object/isr.o build/kernel/object/string.o build/kernel/object/heap.o build/kernel/object/fat32.o build/kernel/object/panic.o build/kernel/object/pmm.o \
	build/kernel/object/dma.o build/kernel/object/mem.o build/kernel/object/tsc.o build/kernel/object/cpu.o build/kernel/object/vfs.o build/kernel/object/fat12.o \
	build/kernel/object/ramfs.o build/kernel/object/fb.o build/kernel/object/tools.o build/kernel/object/pit.o build/kernel/object/stack.o \
	build/kernel/object/irq0.o build/kernel/object/kprint.o build/kernel/object/kcolors.o  build/kernel/object/ahci.o build/kernel/object/bootinfo.o \
	build/kernel/object/pci.o build/kernel/object/fs.o build/kernel/object/devfs.o build/kernel/object/tty.o build/kernel/object/scheduler_asm.o \
	build/kernel/object/scheduler_bin.o build/kernel/object/procfs.o build/kernel/object/elf.o build/kernel/object/context_switch.o build/kernel/object/keyboard.o \
	build/kernel/object/sched.o build/kernel/object/find_part.o build/kernel/object/shell.o build/kernel/object/partition.o build/kernel/object/irq15.o \
	build/kernel/object/fs_detect.o build/kernel/object/logs.o build/kernel/object/block.o build/kernel/object/irq14.o build/kernel/object/irq1.o \
	build/kernel/object/usr.o build/kernel/object/page_fault.o build/kernel/object/hhdm.o build/kernel/object/entry_asm.o build/kernel/object/fd.o \
	build/kernel/object/atapi.o build/kernel/object/rom.o
	

prepare:
	mkdir -p build/iso/boot
	mkdir -p build/iso/EFI/BOOT
	mkdir -p build/kernel/object
	mkdir -p build/bootloader/object

bootloader:
	@echo "Compiling bootloader..."
	@nasm -f bin src/bootloader/stage1.asm -o build/stage1.bin
	@nasm -f bin src/bootloader/stage2.asm -o build/stage2.bin

	@echo "Writing Bootloader into Image..."

	@sudo dd if=build/stage1.bin of=build/fat.img bs=446 count=1 conv=notrunc
	@sudo dd if=build/stage2.bin of=build/fat.img bs=512 seek=3 conv=notrunc
	
iso:
	dd if=build/stage1.bin of=build/boot.img bs=446 count=1 conv=notrunc

	build/lambdaiso build/lambdaos.iso LAMBDAOS64 README.TXT \
		--bootloader build/stage1.bin \
		--bootimage build/boot.img \
		--stage2 build/stage2.bin \
		--stage2-lba 3 \
		--catalog-lba 24 \
		--boot-lba 25 \
		-p1:FAT32:64M:LAMBDAOS64 \
		-p2:FAT12:16M:LAMBDABOOT \
		--copy 2:build/kernel.elf

iso_tool:	
	gcc -std=c11 -Wall -Wextra -O2 \
		LambdaISO/src/main.c \
		LambdaISO/src/iso9660.c \
		LambdaISO/src/mbr.c \
		LambdaISO/src/eltorito.c \
		LambdaISO/src/partition.c \
		LambdaISO/src/stage2.c \
		LambdaISO/src/format.c \
		-o build/lambdaiso

uefi_boot:
	@echo "Compiling UEFI Bootloader"

	@$(UEFI_CC) $(UEFI_CFLAGS) -c src/efi/efi.c -o build/bootloader/object/efi.o
	@$(UEFI_CC) $(UEFI_CFLAGS) -c src/efi/gopefi.c -o build/bootloader/object/gopefi.o
	@$(UEFI_CC) $(UEFI_CFLAGS) -c src/efi/string.c -o build/bootloader/object/string.o
	@$(UEFI_CC) $(UEFI_CFLAGS) -c src/efi/uefi_fs.c -o build/bootloader/object/uefi_fs.o
	@nasm -f win64 src/efi/efi.asm -o build/bootloader/object/entry.o

	@$(UEFI_CC) $(UEFI_LDFLAGS) \
	  build/bootloader/object/entry.o \
	  build/bootloader/object/efi.o \
	  build/bootloader/object/gopefi.o \
	  build/bootloader/object/string.o \
	  build/bootloader/object/uefi_fs.o
	  -o build/BOOTX64.EFI


kernel:
	@echo "Compiling header files..."

	x86_64-elf-gcc $(CFLAGS) -c src/kernel/header/string.c -o build/kernel/object/string.o # New

	echo "Compiling assembly files..."

	nasm -f elf64 src/kernel/start/start.asm -o build/kernel/object/start.o
	nasm -f elf64 src/kernel/arch/x86_64/isr/isr.asm -o build/kernel/object/isr_stub.o
	nasm -f elf64 src/kernel/arch/x86_64/gdt/gdt.asm -o build/kernel/object/gdt_load.o
	nasm -f elf64 src/kernel/scheduler/context_switch.asm -o build/kernel/object/context_switch.o
	nasm -f elf64 src/kernel/scheduler/scheduler.asm -o build/kernel/object/scheduler_asm.o
	nasm -f elf64 src/kernel/usr/entry.asm -o build/kernel/object/entry_asm.o

	@echo "Compiling C files..."

	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/filesystem/fat32/fat32.c -o build/kernel/object/fat32.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/filesystem/fat12/fat12.c -o build/kernel/object/fat12.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/arch/x86_64/mm/heap.c -o build/kernel/object/heap.o                                                                                                                                                                                                                                                                   
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/output/vga/vga.c -o build/kernel/object/vga.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/keyboard/keyboard.c -o build/kernel/object/keyboard.o 
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/ports.c -o build/kernel/object/ports.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/arch/x86_64/isr/isr.c -o build/kernel/object/isr.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/arch/x86_64/idt/idt.c -o build/kernel/object/idt.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/kernel.c -o build/kernel/object/kernel.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/arch/x86_64/panic/panic.c -o build/kernel/object/panic.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/arch/x86_64/gdt/gdt.c -o build/kernel/object/gdt.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/arch/x86_64/mm/mmu.c -o build/kernel/object/mmu.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/fadt/fadt.c -o build/kernel/object/fadt.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/ata/ata.c -o build/kernel/object/ata_dma.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/filesystem/cd.c -o build/kernel/object/cd.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/filesystem/disk.c -o build/kernel/object/disk.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/filesystem/storage/storage_init.c -o build/kernel/object/storage_init.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/pci/pci.c -o build/kernel/object/pci.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/arch/x86_64/mm/pmm.c -o build/kernel/object/pmm.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/dma/dma.c -o build/kernel/object/dma.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/arch/x86_64/mm/mem.c -o build/kernel/object/mem.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/tsc/tsc.c -o build/kernel/object/tsc.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/info/cpu.c -o build/kernel/object/cpu.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/filesystem/vfs.c -o build/kernel/object/vfs.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/filesystem/ramfs/ramfs.c -o build/kernel/object/ramfs.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/output/fb/fb.c -o build/kernel/object/fb.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/filesystem/tools.c -o build/kernel/object/tools.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/arch/x86_64/pit/pit.c -o build/kernel/object/pit.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/arch/x86_64/irq/irq0.c -o build/kernel/object/irq0.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/output/kprint.c -o build/kernel/object/kprint.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/output/kcolors.c -o build/kernel/object/kcolors.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/elf/elf.c -o build/kernel/object/elf.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/ahci/ahci.c -o build/kernel/object/ahci.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/ahci/fs.c -o build/kernel/object/fs.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/filesystem/devfs/devfs.c -o build/kernel/object/devfs.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/tty/tty.c -o build/kernel/object/tty.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/output/bootinfo.c -o build/kernel/object/bootinfo.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/scheduler/scheduler.c -o build/kernel/object/scheduler_bin.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/filesystem/procfs/procfs.c -o build/kernel/object/procfs.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/scheduler/sched.c -o build/kernel/object/sched.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/filesystem/fat32/find_part.c -o build/kernel/object/find_part.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/shell/shell.c -o build/kernel/object/shell.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/filesystem/storage/partition.c -o build/kernel/object/partition.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/filesystem/storage/fs_detect.c -o build/kernel/object/fs_detect.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/logs/log.c -o build/kernel/object/logs.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/filesystem/storage/block.c -o build/kernel/object/block.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/arch/x86_64/irq/irq14.c -o build/kernel/object/irq14.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/arch/x86_64/irq/irq1.c -o build/kernel/object/irq1.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/usr/entry.c -o build/kernel/object/usr.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/arch/x86_64/handler/page_fault.c -o build/kernel/object/page_fault.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/arch/x86_64/mm/stack.c -o build/kernel/object/stack.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/arch/x86_64/mm/hhdm.c -o build/kernel/object/hhdm.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/config/autostart.c -o build/kernel/object/autostart.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/fd/fd.c -o build/kernel/object/fd.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/arch/x86_64/irq/irq15.c -o build/kernel/object/irq15.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/atapi/atapi.c -o build/kernel/object/atapi.o
	x86_64-elf-gcc $(CFLAGS) -c src/kernel/driver/rom/rom.c -o build/kernel/object/rom.o

	@echo "Compiling Kernel..."

	x86_64-elf-ld -m elf_x86_64 \
	  -T src/kernel/linker.ld \
	  $(KERNEL_LINK_FILES) \
      -o build/kernel.elf

	@ls -l build/kernel.elf

	sudo losetup -fP build/fat.img 

	sudo mount /dev/loop0p2 /mnt
	sudo cp build/kernel.elf /mnt/
	sudo umount /mnt

	sudo mount /dev/loop0p1 /mnt
	# bash config.sh
	sudo umount /mnt

	sudo losetup -d /dev/loop0

fat:
	truncate -s 100M build/fat.img

	parted -s build/fat.img mklabel msdos
	parted -s build/fat.img mkpart primary fat32 1MiB 65MiB
	parted -s build/fat.img mkpart primary fat16 65MiB 81MiB

	sfdisk --part-type build/fat.img 1 c
	sfdisk --part-type build/fat.img 2 1

	mkfs.fat -F 32 -n LAMBDAOS64 --offset 2048 build/fat.img 65536
	mkfs.fat -F 12 -n LAMBDABOOT --offset 133120 build/fat.img 16384

ahci:
	qemu-system-x86_64 -machine q35 -m 500M -drive file=build/fat.img,format=raw,if=none,id=disk0 -device ich9-ahci,id=ahci -device ide-hd,drive=disk0,bus=ahci.2 -device e1000,netdev=net0 -netdev user,id=net0

hda:
	qemu-system-x86_64 -hda build/fat.img

rom:
	qemu-system-x86_64 -cdrom build/lambdaos.iso

update:
	git add .
	git commit -m "Update"
	git push