/*
 * net_task : communication (fiche, BF6, BF7 et section 7).
 * Coeur 0, priorite 8, evenementielle.
 *
 * A ajouter : Wi-Fi, MQTT sur TLS avec mTLS (port 8883), publication sur
 *             usine/m1/telemetry et usine/m1/event, reception de
 *             usine/m1/cmd avec verification HMAC-SHA256 et compteur
 *             anti-rejeu persiste en NVS.
 */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "config.h"
#include "tasks.h"

static const char *TAG = "net";

void net_task(void *arg)
{
    ESP_LOGI(TAG, "demarree (coeur %d, priorite %d) - reseau pas encore configure",
             xPortGetCoreID(), uxTaskPriorityGet(NULL));

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
