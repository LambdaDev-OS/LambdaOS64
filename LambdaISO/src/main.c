#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>

#include "iso9660.h"
#include "mbr.h"
#include "eltorito.h"
#include "stage2.h"
#include "partition.h"
#include "format.h"

static int parse_u32(const char *text, uint32_t *value) {
    char *end;
    unsigned long result = strtoul(text, &end, 0);

    if (*text == '\0' || *end != '\0' || result > UINT32_MAX) {
        return 1;
    }

    *value = (uint32_t)result;
    return 0;
}

static int get_file_size(const char *path, uint64_t *size) {
    FILE *f = fopen(path, "rb");

    if (!f) {
        perror("Opening ISO");
        return 1;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return 1;
    }

    long result = ftell(f);
    fclose(f);

    if (result < 0) {
        return 1;
    }

    *size = (uint64_t)result;
    return 0;
}

static int parse_partition_option(PartitionTable *table, char *argument) {
    if (strncmp(argument, "-p", 2) != 0) {
        return 1;
    }

    char *index_text = argument + 2;
    char *first = strchr(index_text, ':');

    if (!first) {
        return 1;
    }

    *first = '\0';

    char *end;
    long index = strtol(index_text, &end, 10);

    if (*index_text == '\0' ||
        *end != '\0' ||
        index != table->count + 1 ||
        index > MAX_PARTITIONS) {
        return 1;
    }

    char *filesystem = first + 1;
    char *second = strchr(filesystem, ':');

    if (!second) {
        return 1;
    }

    *second = '\0';

    char *size = second + 1;
    char *third = strchr(size, ':');

    if (!third) {
        return 1;
    }

    *third = '\0';

    char *label = third + 1;

    if (*filesystem == '\0' || *size == '\0' || *label == '\0') {
        return 1;
    }

    return partition_add(table, filesystem, size, label);
}

int main(int argc, char **argv) {
    const char *bootloader = NULL;
    const char *bootimage = NULL;
    const char *stage2_path = NULL;

    uint32_t catalog_lba = 24;
    uint32_t boot_lba = 25;
    uint32_t stage2_lba = 3;

    const char *source = NULL;
    const char *copies[32];
    int copy_count = 0;

    PartitionTable table;
    partition_init(&table);

    if (argc < 4) {
        fprintf(stderr, "Usage: lambdaiso <output.iso> <volume> <input-file> " "[--bootloader FILE] [--bootimage FILE] " "[--stage2 FILE] [--stage2-lba LBA] " "[--catalog-lba LBA] [--boot-lba LBA] " "[-p1:FS:SIZE:LABEL ...]\n");
        return 1;
    }

    for (int i = 4; i < argc; i++) {
        if (strcmp(argv[i], "--bootloader") == 0) {
            if (++i >= argc) {
                fprintf(stderr, "--bootloader requires a file\n");
                return 1;
            }

            bootloader = argv[i];

        } else if (strcmp(argv[i], "--bootimage") == 0) {
            if (++i >= argc) {
                fprintf(stderr, "--bootimage requires a file\n");
                return 1;
            }

            bootimage = argv[i];

        } else if (strcmp(argv[i], "--stage2") == 0) {
            if (++i >= argc) {
                fprintf(stderr, "--stage2 requires a file\n");
                return 1;
            }

            stage2_path = argv[i];

        } else if (strcmp(argv[i], "--stage2-lba") == 0) {
            if (++i >= argc ||
                parse_u32(argv[i], &stage2_lba) != 0) {
                fprintf(stderr, "Invalid Stage2 LBA\n");
                return 1;
            }

        } else if (strcmp(argv[i], "--catalog-lba") == 0) {
            if (++i >= argc ||
                parse_u32(argv[i], &catalog_lba) != 0) {
                fprintf(stderr, "Invalid catalog LBA\n");
                return 1;
            }

        } else if (strcmp(argv[i], "--boot-lba") == 0) {
            if (++i >= argc ||
                parse_u32(argv[i], &boot_lba) != 0) {
                fprintf(stderr, "Invalid boot LBA\n");
                return 1;
            }

        } else if (strcmp(argv[i], "--from") == 0) {
            if (++i >= argc) {
                fprintf(stderr, "--from requires a file\n");
                return 1;
            }

            source = argv[i];

        } else if (strcmp(argv[i], "--copy") == 0) {
            if (++i >= argc || copy_count >= 32) {
                fprintf(stderr, "--copy requires N:FILE\n");
                return 1;
            }

            copies[copy_count++] = argv[i];

        } else if (strncmp(argv[i], "-p", 2) == 0) {
            if (parse_partition_option(&table, argv[i]) != 0) {
                fprintf(stderr, "Invalid partition option\n");
                return 1;
            }

        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            return 1;
        }
    }

    if ((bootimage != NULL) != (bootloader != NULL)) {
        fprintf(stderr, "Specify both --bootloader and --bootimage, or neither.\n");
        return 1;
    }

    if (iso_create(argv[1], argv[2], argv[3]) != 0) {
        return 1;
    }

    if (stage2_path != NULL) {
        if (stage2_write(argv[1], stage2_path, stage2_lba) != 0) {
            fprintf(stderr, "Failed to write Stage2.\n");
            return 1;
        }
    }

    if (bootimage != NULL) {
        if (eltorito_create_catalog(argv[1], catalog_lba, boot_lba) != 0) {
            return 1;
        }

        if (eltorito_add_boot_image(argv[1], bootimage, boot_lba) != 0) {
            return 1;
        }
    }

    if (table.count > 0) {
        uint64_t iso_size;

        if (get_file_size(argv[1], &iso_size) != 0) {
            return 1;
        }

        if (partition_calculate(&table, iso_size) != 0) {
            return 1;
        }

        if (mbr_write_partitions(argv[1], &table) != 0) {
            return 1;
        }
    }

    if (bootloader != NULL) {
        if (mbr_write_bootcode(argv[1], bootloader) != 0) {
            return 1;
        }
    }

    if (source != NULL) {
        if (partition_import(argv[1], source, &table) != 0) {
            return 1;
        }
    } else if (partition_format(argv[1], &table) != 0) {
        return 1;
    }

    for (int i = 0; i < copy_count; i++) {
        if (partition_copy_file(argv[1], &table, copies[i]) != 0) {
            return 1;
        }
    }

    printf("LambdaISO created successfully: %s\n", argv[1]);

    return 0;
}