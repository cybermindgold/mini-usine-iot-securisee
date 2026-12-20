/*
 * safety_task : securite fonctionnelle (fiche, sections 5.2 et BF10).
 * Priorite maximale, coeur 1, periode 10 ms. Ne depend ni du reseau ni de l'IA.
 *
 * Deja en place : arret d'urgence (GPIO 15), acquittement (GPIO 18), relais,
 *                 mesure du temps de reaction de l'arret d'urgence (T2.7),
 *                 defauts 2.5 (surintensite, moteur bloque, surchauffe, capteurs figes).
 * A ajouter     : perte reseau > 30 s (lot 3). (Pas de nFAULT : le module DRV8833 ne le sort pas.)
 */
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_task_wdt.h"

#include "config.h"
#include "app_state.h"
#include "shared.h"
#include "tasks.h"

static const char *TAG = "safety";

#define DEBOUNCE_TICKS 3   /* 3 lectures x 10 ms = 30 ms (cible BF10 : < 100 ms) */

static void relay_set(bool motor_powered)
{
    /* Securite positive : relais ouvert = moteur coupe. RELAY_ON_LEVEL depend du module. */
    gpio_set_level(PIN_RELAY, motor_powered ? RELAY_ON_LEVEL : !RELAY_ON_LEVEL);
}

/* T2.7 : temps de reaction de l'arret d'urgence.
 * Une interruption horodate le tout premier front descendant du bouton (l'appui) ;
 * la tache note l'heure ou elle coupe le relais. La difference = temps de reaction.
 * L'interruption ne fait QUE mesurer : la decision de couper reste dans la tache,
 * apres l'anti-rebond, pour qu'un parasite d'1 ms ne declenche pas d'alarme. */
static volatile int64_t s_estop_edge_us;   /* 0 = pas d'appui en cours */

static void IRAM_ATTR estop_isr(void *arg)
{
    if (s_estop_edge_us == 0) {
        s_estop_edge_us = esp_timer_get_time();
    }
}

static void safety_gpio_init(void)
{
    gpio_config_t out = {
        .pin_bit_mask = 1ULL << PIN_RELAY,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&out));
    relay_set(false);

    gpio_config_t in = {
        .pin_bit_mask = (1ULL << PIN_ESTOP) | (1ULL << PIN_ACK_BUTTON),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&in));

    esp_err_t err = gpio_install_isr_service(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {   /* deja installe par sensors */
        ESP_ERROR_CHECK(err);
    }
    ESP_ERROR_CHECK(gpio_set_intr_type(PIN_ESTOP, GPIO_INTR_NEGEDGE));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_ESTOP, estop_isr, NULL));
}

/* Etape 2.5 : defauts detectes a partir des mesures (appelee toutes les 10 ms).
 * Chaque defaut doit DURER un certain temps avant de declencher l'alarme : un pic
 * isole (appel de courant au demarrage, mesure ratee) ne doit pas arreter l'usine.
 * Les compteurs sont en nombre d'appels, donc en multiples de 10 ms. */
#define TICKS(ms) ((ms) / SAFETY_TASK_MS)

static void check_faults(machine_state_t st)
{
    static int over_i, stall, stale, ina_err, low_v;
    bool running = (st == STATE_NORMAL || st == STATE_DEGRADE);

    sensor_data_t d;
    bool ok = sensor_data_get(&d);

    /* Surchauffe : verifiee dans tous les etats (empeche aussi de redemarrer a chaud). */
    if (ok && !isnan(d.temp_c) && d.temp_c > OVERTEMP_C) {
        if (app_state_request(STATE_ALARME, "surchauffe moteur")) {
            ESP_LOGE(TAG, "defaut : %.1f C > %.0f C", d.temp_c, OVERTEMP_C);
        }
    }
    if (!running) {
        over_i = stall = stale = ina_err = low_v = 0;   /* moteur coupe : rien d'autre a surveiller */
        return;
    }

    /* Capteurs figes : sensor_task ne publie plus (tache bloquee, bus I2C coince...).
     * Sans mesures fraiches, on ne peut plus surveiller le moteur : on l'arrete. */
    int64_t age_ms = ok ? (esp_timer_get_time() - d.t_us) / 1000 : INT64_MAX;
    stale = (age_ms > SENSOR_STALE_MS) ? stale + 1 : 0;
    if (stale == 1) {   /* age deja > 100 ms : pas besoin d'attendre plus */
        app_state_request(STATE_ALARME, "mesures perimees");
        ESP_LOGE(TAG, "defaut : derniere mesure vieille de %lld ms", age_ms);
        return;
    }

    /* INA226 muet : sans lui, la surintensite n'est plus surveillee. */
    ina_err = (d.err & SENSOR_ERR_INA226) ? ina_err + 1 : 0;
    if (ina_err == TICKS(SENSOR_STALE_MS)) {
        app_state_request(STATE_ALARME, "INA226 ne repond plus");
        return;
    }

    /* Sous-tension : relais ferme mais (presque) pas de tension cote moteur.
     * Donne un diagnostic plus precis que « moteur bloque » quand les piles sont vides. */
    low_v = (d.bus_v < UNDERVOLT_V) ? low_v + 1 : 0;
    if (low_v == TICKS(UNDERVOLT_MS)) {
        app_state_request(STATE_ALARME, "tension moteur trop basse (piles ?)");
        ESP_LOGE(TAG, "defaut : %.2f V < %.1f V pendant %d ms", d.bus_v, UNDERVOLT_V, UNDERVOLT_MS);
        return;
    }

    /* Surintensite (lecture logicielle du courant, le fil ALERT n'est pas cable). */
    over_i = (fabsf(d.current_ma) > OVERCURRENT_MA) ? over_i + 1 : 0;
    if (over_i == TICKS(OVERCURRENT_MS)) {
        app_state_request(STATE_ALARME, "surintensite moteur");
        ESP_LOGE(TAG, "defaut : %.0f mA > %.0f mA pendant %d ms",
                 d.current_ma, OVERCURRENT_MA, OVERCURRENT_MS);
        return;
    }

    /* Moteur bloque OU capteur de vitesse en panne : on commande assez fort pour
     * tourner (hors zone morte), mais le HC-020K ne voit rien pendant 1 s.
     * Couvre aussi un pont DRV8833 en panne (commande envoyee, moteur immobile). */
    bool should_turn = fabsf(control_get_duty()) >= STALL_DUTY_MIN;
    stall = (should_turn && d.rpm < 1.0f) ? stall + 1 : 0;
    if (stall == TICKS(STALL_MS)) {
        app_state_request(STATE_ALARME, "moteur bloque ou capteur de vitesse en panne");
        ESP_LOGE(TAG, "defaut : commande %.0f %%, 0 tr/min, %.0f mA depuis %d ms",
                 100.0f * control_get_duty(), d.current_ma, STALL_MS);
    }
}

void safety_task(void *arg)
{
    safety_gpio_init();
    ESP_LOGI(TAG, "demarree (coeur %d, priorite %d)", xPortGetCoreID(), uxTaskPriorityGet(NULL));

    int estop_count = 0, ack_count = 0, release_count = 0;
    TickType_t last = xTaskGetTickCount();
    watchdog_join();

    while (1) {
        esp_task_wdt_reset();
        bool estop_pressed = gpio_get_level(PIN_ESTOP) == 0;
        bool ack_pressed   = gpio_get_level(PIN_ACK_BUTTON) == 0;

        estop_count   = estop_pressed ? estop_count + 1 : 0;
        ack_count     = ack_pressed   ? ack_count + 1   : 0;
        release_count = estop_pressed ? 0 : release_count + 1;

        if (estop_count == DEBOUNCE_TICKS) {
            relay_set(false);  /* couper d'abord, journaliser ensuite */
            int64_t cut_us = esp_timer_get_time();
            app_state_request(STATE_ALARME, "arret d'urgence");
            if (s_estop_edge_us != 0) {
                ESP_LOGW(TAG, "T2.7 : appui -> relais coupe en %.1f ms (objectif < 50 ms)",
                         (cut_us - s_estop_edge_us) / 1000.0);
            }
        }
        /* bouton relache depuis 30 ms : pret a mesurer le prochain appui
         * (les rebonds du relachement ne comptent pas) */
        if (release_count >= DEBOUNCE_TICKS) {
            s_estop_edge_us = 0;
        }
        if (ack_count == DEBOUNCE_TICKS) {
            if (estop_pressed) {
                /* on n'acquitte pas tant que la cause est encore la */
                ESP_LOGW(TAG, "acquittement refuse : arret d'urgence encore enfonce");
            } else if (!app_state_acknowledge()) {
                ESP_LOGI(TAG, "bouton acquittement appuye (pas d'alarme a acquitter)");
            }
        }

        check_faults(app_state_get());

        machine_state_t s = app_state_get();
        relay_set(s == STATE_NORMAL || s == STATE_DEGRADE);

        vTaskDelayUntil(&last, pdMS_TO_TICKS(SAFETY_TASK_MS));
    }
}
