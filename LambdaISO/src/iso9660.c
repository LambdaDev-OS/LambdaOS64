#include "iso9660.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define PVD_SECTOR       16
#define BOOT_RECORD      17
#define TERM_SECTOR      18
#define PATH_L_SECTOR    20
#define PATH_M_SECTOR    21
#define ROOT_SECTOR      22
#define FILE_SECTOR      23

#define CATALOG_SECTOR   24

static void put32be(unsigned char *p, uint32_t v) {
    p[0] = (v >> 24) & 0xff;
    p[1] = (v >> 16) & 0xff;
    p[2] = (v >> 8) & 0xff;
    p[3] = v & 0xff;
}

static void put16(unsigned char *p, uint16_t v) {
    p[0] = v & 0xff;
    p[1] = (v >> 8) & 0xff;
}

static void put32(unsigned char *p, uint32_t v) {
    p[0] = v & 0xff;
    p[1] = (v >> 8) & 0xff;
    p[2] = (v >> 16) & 0xff;
    p[3] = (v >> 24) & 0xff;
}

static void both16(unsigned char *p, uint16_t v) {
    p[0] = v & 0xff;
    p[1] = v >> 8;
    p[2] = v >> 8;
    p[3] = v & 0xff;
}

static void both32(unsigned char *p, uint32_t v) {
    put32(p, v);

    p[4] = (v >> 24) & 0xff;
    p[5] = (v >> 16) & 0xff;
    p[6] = (v >> 8) & 0xff;
    p[7] = v & 0xff;
}

static void directory_record(unsigned char *p, uint32_t extent, uint32_t size, unsigned char flags, const unsigned char *name, unsigned char name_len) {
    unsigned char len = 33 + name_len;

    if ((name_len % 2) == 0) {
        len++;
    }

    memset(p, 0, len);

    p[0] = len;

    both32(p + 2, extent);
    both32(p + 10, size);

    p[18] = 126;
    p[19] = 12;
    p[20] = 10;

    p[25] = flags;

    both16(p + 28, 1);

    p[32] = name_len;
    memcpy(p + 33, name, name_len);
}

static void create_boot_record(unsigned char *sector) {
    memset(sector, 0, ISO_SECTOR_SIZE);

    sector[0] = 0;
    memcpy(sector + 1, "CD001", 5);
    sector[6] = 1;

    memcpy(sector + 7, "EL TORITO SPECIFICATION", 23);

    put32(sector + 71, CATALOG_SECTOR);
}

static void create_path_table(unsigned char *sector, uint32_t root_lba, int big_endian) {
    memset(sector, 0, ISO_SECTOR_SIZE);

    sector[0] = 1;
    sector[1] = 0;

    if (big_endian) {
        sector[2] = (root_lba >> 24) & 0xff;
        sector[3] = (root_lba >> 16) & 0xff;
        sector[4] = (root_lba >> 8) & 0xff;
        sector[5] = root_lba & 0xff;

        sector[6] = 0;
        sector[7] = 1;
    } else {
        put32(sector + 2, root_lba);
        put16(sector + 6, 1);
    }

    sector[8] = 0;
    sector[9] = 0;
}

int iso_create(const char *output_path, const char *volume_name, const char *input_file) {
    FILE *input = fopen(input_file, "rb");

    if (!input) {
        perror("Input file");
        return 1;
    }

    if (fseek(input, 0, SEEK_END) != 0) {
        fclose(input);
        return 1;
    }

    long input_size = ftell(input);

    if (input_size < 0 ||
        fseek(input, 0, SEEK_SET) != 0) {
        fclose(input);
        return 1;
    }

    unsigned char *data = malloc(input_size ? (size_t)input_size : 1);

    if (!data) {
        fclose(input);
        return 1;
    }

    if (fread(data, 1, (size_t)input_size, input) != (size_t)input_size) {
        fprintf(stderr, "Cannot read input file\n");
        free(data);
        fclose(input);
        return 1;
    }

    fclose(input);

    uint32_t file_sectors = ((uint32_t)input_size + 2047) / 2048;

    if (file_sectors == 0) {
        file_sectors = 1;
    }

    uint32_t total_sectors = FILE_SECTOR + file_sectors;

    FILE *output = fopen(output_path, "wb");

    if (!output) {
        perror("Output ISO");
        free(data);
        return 1;
    }

    unsigned char sector[ISO_SECTOR_SIZE] = {0};

    for (int i = 0; i < PVD_SECTOR; i++) {
        fwrite(sector, 1, sizeof(sector), output);
    }

    memset(sector, 0, sizeof(sector));

    sector[0] = 1;
    memcpy(sector + 1, "CD001", 5);
    sector[6] = 1;

    memset(sector + 8, ' ', 32);
    memset(sector + 40, ' ', 32);

    memcpy(sector + 8, "LAMBDAISO", 9);

    size_t volume_len = strlen(volume_name);
    if (volume_len > 32) {
        volume_len = 32;
    }

    memcpy(sector + 40, volume_name, volume_len);

    both32(sector + 80, total_sectors);

    both16(sector + 120, 1);
    both16(sector + 124, 1);
    both16(sector + 128, ISO_SECTOR_SIZE);

    both32(sector + 132, 10);

    put32(sector + 140, PATH_L_SECTOR);
    put32(sector + 144, 0);

    put32be(sector + 148, PATH_M_SECTOR);
    put32be(sector + 152, 0);

    unsigned char root_name = 0;

    directory_record(sector + 156, ROOT_SECTOR, ISO_SECTOR_SIZE, 2, &root_name, 1);

    sector[881] = 1;

    fwrite(sector, 1, sizeof(sector), output);

    create_boot_record(sector);
    fwrite(sector, 1, sizeof(sector), output);

    memset(sector, 0, sizeof(sector));

    sector[0] = 255;
    memcpy(sector + 1, "CD001", 5);
    sector[6] = 1;

    fwrite(sector, 1, sizeof(sector), output);

    memset(sector, 0, sizeof(sector));
    fwrite(sector, 1, sizeof(sector), output);

    create_path_table(sector, ROOT_SECTOR, 0);
    fwrite(sector, 1, sizeof(sector), output);

    create_path_table(sector, ROOT_SECTOR, 1);
    fwrite(sector, 1, sizeof(sector), output);

    memset(sector, 0, sizeof(sector));

    unsigned char dot = 0;
    unsigned char dotdot = 1;

    directory_record(sector, ROOT_SECTOR, ISO_SECTOR_SIZE, 2, &dot, 1);
    directory_record(sector + 34, ROOT_SECTOR, ISO_SECTOR_SIZE, 2, &dotdot, 1);

    const unsigned char filename[] = "README.TXT;1";

    directory_record(sector + 68, FILE_SECTOR, (uint32_t)input_size, 0, filename, sizeof(filename) - 1);

    fwrite(sector, 1, sizeof(sector), output);

    memset(sector, 0, sizeof(sector));

    for (long offset = 0; offset < input_size; offset += ISO_SECTOR_SIZE) {

        size_t chunk = (input_size - offset) > ISO_SECTOR_SIZE ? ISO_SECTOR_SIZE : (size_t)(input_size - offset);

        memset(sector, 0, sizeof(sector));
        memcpy(sector, data + offset, chunk);

        fwrite(sector, 1, sizeof(sector), output);
    }

    if (input_size == 0) {
        fwrite(sector, 1, sizeof(sector), output);
    }

    free(data);

    if (fclose(output) != 0) {
        perror("Writing ISO");
        return 1;
    }

    printf("LambdaISO created: %s\n", output_path);
    printf("Sectors: %u\n", total_sectors);

    return 0;
}
