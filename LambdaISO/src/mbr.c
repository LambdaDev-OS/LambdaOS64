#include "mbr.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define BOOTCODE_SIZE 446
#define MBR_SIZE 512
#define SECTOR_SIZE 512

static void put32le(uint8_t *p, uint32_t v) {
    p[0] = v & 0xff;
    p[1] = (v >> 8) & 0xff;
    p[2] = (v >> 16) & 0xff;
    p[3] = (v >> 24) & 0xff;
}

int mbr_write_partitions(const char *iso_path, const PartitionTable *table) {
    FILE *iso = fopen(iso_path, "r+b");

    if (!iso) {
        perror("Opening ISO");
        return 1;
    }

    uint8_t mbr[MBR_SIZE] = {0};

    if (fread(mbr, 1, BOOTCODE_SIZE, iso) != BOOTCODE_SIZE) {
        fprintf(stderr, "Cannot read MBR bootcode area.\n");
        fclose(iso);
        return 1;
    }

    for (int i = 0; i < table->count; i++) {
        const IsoPartition *p = &table->partitions[i];

        uint8_t *entry = mbr + 446 + (i * 16);

        memset(entry, 0, 16);

        entry[0] = 0x00;
        entry[1] = 0xFE;
        entry[2] = 0xFF;
        entry[3] = 0xFF;

        entry[4] = p->partition_type;

        entry[5] = 0xFE;
        entry[6] = 0xFF;
        entry[7] = 0xFF;

        put32le(entry + 8, p->start_lba);
        put32le(entry + 12, p->sector_count);
    }

    mbr[510] = 0x55;
    mbr[511] = 0xAA;

    if (fseek(iso, 0, SEEK_SET) != 0 ||
        fwrite(mbr, 1, MBR_SIZE, iso) != MBR_SIZE) {
        perror("Writing partition table");
        fclose(iso);
        return 1;
    }

    const IsoPartition *last = &table->partitions[table->count - 1];

    uint64_t end_lba = (uint64_t)last->start_lba + last->sector_count;
    uint64_t end_byte = end_lba * SECTOR_SIZE;

    if (end_byte == 0 || end_byte - 1 > 0x7FFFFFFF) {
        fprintf(stderr, "Image size exceeds implementation limit.\n");
        fclose(iso);
        return 1;
    }

    if (fseek(iso, (long)(end_byte - 1), SEEK_SET) != 0 ||
        fputc(0, iso) == EOF) {
        perror("Extending ISO");
        fclose(iso);
        return 1;
    }

    if (fclose(iso) != 0) {
        perror("Closing ISO");
        return 1;
    }

    printf("LambdaISO: MBR partition table written.\n");

    for (int i = 0; i < table->count; i++) {
        const IsoPartition *p = &table->partitions[i];

        printf("Partition %d: %s, label '%s', type 0x%02X, " "start %u, sectors %u\n", i + 1, p->filesystem, p->label, p->partition_type, p->start_lba, p->sector_count);
    }

    return 0;
}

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