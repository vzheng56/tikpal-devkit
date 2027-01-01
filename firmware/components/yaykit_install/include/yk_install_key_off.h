// 钥匙作废名单 (Yay 0.3.9, #3997): what the rest of the firmware asks of the keys that are off, without yaykit_install.h
// (no ESP-IDF header here: yay_tf.c's host test takes it as it is). yaykit_install.h has the rest: hello.ok's list taken
// and kept (yk_install_keys_off_take); yk_install_keys.h how the list is used.
#pragma once

#include <stdbool.h>

/** Whether `signature` ("yks1.<key id>.…") is a key's that is off: not installed, and not to be offered. Any task. */
bool yk_install_key_off_signed(const char *signature);
/** Whether any key of this build is off. Any task. */
bool yk_install_keys_off_any(void);
