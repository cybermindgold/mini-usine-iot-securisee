/*
 * display_task : interface operateur locale (fiche, BF9 et section 5.3).
 * Coeur 0, priorite 5, periode 200 ms.
 *
 * Deja en place : 3 LED et buzzer selon l'etat de la machine.
 *   ARRET   : rouge clignotante     NORMAL : verte
 *   DEGRADE : orange                ALARME : rouge fixe + buzzer
 * A ajouter     : ecran OLED SSD1306 (I2C 0x3C) : etat, vitesse, classe IA,
 *                 indice de sante, etat reseau.
 */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"

#include "config.h"
#include "app_state.h"
#include "tasks.h"

static const char *TAG = "display";

static void leds_set(int green, int orange, int red, int buzzer)
{
    gpio_set_level(PIN_LED_GREEN, green);
    gpio_set_level(PIN_LED_ORANGE, orange);
    gpio_set_level(PIN_LED_RED, red);
    gpio_set_level(PIN_BUZZER, buzzer);
}

void display_task(void *arg)
{
    gpio_config_t out = {
        .pin_bit_mask = (1ULL << PIN_LED_GREEN) | (1ULL << PIN_LED_ORANGE) |
                        (1ULL << PIN_LED_RED) | (1ULL << PIN_BUZZER),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&out));
    leds_set(0, 0, 0, 0);
    ESP_LOGI(TAG, "demarree (coeur %d, priorite %d)", xPortGetCoreID(), uxTaskPriorityGet(NULL));

    bool blink = false;
    TickType_t last = xTaskGetTickCount();

    while (1) {
        blink = !blink;
        switch (app_state_get()) {
        case STATE_ARRET:   leds_set(0, 0, blink, 0); break;
        case STATE_NORMAL:  leds_set(1, 0, 0, 0);     break;
        case STATE_DEGRADE: leds_set(0, 1, 0, 0);     break;
        case STATE_ALARME:  leds_set(0, 0, 1, 1);     break;
        }
        vTaskDelayUntil(&last, pdMS_TO_TICKS(DISPLAY_TASK_MS));
    }
}
