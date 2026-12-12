/*
 * safety_task : securite fonctionnelle (fiche, sections 5.2 et BF10).
 * Priorite maximale, coeur 1, periode 10 ms. Ne depend ni du reseau ni de l'IA.
 *
 * Deja en place : arret d'urgence (GPIO 15), acquittement (GPIO 18), relais,
 *                 mesure du temps de reaction de l'arret d'urgence (T2.7).
 * A ajouter     : surintensite INA226 (ALERT, GPIO 21), temperature > 60 C,
 *                 perte reseau > 30 s. (Pas de nFAULT : le module DRV8833 ne le sort pas.)
 */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "config.h"
#include "app_state.h"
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

void safety_task(void *arg)
{
    safety_gpio_init();
    ESP_LOGI(TAG, "demarree (coeur %d, priorite %d)", xPortGetCoreID(), uxTaskPriorityGet(NULL));

    int estop_count = 0, ack_count = 0, release_count = 0;
    TickType_t last = xTaskGetTickCount();

    while (1) {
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

        machine_state_t s = app_state_get();
        relay_set(s == STATE_NORMAL || s == STATE_DEGRADE);

        vTaskDelayUntil(&last, pdMS_TO_TICKS(SAFETY_TASK_MS));
    }
}
