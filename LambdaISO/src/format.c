#define _POSIX_C_SOURCE 200809L

#include "format.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/wait.h>
#include <unistd.h>

static int run(char *const argv[]) {
    fflush(stdout);
    pid_t pid = fork();

    if (pid == 0) {
        execvp(argv[0], argv);
        perror(argv[0]);
        _exit(127);
    }

    int status;
    if (pid < 0 || waitpid(pid, &status, 0) < 0) {
        perror("fork/waitpid");
        return 1;
    }

    return !(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

int partition_format(const char *iso_path, const PartitionTable *table) {
    for (int i = 0; i < table->count; i++) {
        const IsoPartition *p = &table->partitions[i];
        char *bits;

        if (strcasecmp(p->filesystem, "FAT12") == 0) bits = "12";
        else if (strcasecmp(p->filesystem, "FAT16") == 0) bits = "16";
        else if (strcasecmp(p->filesystem, "FAT32") == 0) bits = "32";
        else {
            fprintf(stderr, "Cannot format %s\n", p->filesystem);
            return 1;
        }

        char offset[16], blocks[16];
        snprintf(offset, sizeof(offset), "%u", (unsigned)p->start_lba);
        snprintf(blocks, sizeof(blocks), "%u", (unsigned)(p->sector_count / 2));

        char *argv[] = {"mkfs.fat", "-F", bits, "-n", (char *)p->label, "--offset", offset, (char *)iso_path, blocks, NULL};

        if (run(argv) != 0) {
            return 1;
        }
    }

    return 0;
}

int partition_import(const char *iso_path, const char *source, const PartitionTable *table) {
    FILE *in = fopen(source, "rb");
    FILE *out = fopen(iso_path, "r+b");
    int result = 1;
    static unsigned char buffer[65536];

    if (!in || !out) {
        perror("Importing partitions");
        goto done;
    }

    for (int i = 0; i < table->count; i++) {
        const IsoPartition *p = &table->partitions[i];
        long offset = (long)p->start_lba * 512;
        size_t left = (size_t)p->sector_count * 512;

        if (fseek(in, offset, SEEK_SET) != 0 || fseek(out, offset, SEEK_SET) != 0) {
            goto done;
        }

        while (left > 0) {
            size_t n = left < sizeof(buffer) ? left : sizeof(buffer);

            if (fread(buffer, 1, n, in) != n || fwrite(buffer, 1, n, out) != n) {
                fprintf(stderr, "%s: partition %d incomplete\n", source, i + 1);
                goto done;
            }

            left -= n;
        }
    }

    result = 0;

done:
    if (in) fclose(in);
    if (out && fclose(out) != 0) result = 1;
    return result;
}

int partition_copy_file(const char *iso_path, const PartitionTable *table, const char *spec) {
    char *colon;
    long index = strtol(spec, &colon, 10);

    if (*colon != ':' || index < 1 || index > table->count) {
        fprintf(stderr, "Invalid --copy: %s\n", spec);
        return 1;
    }

    char image[4096];
    snprintf(image, sizeof(image), "%s@@%llu", iso_path, (unsigned long long)table->partitions[index - 1].start_lba * 512);

    char *argv[] = {"mcopy", "-o", "-i", image, colon + 1, "::/", NULL};
    return run(argv);
}