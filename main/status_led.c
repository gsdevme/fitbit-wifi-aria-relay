/**
 * @file status_led.c
 * @brief Status LED driver: renders a status_led_state_t as a blink pattern.
 *
 * A 100 ms periodic esp_timer advances a tick counter and drives GPIO8
 * (active-low: level 0 is on) according to the current state:
 * - OFF: off.
 * - CONNECTING: toggles every tick (5 Hz blink).
 * - UP: solid on.
 * - SCALE: within each 10-tick (1 s) cycle, on at ticks 0 and 2, off
 *   otherwise.
 *
 * The state is shared between the callers of status_led_set() and the timer
 * callback. It is a `volatile` word-sized enum, written in one store and read
 * once per tick; on the single-core ESP32-C3 those accesses are atomic, so no
 * portMUX is needed. The tick counter is touched only by the timer callback.
 */

#include "status_led.h"

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"

#define STATUS_LED_GPIO 8
#define STATUS_LED_TICK_US (100 * 1000)
#define STATUS_LED_SCALE_CYCLE 10

static const char *TAG = "status_led";

static volatile status_led_state_t s_state = STATUS_LED_OFF;
static esp_timer_handle_t s_timer;
static uint32_t s_tick;

/**
 * @brief Drive the LED pin.
 *
 * @param on true to light the LED, false to turn it off.
 */
static void led_write(bool on)
{
    gpio_set_level(STATUS_LED_GPIO, on ? 0 : 1);
}

/**
 * @brief Decide whether the LED is lit for a state at a given tick.
 *
 * @param state The state being shown.
 * @param tick  The free-running tick counter.
 * @return true when the LED should be on.
 */
static bool led_on_at(status_led_state_t state, uint32_t tick)
{
    switch (state) {
    case STATUS_LED_CONNECTING:
        return (tick & 1U) == 0;
    case STATUS_LED_UP:
        return true;
    case STATUS_LED_SCALE: {
        uint32_t phase = tick % STATUS_LED_SCALE_CYCLE;
        return phase == 0 || phase == 2;
    }
    case STATUS_LED_OFF:
    default:
        return false;
    }
}

/**
 * @brief esp_timer callback: render the current state for this tick.
 *
 * @param arg Unused.
 */
static void led_tick(void *arg)
{
    (void)arg;
    status_led_state_t state = s_state;
    led_write(led_on_at(state, s_tick));
    s_tick++;
}

esp_err_t status_led_init(void)
{
    const gpio_config_t io = {
        .pin_bit_mask = 1ULL << STATUS_LED_GPIO,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t e = gpio_config(&io);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "gpio_config failed: %s", esp_err_to_name(e));
        return e;
    }
    led_write(false);

    const esp_timer_create_args_t args = {
        .callback = led_tick,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "status_led",
    };
    e = esp_timer_create(&args, &s_timer);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "esp_timer_create failed: %s", esp_err_to_name(e));
        return e;
    }
    e = esp_timer_start_periodic(s_timer, STATUS_LED_TICK_US);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "esp_timer_start_periodic failed: %s", esp_err_to_name(e));
        esp_timer_delete(s_timer);
        s_timer = NULL;
        return e;
    }
    return ESP_OK;
}

void status_led_set(status_led_state_t s)
{
    s_state = s;
}
