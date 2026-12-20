/**
 * @file status_led.h
 * @brief Status LED driver for the ESP32-C3 Super Mini on-board LED.
 *
 * The LED on GPIO8 (active-low) shows the relay state as a blink pattern
 * driven by a 100 ms periodic esp_timer. Callers only pick the state with
 * status_led_set(); the timer renders it.
 */

#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Relay states the LED can show.
 */
typedef enum {
    STATUS_LED_OFF,        /**< LED off. */
    STATUS_LED_CONNECTING, /**< 5 Hz blink while the upstream link comes up. */
    STATUS_LED_UP,         /**< Solid on while the upstream link is up. */
    STATUS_LED_SCALE,      /**< Double blink once a second: upstream up and the scale associated. */
} status_led_state_t;

/**
 * @brief Configure GPIO8 as an output, turn the LED off and start the timer.
 *
 * A failing GPIO configuration or timer create/start is logged and its
 * error returned; it never aborts.
 *
 * @return ESP_OK on success, or the failing ESP-IDF error code.
 */
esp_err_t status_led_init(void);

/**
 * @brief Select the pattern the LED shows from the next tick on.
 *
 * Safe to call from any task or esp_timer callback, before or after
 * status_led_init().
 *
 * @param s The state to show.
 */
void status_led_set(status_led_state_t s);

#ifdef __cplusplus
}
#endif
