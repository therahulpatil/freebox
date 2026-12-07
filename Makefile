ASM = nasm
CC = gcc
LD = ld
QEMU = qemu-system-i386

CFLAGS = -m32 -ffreestanding -fno-pie -fno-stack-protector -nostdlib -Wall -Wextra -Os

all: nanoos.img

boot.bin: boot.asm
	$(ASM) -f bin $< -o $@

kernel_entry.o: kernel_entry.asm
	$(ASM) -f elf32 $< -o $@

kernel.o: kernel.c
	$(CC) $(CFLAGS) -c $< -o $@

kernel.bin: kernel_entry.o kernel.o linker.ld
	$(LD) -m elf_i386 -T linker.ld --oformat binary kernel_entry.o kernel.o -o $@

nanoos.img: boot.bin kernel.bin
	cat boot.bin kernel.bin > $@
	truncate -s 16384 $@

run: nanoos.img
	$(QEMU) -drive format=raw,file=$<

run-headless: nanoos.img
	$(QEMU) -drive format=raw,file=$< -nographic

clean:
	rm -f *.bin *.o *.img
