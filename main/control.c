/*
 * control_task : regulation de vitesse du convoyeur (fiche, BF1 et section 5.4).
 * Coeur 1, priorite 18, periode 50 ms.
 *
 * A ajouter : lecture de l'encodeur HC-020K (GPIO 11, PCNT ou interruption),
 *             PID avec anti-windup, PWM LEDC 20 kHz sur le DRV8833
 *             (GPIO 4 / 5), rampe d'acceleration, limite a 50 % en DEGRADE.
 */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "config.h"
#include "app_state.h"
#include "tasks.h"

static const char *TAG = "control";

void control_task(void *arg)
{
    ESP_LOGI(TAG, "demarree (coeur %d, priorite %d)", xPortGetCoreID(), uxTaskPriorityGet(NULL));

    uint32_t cycles = 0;
    TickType_t last = xTaskGetTickCount();

    while (1) {
        cycles++;
        if (cycles % (2000 / CONTROL_TASK_MS) == 0) {
            ESP_LOGI(TAG, "cycle %lu, etat %s (moteur pas encore pilote)",
                     (unsigned long)cycles, app_state_name(app_state_get()));
        }
        vTaskDelayUntil(&last, pdMS_TO_TICKS(CONTROL_TASK_MS));
    }
}
