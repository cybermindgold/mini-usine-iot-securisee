/*
 * sensor_task : acquisition des capteurs (fiche, BF2 et section 5.2).
 * Coeur 1, priorite 20, periode 20 ms.
 *
 * A ajouter : MPU6050 en I2C (FIFO, 20 echantillons par lecture, tampon
 *             circulaire de 1024 echantillons), INA226 (courant, tension),
 *             DS18B20 (temperature, 1-Wire). Mutex sur le bus I2C partage.
 */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "config.h"
#include "tasks.h"

static const char *TAG = "sensors";

void sensor_task(void *arg)
{
    ESP_LOGI(TAG, "demarree (coeur %d, priorite %d)", xPortGetCoreID(), uxTaskPriorityGet(NULL));

    uint32_t cycles = 0;
    TickType_t last = xTaskGetTickCount();

    while (1) {
        cycles++;
        if (cycles % (2000 / SENSOR_TASK_MS) == 0) {
            ESP_LOGI(TAG, "cycle %lu (capteurs pas encore branches)", (unsigned long)cycles);
        }
        vTaskDelayUntil(&last, pdMS_TO_TICKS(SENSOR_TASK_MS));
    }
}
