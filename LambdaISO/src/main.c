#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "iso9660.h"
#include "mbr.h"
#include "eltorito.h"

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "mbr") == 0) {
        if (argc != 4) {
            printf("Usage: lambdaiso mbr <iso> <stage1.bin>\n");
            return 1;
        }

        return mbr_write_bootcode(argv[2], argv[3]);
    }

    if (argc >= 2 && strcmp(argv[1], "bootimage") == 0) {
        if (argc != 5) {
            printf("Usage: lambdaiso bootimage <iso> <boot.img> <lba>\n");
            return 1;
        }

        uint32_t lba = (uint32_t)strtoul(argv[4], NULL, 0);

        return eltorito_add_boot_image(argv[2], argv[3], lba);
    }

    if (argc >= 2 && strcmp(argv[1], "catalog") == 0) {
        if (argc != 5) {
            printf("Usage: lambdaiso catalog <iso> <catalog-lba> <boot-image-lba>\n");
            return 1;
        }

        uint32_t catalog_lba = (uint32_t)strtoul(argv[3], NULL, 0);
        uint32_t boot_image_lba = (uint32_t)strtoul(argv[4], NULL, 0);

        return eltorito_create_catalog(argv[2], catalog_lba, boot_image_lba);
    }

    if (argc != 4) {
        printf("Usage: lambdaiso <output.iso> <volume> <input-file>\n");
        return 1;
    }

    return iso_create(argv[1], argv[2], argv[3]);
}