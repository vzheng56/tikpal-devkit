# esp_websocket_client 1.8.0, as Yay carries it

A copy of `espressif/esp_websocket_client` 1.8.0 from the ESP Component Registry
(https://github.com/espressif/esp-protocols/tree/master/components/esp_websocket_client), Apache License 2.0 (`LICENSE`,
unchanged). Its files are the registry's (checked against its CHECKSUMS.json, 2026-11-24), without `examples/` and
`tests/`, with one change and this file added.

## The change (2026-11-24)

`esp_websocket_client.c`, `esp_websocket_client_task()`, `WEBSOCKET_STATE_INIT`: `esp_transport_connect()` runs with
`client->lock` given back (`xSemaphoreGiveRecursive`) and taken again after it (`xSemaphoreTakeRecursive`). Two lines,
commented where they are.

Why: holding the lock through the connect kept the task at a priority it had inherited for a moment during the TLS
handshake (lwIP's tcpip task 18, Wi-Fi 23), because FreeRTOS gives an inherited priority back only when the task holds
no mutex at all. The handshake's ECDSA then held a core for 0.4–1.6 s and the microphones' capture lost its reads (1 s of
a full handshake: 7 frames of 50). With the change, 16 full handshakes on the device kept the task at its own priority 5
and every read (docs/delivery/2026-11-24-开机开麦慢-排查.md; the measurements in PR #3169).

Who calls in while it connects, without the lock now: `esp_websocket_client_send_*` returns at once when not connected
(it checks the state before the lock); `esp_websocket_client_stop()` and `_destroy()` never took the lock, they wait for
this task to end. Set-ups that take the lock (`set_uri`, `set_headers`, `append_header`, `close`) are not called by Yay;
calling them during a connect would now run beside it.

## Moving to a newer version

Take the registry's new `esp_websocket_client` into this folder, check its `esp_websocket_client_task()` still connects
inside the loop's one `client->lock`, and put the two lines back. When upstream connects without the lock itself, drop
this copy and go back to the registry dependency in `yaykit_session` (its `idf_component.yml` and `PRIV_REQUIRES`) and
the firmwares' `EXTRA_COMPONENT_DIRS`. As of 2026-11-24 esp-protocols master was still 1.8.0, connecting under the lock.
