// Host tests only (test_catalog_io.c): PSRAM is the host's heap, and may have no block for one of them (heap_ask).
#pragma once
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_INTERNAL 2
int heap_ask(size_t size);  // the test's: whether there is one
static inline void *heap_caps_malloc(size_t size, unsigned caps) { (void)caps; return heap_ask(size) ? malloc(size) : NULL; }
static inline void heap_caps_free(void *p) { free(p); }
