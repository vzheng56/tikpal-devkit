#include "yk_install_keys.h"

#include <string.h>

#include "sdkconfig.h"
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#else
#define EXT_RAM_BSS_ATTR
#endif

// Uncompressed P-256 points (0x04 ‖ X ‖ Y). A new release key goes here (and into RELEASE_KEYS) in firmware that
// devices have before anything is signed with it; one is removed only after firmware without it has shipped.
static const uint8_t KEYS[][YK_SIG_KEY_BYTES] = {
    // Release key 07f1c022330a0a65 (2026-10-20). Private half: the release Mac, outside the repository.
    {0x04, 0x73, 0xb2, 0x61, 0x09, 0x96, 0xf3, 0xb4, 0xea, 0x94, 0xb3, 0xf5, 0xf7, 0x22, 0x85, 0x77, 0x41,
     0x7f, 0xcb, 0x36, 0x71, 0x44, 0xb1, 0xdc, 0xeb, 0x26, 0x0b, 0xfb, 0xa3, 0xce, 0xc8, 0xd1, 0x81, 0x0e,
     0xac, 0x60, 0x90, 0xb7, 0x4f, 0xc4, 0x26, 0x00, 0xfa, 0x12, 0xc5, 0x83, 0x14, 0x86, 0x32, 0x6b, 0x70,
     0x73, 0xd6, 0xf9, 0x09, 0x49, 0xb5, 0xbd, 0x64, 0x78, 0x27, 0x82, 0x30, 0xa3, 0x9c},
    // Automation key 11cce39eabf1dcab (2026-11-07), extensions only: the release Mac's Secure Enclave.
    {0x04, 0x7e, 0x87, 0xcc, 0x45, 0x07, 0x9e, 0x02, 0xc8, 0x3d, 0xf4, 0xaa, 0xc6, 0xb6, 0x5e, 0x4d, 0x83,
     0x16, 0x97, 0x06, 0x8f, 0x42, 0xe3, 0xcc, 0x3b, 0xd1, 0xdc, 0x7e, 0xc2, 0x5b, 0x3c, 0x9c, 0x0e, 0x54,
     0x8e, 0x41, 0x4c, 0x46, 0xf6, 0x63, 0x8b, 0x8c, 0x48, 0xe9, 0x92, 0xb4, 0x4c, 0x35, 0x0b, 0xac, 0x30,
     0x74, 0x64, 0xd0, 0xee, 0x8f, 0xab, 0x94, 0x96, 0x1a, 0x78, 0xd8, 0x3b, 0x8c, 0x8f},
    // Release key ea80d42c363d41a1 firmware-release-2 (2026-12-19, Yay 0.3.9): a second key that may sign Yay, so that
    // revoking 07f1c022 (钥匙作废名单, #3999) takes effect at once and Yay still has a key to be updated with. Nothing is
    // signed with it yet.
    {0x04, 0x7f, 0x2a, 0x75, 0xeb, 0x64, 0xe8, 0x54, 0xbe, 0x33, 0xa6, 0x06, 0x96, 0x78, 0x17, 0xc8, 0xf8,
     0x6a, 0x28, 0x2f, 0xf2, 0x93, 0xc1, 0x7f, 0x24, 0x4e, 0x28, 0x4b, 0xad, 0x3f, 0x1c, 0x57, 0x70, 0xf9,
     0x0f, 0xac, 0xef, 0x9a, 0x25, 0x0f, 0xd4, 0x27, 0x45, 0xc6, 0x69, 0x35, 0x8a, 0x32, 0x2e, 0xb5, 0x0d,
     0xf3, 0x42, 0x62, 0x5e, 0xfb, 0x28, 0x3a, 0x22, 0x15, 0x5e, 0x35, 0x52, 0x39, 0x50},
#if CONFIG_YAY_DEV
    // Developer key acdc1a5c2d08e68c (2026-10-21): bench builds only, never trusted by the store.
    {0x04, 0xd2, 0x14, 0x55, 0xec, 0x5b, 0xfe, 0xe9, 0xb9, 0xcb, 0xf9, 0x16, 0x86, 0xe8, 0x2a, 0xa0, 0x70,
     0x54, 0x9c, 0x07, 0x7c, 0xa1, 0x7c, 0xdc, 0xac, 0x01, 0x5d, 0x28, 0x1e, 0xf9, 0xd6, 0x23, 0xe9, 0xe0,
     0x29, 0x47, 0x1d, 0x94, 0x03, 0x35, 0x67, 0x27, 0xe9, 0x28, 0xbf, 0x84, 0xad, 0x19, 0xb7, 0x3b, 0x30,
     0x13, 0x20, 0x0d, 0xc8, 0x21, 0x0f, 0x14, 0xa0, 0x69, 0x06, 0x94, 0x60, 0x70, 0xc9},
#endif
};

#define KEY_COUNT (sizeof(KEYS) / sizeof(KEYS[0]))

// The keys above that sign extensions only (slots 2 and 3), by key id: the store's `scope: 'extensions'`. One goes
// here and there together (tests/firmware-signature.test.ts checks both lists are the same).
static const char *const EXTENSIONS_ONLY[] = {"11cce39eabf1dcab"};

// The system's own firmware: what a key for extensions only never signs (packages/cloud's SYSTEM_FIRMWARE).
static const char *const SYSTEM_FIRMWARE[] = {"yay", "recovery", "launcher"};

const uint8_t (*yk_install_keys(size_t *count))[YK_SIG_KEY_BYTES] {
    *count = KEY_COUNT;
    return KEYS;
}

bool yk_install_key_extensions_only(const char *key_id) {
    for (size_t i = 0; key_id && i < sizeof(EXTENSIONS_ONLY) / sizeof(EXTENSIONS_ONLY[0]); i++)
        if (!strcmp(key_id, EXTENSIONS_ONLY[i])) return true;
    return false;
}

static bool system_firmware(const char *slug) {
    for (size_t i = 0; slug && i < sizeof(SYSTEM_FIRMWARE) / sizeof(SYSTEM_FIRMWARE[0]); i++)
        if (!strcmp(slug, SYSTEM_FIRMWARE[i])) return true;
    return false;
}

// ---------------------------------------------------------------- 钥匙作废名单 (Yay 0.3.9, #3997)

// Bit i: KEYS[i] is off. Set whole by yk_install_key_off_use (the loop's, at start yk_install_init's), read by any task:
// one 32-bit word, never half of one.
static volatile uint32_t s_off;
_Static_assert(KEY_COUNT <= 32, "a bit per key");

bool yk_install_key_id_ok(const char *id) {
    if (!id || strlen(id) != 16) return false;
    for (int i = 0; i < 16; i++)
        if (!((id[i] >= '0' && id[i] <= '9') || (id[i] >= 'a' && id[i] <= 'f'))) return false;
    return true;
}

static bool listed(const yk_install_key_off_t *list, const char *id) {
    for (int i = 0; i < list->n; i++)
        if (!strcmp(list->id[i], id)) return true;
    return false;
}

int yk_install_key_off_add(yk_install_key_off_t *list, const char (*got)[17], int n, int *full) {
    int added = 0, left = 0;
    if (list->n > YK_INSTALL_KEY_OFF_MAX) list->n = 0;  // not one: as none
    for (int i = 0; got && i < n; i++) {
        if (!yk_install_key_id_ok(got[i]) || listed(list, got[i])) continue;
        if (list->n == YK_INSTALL_KEY_OFF_MAX) {
            left++;
            continue;
        }
        memcpy(list->id[list->n++], got[i], 17);
        added++;
    }
    if (full) *full = left;
    return added;
}

size_t yk_install_key_off_encode(const yk_install_key_off_t *list, char *out, size_t size) {
    const size_t len = (size_t)list->n * 16;
    if (list->n > YK_INSTALL_KEY_OFF_MAX || len > size) return 0;
    for (int i = 0; i < list->n; i++) memcpy(out + i * 16, list->id[i], 16);
    return len;
}

bool yk_install_key_off_decode(yk_install_key_off_t *list, const char *blob, size_t len) {
    memset(list, 0, sizeof(*list));
    if (!blob || len % 16 || len > YK_INSTALL_KEY_OFF_MAX * 16) return false;
    for (size_t at = 0; at < len; at += 16) {
        char id[17];
        memcpy(id, blob + at, 16);
        id[16] = 0;
        if (!yk_install_key_id_ok(id) || listed(list, id)) {
            memset(list, 0, sizeof(*list));
            return false;
        }
        memcpy(list->id[list->n++], id, 17);
    }
    return true;
}

// KEYS' ids, made once (a SHA-256 each): the card's index asks for every package it lists, on the loop's stack too.
// Two tasks making them at once write the same bytes.
EXT_RAM_BSS_ATTR static char s_ids[KEY_COUNT][17];
static volatile bool s_ids_made;

/** KEYS' index of this id, or -1: not a key of this build. */
static int key_at(const char *id) {
    if (!s_ids_made) {
        for (size_t i = 0; i < KEY_COUNT; i++)
            if (!yk_sig_key_id(KEYS[i], s_ids[i])) s_ids[i][0] = 0;
        s_ids_made = true;
    }
    for (size_t i = 0; id && i < KEY_COUNT; i++)
        if (s_ids[i][0] && !strcmp(s_ids[i], id)) return (int)i;
    return -1;
}

/** Whether a key that may sign Yay (not one for extensions only) is left with `off` (s_ids made: key_at first). */
static bool yay_key_left(uint32_t off) {
    for (size_t i = 0; i < KEY_COUNT; i++)
        if (!(off & (1u << i)) && s_ids[i][0] && !yk_install_key_extensions_only(s_ids[i])) return true;
    return false;
}

uint8_t yk_install_key_off_use(const yk_install_key_off_t *list) {
    uint32_t off = 0;
    uint8_t kept = 0;
    for (int i = 0; list && i < list->n && i < YK_INSTALL_KEY_OFF_MAX; i++) {
        const int at = key_at(list->id[i]);
        if (at < 0) continue;  // not a key of this build: nothing it signed is installed here anyway
        if (!yay_key_left(off | (1u << at))) {
            kept |= (uint8_t)(1u << i);  // 保险: Yay would have no key left, and no way to an update
            continue;
        }
        off |= 1u << at;
    }
    s_off = off;
    return kept;
}

bool yk_install_key_off(const char *key_id) {
    const int at = key_at(key_id);
    return at >= 0 && (s_off & (1u << at));
}

bool yk_install_keys_off_any(void) { return s_off != 0; }

bool yk_install_key_off_signed(const char *signature) {
    // "yks1.<key id>.<r‖s>" (yaykit_sig.h): the id, before anything else is looked at.
    if (!s_off || !signature || strncmp(signature, "yks1.", 5) || strlen(signature) < 22 || signature[21] != '.')
        return false;
    char id[17];
    memcpy(id, signature + 5, 16);
    id[16] = 0;
    return yk_install_key_off(id);
}

yk_sig_result_t yk_install_verify(const yk_sig_image_t *image, const char *signature) {
    // The keys that may sign this image: a key that is off is not one of them, so what it signed is "unknown-key"
    // (the order of the verdicts stays yk_sig_verify's: the spelling, the fields, then the key, then the curve). For the
    // system's own firmware, a key for extensions only is not one either (what the store answers too).
    const bool system = image && system_firmware(image->slug);
    const uint32_t off = s_off;
    if (!system && !off) return yk_sig_verify(image, signature, KEYS, KEY_COUNT);
    uint8_t allowed[KEY_COUNT][YK_SIG_KEY_BYTES];
    size_t n = 0;
    for (size_t i = 0; i < KEY_COUNT; i++) {
        char id[17];
        if (off & (1u << i)) continue;
        if (system && yk_sig_key_id(KEYS[i], id) && yk_install_key_extensions_only(id)) continue;
        memcpy(allowed[n++], KEYS[i], YK_SIG_KEY_BYTES);
    }
    return yk_sig_verify(image, signature, (const uint8_t (*)[YK_SIG_KEY_BYTES])allowed, n);
}
