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
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_ssd1306.h"

#include "config.h"
#include "app_state.h"
#include "shared.h"
#include "tasks.h"

static const char *TAG = "display";

/* ===== TEST TEMPORAIRE OLED (7 dec.) : a supprimer avant le lot 7 ===== */
#define OLED_W  128
#define OLED_H  64

static void oled_test(void)
{
    /* Couche 1 : « panel IO » = comment parler a l'ecran sur le bus I2C */
    esp_lcd_panel_io_handle_t io = NULL;
    const esp_lcd_panel_io_i2c_config_t io_cfg = {
        .dev_addr = I2C_ADDR_OLED,
        .scl_speed_hz = I2C_FREQ_HZ,
        .control_phase_bytes = 1,   /* valeurs imposees par la datasheet SSD1306 */
        .dc_bit_offset = 6,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    if (esp_lcd_new_panel_io_i2c(g_i2c_bus, &io_cfg, &io) != ESP_OK) {
        ESP_LOGE(TAG, "OLED : panel IO impossible");
        return;
    }

    /* Couche 2 : « panel » = le pilote du controleur SSD1306 */
    esp_lcd_panel_handle_t panel = NULL;
    esp_lcd_panel_ssd1306_config_t ssd_cfg = { .height = OLED_H };
    const esp_lcd_panel_dev_config_t panel_cfg = {
        .bits_per_pixel = 1,        /* 1 bit par pixel : allume ou eteint */
        .reset_gpio_num = -1,       /* pas de broche RESET cablee */
        .vendor_config = &ssd_cfg,
    };
    if (esp_lcd_new_panel_ssd1306(io, &panel_cfg, &panel) != ESP_OK ||
        esp_lcd_panel_reset(panel) != ESP_OK ||
        esp_lcd_panel_init(panel) != ESP_OK ||
        esp_lcd_panel_disp_on_off(panel, true) != ESP_OK) {
        ESP_LOGE(TAG, "OLED : initialisation impossible");
        return;
    }

    /* 128 x 64 pixels, 1 bit par pixel = 1024 octets. 0xAA = 10101010 :
     * dans chaque colonne de 8 pixels, un sur deux est allume -> fines rayures horizontales. */
    static uint8_t img[OLED_W * OLED_H / 8];
    memset(img, 0xAA, sizeof(img));
    if (esp_lcd_panel_draw_bitmap(panel, 0, 0, OLED_W, OLED_H, img) == ESP_OK) {
        ESP_LOGI(TAG, "OLED : motif affiche (rayures horizontales)");
    }
}
/* ===== FIN DU TEST TEMPORAIRE OLED ===== */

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
    oled_test();   /* TEST TEMPORAIRE OLED : a supprimer */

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
