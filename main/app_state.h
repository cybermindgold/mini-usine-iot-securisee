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

/* Acquittement local : ALARME -> ARRET. Renvoie true si l'alarme est levee. */
bool app_state_acknowledge(void);
