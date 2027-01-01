// GET /device/v1/apps's path (yk_cloud_apps, yk_cloud_apps_with). Pure C, host tested (test/test_cloud.c). The
// component's own, under yk_api_* as the review's list blocks for apps (devkit/review/symbols.json).
#pragma once

#include <stdbool.h>
#include <stddef.h>

/** "/device/v1/apps?layout=<layout>&lang=<zh|en>", then "&iconColor=1" with `icon_color` (B-038, Yay 0.3.3: the
 *  answer's first 8 items carry iconColorFile beside iconFile) and "&max=<max>" with `max` > 0 (at most that many
 *  apps; 项目总策划【定案 17:20】). Neither: the path as it ever was. `layout` NULL: yaykit-v1; `lang` as
 *  yk_locale_catalog() asks. The length it wanted, as snprintf. */
int yk_api_apps_path(char *out, size_t size, const char *layout, const char *lang, int max, bool icon_color);
/** How much of that request's answer is read (Yay 0.3.4, 固件总策划 12-02): YK_API_APPS_BODY_MAX for the newer query
 *  (`max` > 0 or `icon_color`: Yay's &iconColor=1&max=30, 30 apps with colour icons, up to ~37 KB), 0 for the path as it
 *  ever was (yk_cloud_apps: an extension's, the 32 KB every answer has, to the byte). */
#define YK_API_APPS_BODY_MAX (48 * 1024)
size_t yk_api_apps_body_max(int max, bool icon_color);
