/*
 * perf_task : charge du processeur (lot 7, etape 7.3, test T7.2) et chien de garde (2.6).
 * Coeur 0, priorite 1 : ne s'execute que s'il n'y a rien d'autre a faire.
 *
 * FreeRTOS compte le temps passe dans chaque tache. Toutes les 10 s, on compare deux
 * releves : charge d'un coeur = 100 % - part de sa tache IDLE.
 */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_task_wdt.h"

#include "tasks.h"

static const char *TAG = "perf";

#define PERF_MS   10000
#define PERF_MAX  32

void watchdog_join(void)
{
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));
}

void perf_task(void *arg)
{
    static TaskStatus_t a[PERF_MAX], b[PERF_MAX];
    configRUN_TIME_COUNTER_TYPE ta = 0, tb = 0;
    UBaseType_t na = uxTaskGetSystemState(a, PERF_MAX, &ta);

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(PERF_MS));
        UBaseType_t nb = uxTaskGetSystemState(b, PERF_MAX, &tb);
        float total = (float)(tb - ta);
        if (na == 0 || nb == 0 || total <= 0) {
            ESP_LOGW(TAG, "plus de %d taches : releve impossible", PERF_MAX);
            return vTaskDelete(NULL);
        }
        float idle[2] = { 0 };
        char line[240];
        int len = 0;
        line[0] = '\0';
        for (UBaseType_t i = 0; i < nb; i++) {
            for (UBaseType_t j = 0; j < na; j++) {
                if (a[j].xHandle != b[i].xHandle) continue;
                float pct = 100.0f * (float)(b[i].ulRunTimeCounter - a[j].ulRunTimeCounter) / total;
                for (int c = 0; c < 2; c++) {
                    if (b[i].xHandle == xTaskGetIdleTaskHandleForCore(c)) idle[c] = pct;
                }
                if (pct >= 0.5f && strncmp(b[i].pcTaskName, "IDLE", 4) != 0 &&
                    len < (int)sizeof(line) - 32) {
                    len += snprintf(line + len, sizeof(line) - len, " %s %.1f", b[i].pcTaskName, pct);
                }
                break;
            }
        }
        ESP_LOGI(TAG, "T7.2 : coeur 0 %.1f %% | coeur 1 %.1f %% |%s",
                 100.0f - idle[0], 100.0f - idle[1], line);
        sensors_report();
        memcpy(a, b, sizeof(a));
        na = nb;
        ta = tb;
    }
}
