#pragma once
/*
 * Regulateur PID discret, independant de la mini-usine (reutilisable).
 *
 *   e = consigne - mesure
 *   P : kp * e                      reagit a l'erreur actuelle
 *   I : somme de ki * e * dt        supprime l'erreur qui reste en regime etabli
 *   D : -kd * d(mesure)/dt          freine les depassements
 *
 * Anti-emballement (anti-windup) : l'integrale est bornee a [out_min, out_max].
 * Derivee sur la mesure (et non sur l'erreur) : pas d'a-coup quand la consigne change.
 *
 * Le type s'appelle pid_ctrl_t et non pid_t : pid_t existe deja en C (numero de
 * processus POSIX, <sys/types.h>) et le compilateur refuserait le doublon.
 */
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float kp, ki, kd;          /* gains */
    float out_min, out_max;    /* bornes de la sortie (et de l'integrale) */
    float integ;               /* terme integral accumule */
    float prev_meas;           /* mesure precedente, pour la derivee */
    bool  has_prev;            /* false au 1er appel : pas de derivee */
} pid_ctrl_t;

void  pid_init(pid_ctrl_t *p, float kp, float ki, float kd, float out_min, float out_max);
void  pid_reset(pid_ctrl_t *p);   /* vide l'integrale : a appeler a chaque (re)demarrage */
float pid_update(pid_ctrl_t *p, float setpoint, float meas, float dt);

#ifdef __cplusplus
}
#endif
