#ifndef LAMBDAISO_ISO9660_H
#define LAMBDAISO_ISO9660_H

#include <stdint.h>

#define ISO_SECTOR_SIZE 2048

int iso_create(const char *output_path, const char *volume_name, const char *input_file);

#endif