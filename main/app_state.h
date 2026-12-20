#pragma once
/*
 * Machine a etats de la mini-usine (fiche de projet, section 5.3).
 *
 *   ARRET   : mise sous tension ou ordre d'arret. PWM = 0, relais ouvert.
 *   NORMAL  : vitesse = consigne, LED verte.
 *   DEGRADE : vitesse limitee a 50 %, commandes distantes refusees, LED orange.
 *   ALARME  : moteur arrete, relais ouvert, buzzer, LED rouge.
 *             Verrouille jusqu'a l'acquittement local (bouton).
 */
#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

typedef enum {
    STATE_ARRET = 0,
    STATE_NORMAL,
    STATE_DEGRADE,
    STATE_ALARME,
} machine_state_t;

void            app_state_init(void);
machine_state_t app_state_get(void);
const char     *app_state_name(machine_state_t s);

/* Demande un changement d'etat. Refuse de quitter ALARME : seul
 * app_state_acknowledge() le peut. Renvoie true si l'etat a change. */
bool app_state_request(machine_state_t target, const char *reason);

/* Comme app_state_request, mais seulement si l'etat actuel vaut from (comparer puis
 * changer d'un bloc). Pour l'IA : NORMAL -> DEGRADE uniquement ; si la machine vient
 * d'etre arretee, elle ne doit surtout pas repasser en DEGRADE (moteur autorise). */
bool app_state_request_if(machine_state_t from, machine_state_t target, const char *reason);

/* Acquittement local : ALARME -> ARRET. Renvoie true si l'alarme est levee. */
bool app_state_acknowledge(void);

/* Journal des changements d'etat (lot 3) : chaque transition est deposee dans une file,
 * que net_task vide pour publier sur MQTT. Une file plutot qu'une lecture periodique :
 * deux transitions rapprochees (ARRET -> NORMAL -> ALARME en 50 ms) ne sont pas perdues. */
typedef struct {
    machine_state_t from, to;
    const char     *reason;    /* toujours une chaine constante (litterale) */
    int64_t         t_us;      /* esp_timer_get_time() au moment du changement */
} state_event_t;

QueueHandle_t app_state_events(void);
