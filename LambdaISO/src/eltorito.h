#ifndef LAMBDAISO_ELTORITO_H
#define LAMBDAISO_ELTORITO_H

#include <stdint.h>

#define ELTORITO_SECTOR_SIZE 2048

int eltorito_create_catalog(const char *iso_path, uint32_t catalog_lba, uint32_t boot_image_lba);
int eltorito_add_boot_image(const char *iso_path, const char *boot_image_path, uint32_t boot_image_lba);

#endif