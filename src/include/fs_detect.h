#ifndef FILESYSTEM_DETECT_H
#define FILESYSTEM_DETECT_H

#include <partition.h>

filesystem_type_t filesystem_detect(partition_device_t *part);

void filesystem_detect_all(void);

const char *filesystem_get_name(filesystem_type_t type);

#endif