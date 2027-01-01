// Host tests only (test_catalog_io.c): a partition in memory (the test's fake flash).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
typedef enum { ESP_PARTITION_TYPE_DATA = 1 } esp_partition_type_t;
typedef enum { ESP_PARTITION_SUBTYPE_ANY = 0xff } esp_partition_subtype_t;
typedef struct {
    uint32_t size;
} esp_partition_t;
const esp_partition_t *esp_partition_find_first(esp_partition_type_t type, esp_partition_subtype_t subtype, const char *label);
esp_err_t esp_partition_read(const esp_partition_t *p, size_t at, void *dst, size_t size);
esp_err_t esp_partition_write(const esp_partition_t *p, size_t at, const void *src, size_t size);
esp_err_t esp_partition_erase_range(const esp_partition_t *p, size_t at, size_t size);
