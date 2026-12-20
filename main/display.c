/*
 * display_task : interface operateur locale (fiche, BF9 et section 5.3).
 * Coeur 0, priorite 5, periode 200 ms.
 *
 * LED et buzzer selon l'etat de la machine :
 *   ARRET   : rouge clignotante     NORMAL : verte
 *   DEGRADE : orange                ALARME : rouge fixe + bips saccades (buzzer_task)
 *
 * Ecran OLED SSD1306 128 x 64 (I2C 0x3C), 8 lignes de 21 caracteres, rafraichi toutes
 * les 600 ms : etat, vitesse, consigne, commande, tension/courant, temperature.
 * A ajouter : classe IA et indice de sante (lot 5), etat reseau (lot 3).
 *
 * Partage du bus I2C : l'image complete (1024 octets) prend ~23 ms a 400 kHz, plus
 * que la periode de sensor_task (20 ms). On l'envoie donc ligne par ligne (128 octets,
 * ~3 ms chacune) : entre deux lignes, sensor_task (priorite 20) reprend le bus.
 */
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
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
#include "ai.h"
#include "ei_bridge.h"
#include "shared.h"
#include "tasks.h"
#include "font5x7.h"

static const char *TAG = "display";

/* ===== Ecran OLED ===== */
#define OLED_W      128
#define OLED_H      64
#define OLED_LINES  (OLED_H / 8)     /* 8 lignes de texte (une par « page » de 8 pixels) */
#define OLED_COLS   (OLED_W / 6)     /* 21 caracteres de 6 pixels (5 + 1 d'espace) */
#define OLED_EVERY  3                /* rafraichir 1 fois sur 3 : 600 ms */

static esp_lcd_panel_handle_t s_panel;
static uint8_t s_fb[OLED_LINES][OLED_W];   /* image de l'ecran : 1 octet = 8 pixels verticaux */

static bool oled_init(void)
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
        return false;
    }

    /* Couche 2 : « panel » = le pilote du controleur SSD1306 */
    esp_lcd_panel_ssd1306_config_t ssd_cfg = { .height = OLED_H };
    const esp_lcd_panel_dev_config_t panel_cfg = {
        .bits_per_pixel = 1,        /* 1 bit par pixel : allume ou eteint */
        .reset_gpio_num = -1,       /* pas de broche RESET cablee */
        .vendor_config = &ssd_cfg,
    };
    if (esp_lcd_new_panel_ssd1306(io, &panel_cfg, &s_panel) != ESP_OK ||
        esp_lcd_panel_reset(s_panel) != ESP_OK ||
        esp_lcd_panel_init(s_panel) != ESP_OK ||
        esp_lcd_panel_disp_on_off(s_panel, true) != ESP_OK) {
        ESP_LOGE(TAG, "OLED : initialisation impossible");
        s_panel = NULL;
        return false;
    }
    ESP_LOGI(TAG, "OLED : pret (%d lignes de %d caracteres)", OLED_LINES, OLED_COLS);
    return true;
}

/* Ecrit un texte sur une ligne (0-7), complete par des espaces. invert : fond allume. */
static void oled_line(int line, bool invert, const char *fmt, ...)
{
    char txt[OLED_COLS + 1];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(txt, sizeof(txt), fmt, ap);
    va_end(ap);

    uint8_t *row = s_fb[line];
    memset(row, 0, OLED_W);
    for (int i = 0; i < OLED_COLS && txt[i]; i++) {
        int c = toupper((unsigned char)txt[i]);
        if (c < FONT_FIRST || c > FONT_LAST) {
            c = '?';
        }
        memcpy(&row[i * 6], font5x7[c - FONT_FIRST], 5);
    }
    if (invert) {
        for (int x = 0; x < OLED_W; x++) {
            row[x] = ~row[x];
        }
    }
}

/* Une ligne occupe le bus I2C ~3 ms. g_i2c_mutex evite une INVERSION DE PRIORITE (T1.12, vue le
 * 20 dec.) : le verrou du pilote est un semaphore binaire, sans heritage. Quand ai_task
 * (priorite 10, meme coeur) interrompait display_task (5) au milieu d'une ligne, le bus restait
 * pris pendant ses ~27 ms de calcul et sensor_task (20) attendait. Avec un mutex, display_task
 * herite de la priorite 20 tant que sensor_task attend : elle finit sa ligne avant l'IA.
 * La pause apres chaque ligne laisse passer les capteurs. */
static void oled_flush(void)
{
    for (int p = 0; p < OLED_LINES; p++) {
        xSemaphoreTake(g_i2c_mutex, portMAX_DELAY);
        esp_lcd_panel_draw_bitmap(s_panel, 0, p * 8, OLED_W, p * 8 + 8, s_fb[p]);
        xSemaphoreGive(g_i2c_mutex);
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

static void oled_render(machine_state_t st)
{
    sensor_data_t d;
    bool ok = sensor_data_get(&d);

    /* ligne 0 : etat, en negatif en ALARME pour qu'il saute aux yeux */
    oled_line(0, st == STATE_ALARME, "MINI-USINE  %s", app_state_name(st));
    if (!ok) {
        oled_line(1, false, "CAPTEURS : ATTENTE");
        for (int l = 2; l < OLED_LINES; l++) oled_line(l, false, "");
        return;
    }
    oled_line(1, false, "VITESSE  %4.0f TR/MIN", d.rpm);
    oled_line(2, false, "CONSIGNE %4.0f TR/MIN", control_get_setpoint_rpm());
    oled_line(3, false, "MOTEUR   %4.0f %%", 100.0f * control_get_duty());
    oled_line(4, false, "%5.2f V  %5.0f MA", d.bus_v, d.current_ma);
    if (isnan(d.temp_c)) {
        oled_line(5, false, "TEMP --.-C  VENT %s", control_get_fan_on() ? "ON" : "OFF");
    } else {
        oled_line(5, false, "TEMP %4.1fC  VENT %s", d.temp_c, control_get_fan_on() ? "ON" : "OFF");
    }
    ai_health_t h;
    ai_features_t f;
    ai_get_health(&h);
    if (d.err) {
        oled_line(6, false, "ERREUR CAPTEUR 0X%X", (unsigned)d.err);
    } else if (h.valid && ai_get_features(&f)) {
        oled_line(6, false, "SANTE %3.0f  %s", h.hi, hm_label(f.cls));
    } else {
        oled_line(6, false, "SANTE ---");              /* arret ou demarrage */
    }
    static const char *const net_txt[] = { "HORS LIGNE", "WI-FI OK, MQTT --", "WI-FI + MQTT OK" };
    int ns = net_get_status();
    oled_line(7, false, "RESEAU %s", net_txt[ns >= 0 && ns <= 2 ? ns : 0]);
}

/* ===== Buzzer d'alarme : motif saccade =====
 * Un son continu se confond vite avec un bruit de fond et finit par ne plus etre entendu ;
 * un motif intermittent attire l'attention (principe des alarmes industrielles, ex. le
 * signal d'evacuation ISO 8201 en salves de trois). Ici : trois bips courts puis une pause.
 * Buzzer ACTIF (oscillateur integre) : il sonne le plus fort alimente en continu, donc on
 * le commande en tout-ou-rien, sans PWM. Tache a part : display_task (200 ms) est trop
 * lente pour des bips de 100 ms. Elle ne fait que lire l'etat, elle ne pilote rien. */
#define BIP_ON_MS     110
#define BIP_OFF_MS    70
#define BIP_COUNT     3
#define BIP_PAUSE_MS  420

/* Attend ms millisecondes par tranches de 10 ms ; false des que l'ALARME est finie
 * (le buzzer se tait aussitot apres l'acquittement). */
static bool bip_wait(int ms)
{
    for (int t = 0; t < ms; t += 10) {
        if (app_state_get() != STATE_ALARME) return false;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return true;
}

static void buzzer_task(void *arg)
{
    while (1) {
        gpio_set_level(PIN_BUZZER, 0);
        if (app_state_get() != STATE_ALARME) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        bool on = true;
        for (int i = 0; i < BIP_COUNT && on; i++) {
            gpio_set_level(PIN_BUZZER, 1);
            on = bip_wait(BIP_ON_MS);
            gpio_set_level(PIN_BUZZER, 0);
            on = on && bip_wait(BIP_OFF_MS);
        }
        if (on) bip_wait(BIP_PAUSE_MS);
    }
}

/* ===== LED ===== */
static void leds_set(int green, int orange, int red)
{
    gpio_set_level(PIN_LED_GREEN, green);
    gpio_set_level(PIN_LED_ORANGE, orange);
    gpio_set_level(PIN_LED_RED, red);
}

void display_task(void *arg)
{
    gpio_config_t out = {
        .pin_bit_mask = (1ULL << PIN_LED_GREEN) | (1ULL << PIN_LED_ORANGE) |
                        (1ULL << PIN_LED_RED) | (1ULL << PIN_BUZZER),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&out));
    leds_set(0, 0, 0);
    gpio_set_level(PIN_BUZZER, 0);
    if (xTaskCreatePinnedToCore(buzzer_task, "buzzer", 2048, NULL, 4, NULL,
                                DISPLAY_TASK_CORE) != pdPASS) {
        ESP_LOGE(TAG, "tache buzzer non creee : alarme muette");
    }
    ESP_LOGI(TAG, "demarree (coeur %d, priorite %d)", xPortGetCoreID(), uxTaskPriorityGet(NULL));
    bool oled_ok = oled_init();

    bool blink = false;
    uint32_t cycles = 0;
    TickType_t last = xTaskGetTickCount();

    while (1) {
        blink = !blink;
        machine_state_t st = app_state_get();
        switch (st) {
        case STATE_ARRET:   leds_set(0, 0, blink); break;
        case STATE_NORMAL: {
            /* Alerte de l'IA (indice < 70 depuis 10 s) : vert + orange clignotant (5.7) */
            ai_health_t h;
            ai_get_health(&h);
            leds_set(1, h.level != HEALTH_OK && blink, 0);
            break;
        }
        case STATE_DEGRADE: leds_set(0, 1, 0);     break;
        case STATE_ALARME:  leds_set(0, 0, 1);     break;   /* + bips : buzzer_task */
        }
        if (oled_ok && ++cycles % OLED_EVERY == 0) {
            oled_render(st);
            oled_flush();
        }
        vTaskDelayUntil(&last, pdMS_TO_TICKS(DISPLAY_TASK_MS));
    }
}
