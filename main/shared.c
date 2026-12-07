/*
 * Ressources partagees : bus I2C, mutex et boite aux lettres des mesures (voir shared.h).
 */
#include "esp_log.h"

#include "config.h"
#include "shared.h"

static const char *TAG = "shared";

i2c_master_bus_handle_t g_i2c_bus   = NULL;
SemaphoreHandle_t       g_i2c_mutex = NULL;
QueueHandle_t           g_sensor_mbox = NULL;

void sensor_data_publish(const sensor_data_t *d)
{
    xQueueOverwrite(g_sensor_mbox, d);          /* ne bloque jamais : ecrase l'ancienne */
}

bool sensor_data_get(sensor_data_t *out)
{
    return xQueuePeek(g_sensor_mbox, out, 0) == pdTRUE;   /* 0 = ne pas attendre */
}

esp_err_t shared_init(void)
{
    const i2c_master_bus_config_t cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        /* Rappels internes (~45 kOhm) en secours : les modules ont normalement
         * leurs propres resistances de rappel de 4,7 a 10 kOhm. */
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&cfg, &g_i2c_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "bus I2C : %s", esp_err_to_name(err));
        return err;
    }

    g_i2c_mutex = xSemaphoreCreateMutex();
    if (g_i2c_mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }

    g_sensor_mbox = xQueueCreate(1, sizeof(sensor_data_t));   /* taille 1 = boite aux lettres */
    if (g_sensor_mbox == NULL) {
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "bus I2C pret (SDA=GPIO%d, SCL=GPIO%d)", PIN_I2C_SDA, PIN_I2C_SCL);
    return ESP_OK;
}

int i2c_scan(uint8_t *found, int max)
{
    int n = 0;
    xSemaphoreTake(g_i2c_mutex, portMAX_DELAY);
    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
        if (i2c_master_probe(g_i2c_bus, addr, 50) == ESP_OK && n < max) {
            found[n++] = addr;
        }
    }
    xSemaphoreGive(g_i2c_mutex);
    return n;
}
