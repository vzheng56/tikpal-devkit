// Wi-Fi going wrong on purpose (yk_wifi_dev.h): development builds only, built with CONFIG_YK_WIFI_DEV_FAULTS.
#include "yk_wifi_dev.h"

#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_console.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "yaykit_wifi.h"

// Through deep sleep (R-022's dark wakes); a restart or a power cut sets it back to none.
static RTC_DATA_ATTR volatile uint8_t s_fault;

static const char *const NAMES[] = {"none", "no_ap", "bad_key", "no_ip"};

esp_err_t __real_esp_wifi_connect(void);

const char *yk_wifi_dev_fault_name(yk_wifi_fault_t fault) {
    return (unsigned)fault < sizeof(NAMES) / sizeof(NAMES[0]) ? NAMES[fault] : "?";
}

bool yk_wifi_dev_fault_parse(const char *name, yk_wifi_fault_t *out) {
    for (unsigned i = 0; name && i < sizeof(NAMES) / sizeof(NAMES[0]); i++)
        if (!strcmp(name, NAMES[i])) {
            *out = (yk_wifi_fault_t)i;
            return true;
        }
    return false;
}

yk_wifi_fault_t yk_wifi_dev_fault_now(void) { return (yk_wifi_fault_t)s_fault; }

static esp_netif_t *sta_netif(void) { return esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"); }

/** Cleared, the remembered network at once (BOSS-2 12-05): yaykit_wifi may be waiting out a round's backoff (15–60 s;
 *  yk_wifi_retry_now() ends it), or the round's last attempt, made with the fault, may still be on its way, and the
 *  wait begins only once it fails (yk_wifi_retry_now() is refused until then). So asked now and then each second for
 *  CLEAR_RETRY_S, until it has joined: in a task of its own, never in an esp_timer callback (the timers' one task). */
#define CLEAR_RETRY_S 10

static void clear_retry(void *arg) {
    (void)arg;
    for (int i = 0; i <= CLEAR_RETRY_S && yk_wifi_state() != YK_WIFI_CONNECTED; i++) {
        if (s_fault != YK_WIFI_FAULT_NONE) break;  // set again meanwhile
        yk_wifi_retry_now("wifi_fault cleared");
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    vTaskDelete(NULL);
}

void yk_wifi_dev_fault(yk_wifi_fault_t fault) {
    const yk_wifi_fault_t was = (yk_wifi_fault_t)s_fault;
    s_fault = (uint8_t)fault;
    esp_netif_t *sta = sta_netif();
    // no_ip stopped the DHCP client at an attempt: on again, so that the next link gets its address
    if (was == YK_WIFI_FAULT_NO_IP && fault != YK_WIFI_FAULT_NO_IP && sta) esp_netif_dhcpc_start(sta);
    printf("YK_WIFI fault=%s (development build; a restart clears it)\n", yk_wifi_dev_fault_name(fault));
    if (fault == YK_WIFI_FAULT_NONE && (was == YK_WIFI_FAULT_NO_AP || was == YK_WIFI_FAULT_BAD_KEY) &&
        xTaskCreate(clear_retry, "yk_wifi_clear", 2560, NULL, 2, NULL) != pdPASS)
        yk_wifi_retry_now("wifi_fault cleared");  // no task: once, now
}

bool yk_wifi_dev_fault_config(yk_wifi_fault_t fault, wifi_config_t *conf) {
    switch (fault) {
    case YK_WIFI_FAULT_NO_AP:
        memset(conf->sta.ssid, 0, sizeof(conf->sta.ssid));
        memcpy(conf->sta.ssid, YK_WIFI_DEV_NO_AP_SSID, strlen(YK_WIFI_DEV_NO_AP_SSID));
        conf->sta.bssid_set = false;
        conf->sta.channel = 0;  // looked for on every channel, as a router that is gone is
        conf->sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
        return true;
    case YK_WIFI_FAULT_BAD_KEY: {
        if (!conf->sta.password[0]) return false;  // an open network: nothing to refuse
        const char *bad = YK_WIFI_DEV_BAD_KEY;
        if (!strncmp((const char *)conf->sta.password, bad, sizeof(conf->sta.password))) bad = YK_WIFI_DEV_BAD_KEY "2";
        memset(conf->sta.password, 0, sizeof(conf->sta.password));
        memcpy(conf->sta.password, bad, strlen(bad));
        return true;
    }
    default:
        return false;
    }
}

/** Every esp_wifi_connect() of the firmware lands here (-Wl,--wrap=esp_wifi_connect). yaykit_wifi calls it holding its
 *  radio lock, with esp_wifi's storage at RAM: the configuration changed here is never stored. */
esp_err_t __wrap_esp_wifi_connect(void) {
    const yk_wifi_fault_t fault = (yk_wifi_fault_t)s_fault;
    if (fault == YK_WIFI_FAULT_NO_AP || fault == YK_WIFI_FAULT_BAD_KEY) {
        wifi_config_t conf;
        if (esp_wifi_get_config(WIFI_IF_STA, &conf) == ESP_OK && yk_wifi_dev_fault_config(fault, &conf))
            esp_wifi_set_config(WIFI_IF_STA, &conf);
        volatile uint8_t *p = (volatile uint8_t *)&conf;  // its password leaves the stack
        for (size_t i = 0; i < sizeof(conf); i++) p[i] = 0;
    } else if (fault == YK_WIFI_FAULT_NO_IP) {
        esp_netif_t *sta = sta_netif();
        if (sta) esp_netif_dhcpc_stop(sta);  // already stopped: ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED, as wanted
    }
    if (fault != YK_WIFI_FAULT_NONE) printf("YK_WIFI fault=%s attempt\n", yk_wifi_dev_fault_name(fault));
    return __real_esp_wifi_connect();
}

static int fault_cmd(int argc, char **argv) {
    yk_wifi_fault_t f = YK_WIFI_FAULT_NONE;
    if (argc >= 2 && !yk_wifi_dev_fault_parse(argv[1], &f)) {
        printf("usage: wifi_fault [none|no_ap|bad_key|no_ip]\n");
        return 1;
    }
    if (argc >= 2) yk_wifi_dev_fault(f);
    else printf("YK_WIFI fault=%s\n", yk_wifi_dev_fault_name(yk_wifi_dev_fault_now()));
    return 0;
}

esp_err_t yk_wifi_dev_register_console(void) {
    const esp_console_cmd_t cmd = {
        .command = "wifi_fault",
        .help = "wifi_fault [none|no_ap|bad_key|no_ip]: Wi-Fi going wrong on purpose (development builds; a restart "
                "clears it)",
        .func = fault_cmd};
    return esp_console_cmd_register(&cmd);
}
