#include "stage2.h"

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

#define CD_SECTOR_SIZE 2048
#define SYSTEM_AREA_END 32768

int stage2_write(const char *iso_path, const char *stage2_path, uint32_t start_lba) {
    FILE *iso = fopen(iso_path, "r+b");
    if (!iso) {
        perror("Opening ISO");
        return 1;
    }

    FILE *stage2 = fopen(stage2_path, "rb");
    if (!stage2) {
        perror("Opening Stage2");
        fclose(iso);
        return 1;
    }

    if (fseek(stage2, 0, SEEK_END) != 0) {
        fclose(stage2);
        fclose(iso);
        return 1;
    }

    long size = ftell(stage2);

    uint64_t offset = (uint64_t)start_lba * CD_SECTOR_SIZE;

    if (size <= 0 || offset < 512 || offset + (uint64_t)size > SYSTEM_AREA_END || fseek(stage2, 0, SEEK_SET) != 0) {
        fprintf(stderr, "Invalid Stage2 size or position.\n");
        fclose(stage2);
        fclose(iso);
        return 1;
    }

    if (fseek(iso, (long)offset, SEEK_SET) != 0) {
        perror("Seeking ISO");
        fclose(stage2);
        fclose(iso);
        return 1;
    }

    uint8_t buffer[4096];
    size_t read_size;

    while ((read_size = fread(buffer, 1, sizeof(buffer), stage2)) > 0) {
        if (fwrite(buffer, 1, read_size, iso) != read_size) {
            perror("Writing Stage2");
            fclose(stage2);
            fclose(iso);
            return 1;
        }
    }

    if (ferror(stage2)) {
        fprintf(stderr, "Reading Stage2 failed.\n");
        fclose(stage2);
        fclose(iso);
        return 1;
    }

    fclose(stage2);

    if (fclose(iso) != 0) {
        perror("Closing ISO");
        return 1;
    }

    printf("LambdaISO: Stage2 written.\n");
    printf("Stage2 CD LBA: %u\n", start_lba);
    printf("Stage2 byte offset: %llu\n", (unsigned long long)offset);
    printf("Stage2 size: %ld bytes\n", size);
    printf("Stage2 CD blocks: %ld\n", (size + CD_SECTOR_SIZE - 1) / CD_SECTOR_SIZE);

    return 0;
}