// Host tests only: said nowhere, its arguments used all the same.
#pragma once
static inline void esp_log_none(const char *tag, const char *format, ...) { (void)tag, (void)format; }
#define ESP_LOGI(tag, ...) esp_log_none(tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...) esp_log_none(tag, __VA_ARGS__)
#define ESP_LOGE(tag, ...) esp_log_none(tag, __VA_ARGS__)
