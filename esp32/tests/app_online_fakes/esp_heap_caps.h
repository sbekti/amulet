#pragma once
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 0
#define MALLOC_CAP_8BIT 0
#define MALLOC_CAP_DMA 1
#define heap_caps_malloc(n, caps) malloc(n)
size_t heap_caps_get_free_size(unsigned caps);
