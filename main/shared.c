/*
 * Ressources partagees : bus I2C, mutex et boite aux lettres des mesures (voir shared.h).
 */
#include "esp_log.h"
#include "esp_heap_caps.h"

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

/* ---- Tampon circulaire des vibrations ----
 * s_vib_total ne fait que croitre : l'echantillon numero k est en s_vib[k % VIB_RING_LEN].
 * L'ecrivain range d'abord les echantillons, PUIS avance s_vib_total (sous verrou) :
 * le lecteur ne voit jamais un numero dont la donnee n'est pas encore ecrite.
 * Le lecteur copie sans verrou : l'ecrivain ne pourrait l'ecraser qu'apres avoir ajoute
 * VIB_RING_LEN - n (> 3500) echantillons pendant la copie, soit 7 s. */
static vib_sample_t *s_vib;
static volatile uint32_t s_vib_total;
static portMUX_TYPE s_vib_mux = portMUX_INITIALIZER_UNLOCKED;

void vib_ring_push(const vib_sample_t *s, int n)
{
    if (s_vib == NULL) return;
    uint32_t w = s_vib_total;
    for (int i = 0; i < n; i++) {
        s_vib[(w + i) % VIB_RING_LEN] = s[i];
    }
    portENTER_CRITICAL(&s_vib_mux);
    s_vib_total = w + n;
    portEXIT_CRITICAL(&s_vib_mux);
}

uint32_t vib_ring_total(void)
{
    portENTER_CRITICAL(&s_vib_mux);
    uint32_t t = s_vib_total;
    portEXIT_CRITICAL(&s_vib_mux);
    return t;
}

int vib_ring_latest(vib_sample_t *out, int n, uint32_t *end)
{
    uint32_t t = vib_ring_total();
    if (s_vib == NULL || n > VIB_RING_LEN || t < (uint32_t)n) return 0;
    for (int i = 0; i < n; i++) {
        out[i] = s_vib[(t - n + i) % VIB_RING_LEN];
    }
    if (end) *end = t;
    return n;
}

int vib_ring_read(uint32_t from, vib_sample_t *out, int n)
{
    uint32_t t = vib_ring_total();
    if (s_vib == NULL) return 0;
    if (t - from > VIB_RING_LEN - 64) return -1;     /* marge : l'ecrivain avance pendant la copie */
    int avail = (int)(t - from);
    if (avail < n) n = avail;
    for (int i = 0; i < n; i++) {
        out[i] = s_vib[(from + i) % VIB_RING_LEN];
    }
    return n;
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

    /* PSRAM : 24 Ko qu'on ne prend pas a la RAM interne, reservee a TLS et aux piles */
    s_vib = heap_caps_calloc(VIB_RING_LEN, sizeof(vib_sample_t), MALLOC_CAP_SPIRAM);
    if (s_vib == NULL) {
        ESP_LOGE(TAG, "tampon vibrations : PSRAM indisponible");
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
