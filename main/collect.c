/*
 * collect_task : mode collecte des donnees d'entrainement (lot 5, etape 5.2).
 * Coeur 0, priorite 4. Inactive par defaut.
 *
 * Le PC (pc/collect/collect.py) envoie « collect 1 » sur le port serie : on transmet alors
 * TOUS les echantillons a 500 Hz, sans trou, jusqu'a « collect 0 ».
 *
 * Pourquoi le port serie et pas MQTT : 500 echantillons/s passeraient par TLS et le broker
 * pour rien ; la liaison USB est directe, sans perte, et ne charge pas le Wi-Fi.
 * Securite : le port USB suppose un acces physique a la carte, qui permet deja de la
 * reflasher ; ce mode n'ouvre donc aucune porte supplementaire, et il ne pilote rien
 * (il ne fait que lire).
 *
 * Debit : a 115 200 bauds (11,5 Ko/s) des lignes CSV par echantillon (~35 octets x 500/s =
 * 17,5 Ko/s) ne passeraient pas. On envoie donc un paquet par cycle de 20 ms (~10
 * echantillons) en hexadecimal : ~150 octets / 20 ms = 7,5 Ko/s. Pas de changement de
 * vitesse du port, le moniteur habituel reste utilisable.
 *
 * Format d'une ligne :  V,<numero du 1er echantillon>,<n>,<mA>,<tr/min>,<hex>,<cs>
 *   hex : n x 6 octets (X, Y, Z en int16 poids fort d'abord, 16384 = 1 g)
 *   cs  : somme des octets modulo 256, en hexadecimal : detecte une ligne abimee
 * Le PC verifie la somme et la continuite des numeros : une perte se voit.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "esp_log.h"

#include "config.h"
#include "shared.h"
#include "tasks.h"

static const char *TAG = "collect";

#define COLLECT_UART      CONFIG_ESP_CONSOLE_UART_NUM
#define COLLECT_PERIOD_MS 20
#define COLLECT_MAX_N     32          /* echantillons par ligne au maximum (rattrapage) */

static volatile bool s_on;            /* collecte en cours (ecrit ici, lu par ai_task) */

bool collect_active(void)
{
    return s_on;
}

/* Lit les octets recus sans attendre ; renvoie true quand une ligne complete est prete. */
static bool read_line(char *line, size_t len)
{
    static char buf[32];
    static size_t pos;
    uint8_t c;
    while (uart_read_bytes(COLLECT_UART, &c, 1, 0) == 1) {
        if (c == '\r') continue;
        if (c == '\n') {
            buf[pos] = '\0';
            strncpy(line, buf, len - 1);
            line[len - 1] = '\0';
            pos = 0;
            return true;
        }
        if (pos < sizeof(buf) - 1) buf[pos++] = (char)c;
    }
    return false;
}

void collect_task(void *arg)
{
    /* Pilote UART en reception seulement (tampon d'emission 0) : les ESP_LOG et printf
     * continuent d'ecrire directement, comme avant. */
    esp_err_t err = uart_driver_install(COLLECT_UART, 256, 0, 0, NULL, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "pilote UART : %s, mode collecte indisponible", esp_err_to_name(err));
        vTaskDelete(NULL);
    }
    ESP_LOGI(TAG, "pret : envoyer « collect 1 » sur le port serie (pc/collect/collect.py)");

    bool on = false;
    uint32_t next = 0, lost = 0;
    static vib_sample_t s[COLLECT_MAX_N];
    static char out[24 + 32 + COLLECT_MAX_N * 12 + 8];
    TickType_t last = xTaskGetTickCount();

    while (1) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(COLLECT_PERIOD_MS));

        char cmd[32];
        if (read_line(cmd, sizeof(cmd))) {
            if (strcmp(cmd, "collect 1") == 0 && !on) {
                on = s_on = true;
                next = vib_ring_total();
                lost = 0;
                esp_log_level_set("*", ESP_LOG_WARN);   /* moins de texte melange aux donnees */
                printf("#COLLECT ON %d Hz\n", VIB_RATE_HZ);
            } else if (strcmp(cmd, "collect 0") == 0 && on) {
                on = s_on = false;
                printf("#COLLECT OFF perdus=%lu\n", (unsigned long)lost);
                esp_log_level_set("*", ESP_LOG_INFO);
            } else if (strncmp(cmd, "servo ", 6) == 0) {
                /* Reglage de la barriere (« servo 90 », « servo off ») : machine a l'arret */
                if (strcmp(cmd + 6, "off") == 0) {
                    control_servo_off();
                } else {
                    control_servo_set((float)atof(cmd + 6));
                }
            }
        }
        if (!on) continue;

        int n = vib_ring_read(next, s, COLLECT_MAX_N);
        if (n < 0) {                                   /* trop de retard : on saute */
            uint32_t t = vib_ring_total();
            lost += t - next;
            next = t;
            printf("#LOST %lu\n", (unsigned long)lost);
            continue;
        }
        if (n == 0) continue;

        sensor_data_t d = { 0 };
        sensor_data_get(&d);
        int len = snprintf(out, sizeof(out), "V,%lu,%d,%.1f,%.1f,",
                           (unsigned long)next, n, d.current_ma, d.rpm);
        uint8_t cs = 0;
        for (int i = 0; i < n; i++) {
            const int16_t v[3] = { s[i].x, s[i].y, s[i].z };
            for (int a = 0; a < 3; a++) {
                uint8_t hi = (uint8_t)((uint16_t)v[a] >> 8), lo = (uint8_t)v[a];
                cs += hi + lo;
                len += snprintf(out + len, sizeof(out) - len, "%02X%02X", hi, lo);
            }
        }
        snprintf(out + len, sizeof(out) - len, ",%02X\n", cs);
        fputs(out, stdout);
        next += n;
    }
}
