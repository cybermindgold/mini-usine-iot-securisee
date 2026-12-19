#pragma once
#include <stdbool.h>
/*
 * Les six taches FreeRTOS du noeud A (fiche de projet, section 5.2).
 * Chaque tache vit dans son propre fichier .c.
 */

void safety_task(void *arg);   /* safety.c  : arret d'urgence, coupures      */
void sensor_task(void *arg);   /* sensors.c : MPU6050, INA226, DS18B20        */
void control_task(void *arg);  /* control.c : encodeur, PID, PWM moteur       */
void ai_task(void *arg);       /* ai.c      : FFT, TinyML, indice de sante    */
void net_task(void *arg);      /* net.c     : Wi-Fi, MQTT/TLS, commandes      */
void display_task(void *arg);  /* display.c : OLED, LED, buzzer               */
void collect_task(void *arg);  /* collect.c : mode collecte serie (lot 5.2)   */

/* Valeurs publiees par control.c pour l'affichage (lecture seule ailleurs). */
float control_get_setpoint_rpm(void);   /* consigne de vitesse, 0 = arret */
float control_get_duty(void);           /* commande moteur appliquee, -1 a +1 */
bool  control_get_fan_on(void);

/* Commandes recues du reseau (lot 3, etape 3.7). net_task les depose dans une file ;
 * control_task les applique. net_task ne touche JAMAIS au moteur ni au relais. */
typedef enum { CMD_START, CMD_STOP, CMD_SETPOINT } ctrl_cmd_type_t;
typedef struct {
    ctrl_cmd_type_t type;
    float           value;    /* consigne en tr/min (CMD_SETPOINT seulement) */
} ctrl_cmd_t;

void control_cmd_init(void);                  /* cree la file ; app_main, avant les taches */
bool control_post_cmd(const ctrl_cmd_t *c);   /* false si la file est pleine */

/* Etat du reseau pour l'affichage : 0 hors ligne, 1 Wi-Fi seul, 2 Wi-Fi + MQTT. */
int net_get_status(void);
