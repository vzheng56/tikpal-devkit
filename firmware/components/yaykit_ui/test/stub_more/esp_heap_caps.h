// Host tests only (test_more_page.c): PSRAM the test counts, runs short of, and has fail at the one it wants.
#pragma once
#include <stddef.h>
#define MALLOC_CAP_SPIRAM 1
void *heap_caps_malloc(size_t n, int caps);
void *heap_caps_calloc(size_t n, size_t size, int caps);
void heap_caps_free(void *p);
size_t heap_caps_get_free_size(int caps);
