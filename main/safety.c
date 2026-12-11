/*
 * safety_task : securite fonctionnelle (fiche, sections 5.2 et BF10).
 * Priorite maximale, coeur 1, periode 10 ms. Ne depend ni du reseau ni de l'IA.
 *
 * Deja en place : arret d'urgence (GPIO 15), acquittement (GPIO 18), relais.
 * A ajouter     : surintensite INA226 (ALERT, GPIO 21), defaut DRV8833
 *                 (nFAULT, GPIO 38), temperature > 60 C, perte reseau > 30 s.
 */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"

#include "config.h"
#include "app_state.h"
#include "tasks.h"

static const char *TAG = "safety";

#define DEBOUNCE_TICKS 3   /* 3 lectures x 10 ms = 30 ms (cible BF10 : < 100 ms) */

static void relay_set(bool motor_powered)
{
    /* Securite positive : relais ouvert = moteur coupe. RELAY_ON_LEVEL depend du module. */
    gpio_set_level(PIN_RELAY, motor_powered ? RELAY_ON_LEVEL : !RELAY_ON_LEVEL);
}

static void safety_gpio_init(void)
{
    gpio_config_t out = {
        .pin_bit_mask = 1ULL << PIN_RELAY,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&out));
    relay_set(false);

    gpio_config_t in = {
        .pin_bit_mask = (1ULL << PIN_ESTOP) | (1ULL << PIN_ACK_BUTTON),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&in));
}

void safety_task(void *arg)
{
    safety_gpio_init();
    ESP_LOGI(TAG, "demarree (coeur %d, priorite %d)", xPortGetCoreID(), uxTaskPriorityGet(NULL));

    int estop_count = 0, ack_count = 0;
    TickType_t last = xTaskGetTickCount();

    while (1) {
        bool estop_pressed = gpio_get_level(PIN_ESTOP) == 0;
        bool ack_pressed   = gpio_get_level(PIN_ACK_BUTTON) == 0;

        estop_count = estop_pressed ? estop_count + 1 : 0;
        ack_count   = ack_pressed   ? ack_count + 1   : 0;

        if (estop_count == DEBOUNCE_TICKS) {
            relay_set(false);  /* couper d'abord, journaliser ensuite */
            app_state_request(STATE_ALARME, "arret d'urgence");
        }
        if (ack_count == DEBOUNCE_TICKS && !estop_pressed) {
            app_state_acknowledge();
        }

        machine_state_t s = app_state_get();
        relay_set(s == STATE_NORMAL || s == STATE_DEGRADE);

        vTaskDelayUntil(&last, pdMS_TO_TICKS(SAFETY_TASK_MS));
    }
}
