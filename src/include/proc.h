#include <stdint.h>
#include <vfs.h>

#define TSC_HZ 1000000000ULL
#define PROC_BUFFER_SIZE 4096

void proc_init(void);
void proc_populate_tasks(vfs_node_t *root);
void proc_refresh_tasks(void);