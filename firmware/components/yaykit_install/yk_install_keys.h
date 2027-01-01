// The public keys this build trusts for slot images (firmware/signing/README.md): the release keys, the same as the
// store's RELEASE_KEYS (packages/cloud/src/firmware-signature.ts); development builds (CONFIG_YAY_DEV) add the
// developer key, so images built and signed on the bench install on the test device. The store never offers what the
// developer key signs. A key can be for extensions only (the automation key, 0.1.17): it never signs the system's own
// firmware (yay, recovery, launcher), like the store's `scope: 'extensions'`.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "yaykit_sig.h"
#include "yk_install_key_off.h"

/** The keys, and their number in `count`. */
const uint8_t (*yk_install_keys(size_t *count))[YK_SIG_KEY_BYTES];

/** Whether the key with this id signs extensions only. */
bool yk_install_key_extensions_only(const char *key_id);

/** Whether `signature` is one of the keys' over `image`, as yk_sig_verify judges it, with a key that may sign this app:
 *  for the system's own firmware a key for extensions only is not one of the keys ("unknown-key", what the store
 *  answers too), and for any image a key that is off (the list below) is not one either ("unknown-key"). Needs about
 *  3 KB of stack, like yk_sig_verify. */
yk_sig_result_t yk_install_verify(const yk_sig_image_t *image, const char *signature);

// ---------------------------------------------------------------- 钥匙作废名单 (Yay 0.3.9, #3997)
// hello.ok's revokedKeys: keys whose images no round screen takes any more, without a firmware that leaves them out
// (docs/delivery/2026-12-19-测试员签名钥匙.md 3). The device keeps the list (yaykit_install.c: NVS yk_sys/key_off, kept
// by a factory reset); it only ever grows. Whatever way an image comes (the store, the card, a package, an address) it is
// judged by yk_install_verify, so all of them stop taking it at once. What is in slots 2 and 3 already stays.

/** The list kept: up to this many key ids, in the order they came. */
#define YK_INSTALL_KEY_OFF_MAX 8
typedef struct {
    uint8_t n;
    char id[YK_INSTALL_KEY_OFF_MAX][17];
} yk_install_key_off_t;

/** A key id: 16 lowercase hex characters (^[0-9a-f]{16}$). */
bool yk_install_key_id_ok(const char *id);
/** `got`'s ids that `list` has not, added to it in their order while it has room; one that is not a key id is left
 *  out. How many were added; into `full` (may be NULL) how many more there were than room. */
int yk_install_key_off_add(yk_install_key_off_t *list, const char (*got)[17], int n, int *full);
/** The list as NVS keeps it: the ids, 16 characters each, nothing between. Its length; 0 none (or no room). */
size_t yk_install_key_off_encode(const yk_install_key_off_t *list, char *out, size_t size);
/** ... and back. False, the list empty: not one (a length not of ids, an id that is not one, one twice). */
bool yk_install_key_off_decode(yk_install_key_off_t *list, const char *blob, size_t len);
/** From now on the keys of this build that `list` names are off, in its order, but for one that would leave no key that
 *  may sign Yay (保险: Yay could not be updated any more; the automation key signs extensions only, never counts): that
 *  one stays as it was. Bit i of the answer: list->id[i] stayed for that. A key this build does not have is not in it. */
uint8_t yk_install_key_off_use(const yk_install_key_off_t *list);
/** Whether the key with this id is one of this build's and is off. */
bool yk_install_key_off(const char *key_id);
// yk_install_key_off_signed() and yk_install_keys_off_any(): yk_install_key_off.h.
