#include "mbr.h"

#include <stdio.h>
#include <stdint.h>

#define BOOTCODE_SIZE 446

int mbr_write_bootcode(const char *iso_path, const char *bootcode_path) {
    FILE *iso = fopen(iso_path, "r+b");

    if (!iso) {
        perror("Opening ISO");
        return 1;
    }

    FILE *boot = fopen(bootcode_path, "rb");

    if (!boot) {
        perror("Opening bootcode");
        fclose(iso);
        return 1;
    }

    uint8_t code[BOOTCODE_SIZE];

    size_t size = fread(code, 1, sizeof(code), boot);

    if (size != BOOTCODE_SIZE || ferror(boot)) {
        fprintf(stderr, "Bootcode must be exactly %d bytes!\n", BOOTCODE_SIZE);

        fclose(boot);
        fclose(iso);
        return 1;
    }

    fclose(boot);

    if (fseek(iso, 0, SEEK_END) != 0 || ftell(iso) < 2048) {
        fprintf(stderr, "Invalid ISO image\n");
        fclose(iso);
        return 1;
    }

    if (fseek(iso, 0, SEEK_SET) != 0 || fwrite(code, 1, BOOTCODE_SIZE, iso) != BOOTCODE_SIZE) {

        fprintf(stderr, "Failed to write bootcode\n");
        fclose(iso);
        return 1;
    }

    if (fclose(iso) != 0) {
        perror("Closing ISO");
        return 1;
    }

    printf("LambdaISO: MBR bootcode written.\n");
    printf("Written: %d bytes\n", BOOTCODE_SIZE);

    return 0;
}