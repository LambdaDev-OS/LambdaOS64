#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

bool boot_kernel_stack_create(size_t size);

uint64_t boot_kernel_stack_top(void);