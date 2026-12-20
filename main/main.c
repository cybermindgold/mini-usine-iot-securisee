/*
 * Mini-usine connectee : maintenance predictive, IA embarquee et cybersecurite.
 * Noeud A (ESP32-S3-N16R8), ESP-IDF + FreeRTOS.
 *
 * app_main initialise l'etat de la machine puis lance les six taches.
 * La machine demarre a l'ARRET (fiche, section 5.3).
 */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_psram.h"

#include "config.h"
#include "app_state.h"
#include "shared.h"
#include "tasks.h"

static const char *TAG = "main";

static void start_task(TaskFunction_t fn, const char *name, uint32_t stack,
                       UBaseType_t prio, BaseType_t core)
{
    BaseType_t ok = xTaskCreatePinnedToCore(fn, name, stack, NULL, prio, NULL, core);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "impossible de creer la tache %s", name);
        abort();
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "Mini-usine connectee - noeud A");
    ESP_LOGI(TAG, "PSRAM : %u Ko, RAM interne libre : %u Ko",
             (unsigned)(esp_psram_get_size() / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));

    app_state_init();

    /* Bus I2C partage : cree avant les taches qui l'utilisent.
     * ESP_ERROR_CHECK est permis ici (initialisation), jamais dans une boucle. */
    ESP_ERROR_CHECK(shared_init());
    control_cmd_init();   /* file des commandes reseau -> control_task */

    /* La tache de securite part en premier : elle ouvre le relais. */
    start_task(safety_task,  "safety",  SAFETY_TASK_STACK,  SAFETY_TASK_PRIO,  SAFETY_TASK_CORE);
    start_task(sensor_task,  "sensor",  SENSOR_TASK_STACK,  SENSOR_TASK_PRIO,  SENSOR_TASK_CORE);
    start_task(control_task, "control", CONTROL_TASK_STACK, CONTROL_TASK_PRIO, CONTROL_TASK_CORE);
    start_task(ai_task,      "ai",      AI_TASK_STACK,      AI_TASK_PRIO,      AI_TASK_CORE);
    start_task(net_task,     "net",     NET_TASK_STACK,     NET_TASK_PRIO,     NET_TASK_CORE);
    start_task(display_task, "display", DISPLAY_TASK_STACK, DISPLAY_TASK_PRIO, DISPLAY_TASK_CORE);
    start_task(collect_task, "collect", COLLECT_TASK_STACK, COLLECT_TASK_PRIO, COLLECT_TASK_CORE);

    start_task(perf_task,    "perf",    4096, 1, 0);

    ESP_LOGI(TAG, "8 taches lancees (dont collect, inactive par defaut)");
}
