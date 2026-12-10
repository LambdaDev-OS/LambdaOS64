#include "eltorito.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define ISO_SECTOR_SIZE 2048
#define PVD_OFFSET (16L * ISO_SECTOR_SIZE)

static void write16le(uint8_t *p, uint16_t value) {
    p[0] = value & 0xFF;
    p[1] = (value >> 8) & 0xFF;
}

static void write32le(uint8_t *p, uint32_t value) {
    p[0] = value & 0xFF;
    p[1] = (value >> 8) & 0xFF;
    p[2] = (value >> 16) & 0xFF;
    p[3] = (value >> 24) & 0xFF;
}

static void write32be(uint8_t *p, uint32_t value) {
    p[0] = (value >> 24) & 0xFF;
    p[1] = (value >> 16) & 0xFF;
    p[2] = (value >> 8) & 0xFF;
    p[3] = value & 0xFF;
}

int eltorito_create_catalog(const char *iso_path, uint32_t catalog_lba, uint32_t boot_image_lba) {
    FILE *iso = fopen(iso_path, "r+b");
    if (!iso) {
        perror("Opening ISO");
        return 1;
    }

    uint8_t catalog[ISO_SECTOR_SIZE] = {0};

    catalog[0] = 0x01;
    catalog[1] = 0x00;
    memcpy(catalog + 4, "LAMBDAISO", 9);
    catalog[30] = 0x55;
    catalog[31] = 0xAA;

    uint16_t sum = 0;

    for (int i = 0; i < 32; i += 2) {
        sum += catalog[i] | ((uint16_t)catalog[i + 1] << 8);
    }

    write16le(catalog + 28, (uint16_t)(0 - sum));

    uint8_t *entry = catalog + 32;

    entry[0] = 0x88;
    entry[1] = 0x00;
    write16le(entry + 2, 0);
    entry[4] = 0x00;
    write16le(entry + 6, 1);
    write32le(entry + 8, boot_image_lba);

    if (fseek(iso, (long)catalog_lba * ISO_SECTOR_SIZE, SEEK_SET) != 0) {
        perror("Seeking ISO");
        fclose(iso);
        return 1;
    }

    if (fwrite(catalog, 1, sizeof(catalog), iso) != sizeof(catalog)) {
        perror("Writing catalog");
        fclose(iso);
        return 1;
    }

    fclose(iso);

    printf("LambdaISO: Boot catalog written.\n");
    printf("Catalog LBA: %u\n", catalog_lba);
    printf("Boot image LBA: %u\n", boot_image_lba);

    return 0;
}

int eltorito_add_boot_image(const char *iso_path, const char *boot_image_path, uint32_t boot_image_lba) {
    FILE *iso = fopen(iso_path, "r+b");
    if (!iso) {
        perror("Opening ISO");
        return 1;
    }

    FILE *boot = fopen(boot_image_path, "rb");
    if (!boot) {
        perror("Opening boot image");
        fclose(iso);
        return 1;
    }

    if (fseek(iso, (long)boot_image_lba * ISO_SECTOR_SIZE, SEEK_SET) != 0) {
        perror("Seeking ISO");
        fclose(boot);
        fclose(iso);
        return 1;
    }

    uint8_t buffer[4096];
    size_t n;

    while ((n = fread(buffer, 1, sizeof(buffer), boot)) > 0) {
        if (fwrite(buffer, 1, n, iso) != n) {
            perror("Writing boot image");
            fclose(boot);
            fclose(iso);
            return 1;
        }
    }

    if (ferror(boot)) {
        perror("Reading boot image");
        fclose(boot);
        fclose(iso);
        return 1;
    }

    fclose(boot);

    if (fseek(iso, 0, SEEK_END) != 0) {
        perror("Seeking end of ISO");
        fclose(iso);
        return 1;
    }

    long file_size = ftell(iso);
    if (file_size < 0) {
        perror("Getting ISO size");
        fclose(iso);
        return 1;
    }

    uint32_t sectors = (uint32_t)((file_size + ISO_SECTOR_SIZE - 1) / ISO_SECTOR_SIZE);

    long padded_size = (long)sectors * ISO_SECTOR_SIZE;

    if (padded_size > file_size) {
        if (fseek(iso, 0, SEEK_END) != 0) {
            fclose(iso);
            return 1;
        }

        uint8_t zero = 0;
        for (long i = file_size; i < padded_size; i++) {
            if (fwrite(&zero, 1, 1, iso) != 1) {
                perror("Padding ISO");
                fclose(iso);
                return 1;
            }
        }
    }

    uint8_t volume_size[8];

    write32le(volume_size, sectors);
    write32be(volume_size + 4, sectors);

    if (fseek(iso, PVD_OFFSET + 80, SEEK_SET) != 0 ||
        fwrite(volume_size, 1, 8, iso) != 8) {
        perror("Updating ISO volume size");
        fclose(iso);
        return 1;
    }

    fclose(iso);

    printf("LambdaISO: Boot image written at LBA %u\n", boot_image_lba);
    printf("ISO sectors: %u\n", sectors);

    return 0;
}
