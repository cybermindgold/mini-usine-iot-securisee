/*
 * ai_task : IA embarquee (fiche, BF3, BF4 et section 6).
 * Coeur 0, priorite 10, periode 500 ms.
 *
 * A ajouter : fenetre de 1 s (1024 echantillons x 3 axes, 50 % de
 *             recouvrement), caracteristiques temporelles et FFT (esp-dsp),
 *             inference TinyML int8 (esp-tflite-micro ou Edge Impulse),
 *             indice de sante lisse et tendance.
 */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "config.h"
#include "tasks.h"

static const char *TAG = "ai";

void ai_task(void *arg)
{
    ESP_LOGI(TAG, "demarree (coeur %d, priorite %d) - modele pas encore charge",
             xPortGetCoreID(), uxTaskPriorityGet(NULL));

    TickType_t last = xTaskGetTickCount();
    while (1) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(AI_TASK_MS));
    }
}
