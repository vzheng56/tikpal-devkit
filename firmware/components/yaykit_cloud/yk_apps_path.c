#include "yk_apps_path.h"

#include <stdio.h>

#include "yk_locale.h"

int yk_api_apps_path(char *out, size_t size, const char *layout, const char *lang, int max, bool icon_color) {
    char n[16] = "";
    if (max > 0) snprintf(n, sizeof(n), "&max=%d", max);
    return snprintf(out, size, "/device/v1/apps?layout=%s&lang=%s%s%s", layout ? layout : "yaykit-v1",
                    yk_locale_catalog(lang), icon_color ? "&iconColor=1" : "", n);  // "zh…" Chinese, else English (#545)
}

size_t yk_api_apps_body_max(int max, bool icon_color) { return max > 0 || icon_color ? YK_API_APPS_BODY_MAX : 0; }
