// Wi-Fi going wrong on purpose, for a bench (development builds only: CONFIG_YK_WIFI_DEV_FAULTS, which only the main
// firmware's development build selects). R-022 深睡定时醒 needs to see what its dark wake does when the router is gone,
// refuses the password, or gives no address (docs/delivery/2026-12-04-r022-deep-sleep-wake.md 11), without touching the
// networks a device remembers.
//
// How: the link wraps esp_wifi_connect() (-Wl,--wrap, CMakeLists.txt), so yaykit_wifi.c is the same file, byte for
// byte, with this on or off. Every attempt yaykit_wifi makes goes through the wrapper, which, as asked:
//   no_ap    puts a name no router has into esp_wifi's RAM configuration: the router is gone (NO_AP_FOUND);
//   bad_key  keeps the name, puts a wrong password: the router refuses it (changed, or a restart that lost it);
//   no_ip    stops the DHCP client: linked, but no address ever comes (DHCP stuck; esp_netif_action_connected then
//            finds no static address either and says nothing).
// Never written anywhere: the remembered networks (yk_wifi/nets) and esp_wifi's stored copy (nvs.net80211) stay as they
// were, because yaykit_wifi keeps esp_wifi's storage at RAM for attempts and stores a network only once it has an
// address, which none of these gives. The fault lives in RTC memory: it lasts through deep sleep (the dark wakes it is
// for) and a restart or a power cut clears it.
#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "esp_wifi.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    YK_WIFI_FAULT_NONE,
    YK_WIFI_FAULT_NO_AP,
    YK_WIFI_FAULT_BAD_KEY,
    YK_WIFI_FAULT_NO_IP,
} yk_wifi_fault_t;

/** From the next attempt on (one already made is left alone). Clearing no_ip starts the DHCP client again; clearing
 *  no_ap or bad_key asks for the remembered network at once (yk_wifi_retry_now(), for up to 10 s, from a task of its
 *  own), so that it joins in seconds and not after the round's backoff. Any task but esp_timer's. */
void yk_wifi_dev_fault(yk_wifi_fault_t fault);
yk_wifi_fault_t yk_wifi_dev_fault_now(void);
/** "none", "no_ap", "bad_key", "no_ip". */
const char *yk_wifi_dev_fault_name(yk_wifi_fault_t fault);
/** The fault by its name; false for any other. */
bool yk_wifi_dev_fault_parse(const char *name, yk_wifi_fault_t *out);
/** What `fault` does to the configuration about to be tried: true when it changed it. bad_key on a network with no
 *  password changes nothing (nothing to refuse). Pure: the host tests' own. */
bool yk_wifi_dev_fault_config(yk_wifi_fault_t fault, wifi_config_t *conf);
/** Registers `wifi_fault [none|no_ap|bad_key|no_ip]` (no argument: what it is now). */
esp_err_t yk_wifi_dev_register_console(void);

/** The name no_ap tries, and the password bad_key tries (its second when the network's own is that). */
#define YK_WIFI_DEV_NO_AP_SSID "yk-dev-no-such-ap"
#define YK_WIFI_DEV_BAD_KEY "yk-dev-wrong-key"

#ifdef __cplusplus
}
#endif
