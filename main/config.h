#pragma once
/*
 * Configuration materielle et temps reel de la mini-usine.
 * Plan de cablage : fiche de projet, section 4.3.
 * Decoupage en taches : fiche de projet, section 5.2.
 *
 * Broches a NE PAS utiliser sur l'ESP32-S3 N16R8 :
 *   GPIO 26 a 37 (flash + PSRAM octale), GPIO 0, 3, 45, 46 (strapping),
 *   GPIO 19 / 20 (USB natif).
 */
#include "driver/gpio.h"

/* ---- Bus I2C : MPU6050 (0x68), INA226 (0x40), OLED SSD1306 (0x3C) ---- */
#define PIN_I2C_SDA        GPIO_NUM_8
#define PIN_I2C_SCL        GPIO_NUM_9
#define I2C_FREQ_HZ        400000
#define I2C_ADDR_MPU6050   0x68
#define I2C_ADDR_INA226    0x40
#define I2C_ADDR_OLED      0x3C

/* ---- Capteurs ---- */
#define PIN_ONEWIRE        GPIO_NUM_10   /* DS18B20, pull-up 4,7 kOhm vers 3,3 V */
#define PIN_ENCODER        GPIO_NUM_11   /* HC-020K sur l'axe du rouleau, alimente en 3,3 V */
#define ENCODER_SLOTS      20            /* fentes du disque = impulsions par tour */
#define ROLLER_DIAMETER_MM 0.0f          /* A MESURER : 0 = vitesse du tapis non calculee */
#define PIN_INA_ALERT      GPIO_NUM_21   /* INA226 ALERT : NON CABLE (choix du 12 dec.) ;
                                            surintensite detectee par lecture du courant */

/* ---- Moteur (DRV8833) ---- */
#define PIN_MOTOR_A        GPIO_NUM_4    /* AIN1, PWM 20 kHz */
#define PIN_MOTOR_B        GPIO_NUM_5    /* AIN2, PWM 20 kHz */
/* Pas de PIN_DRV_FAULT : le module DRV8833 (format TB6612) ne sort pas nFAULT.
 * Le defaut du pont est detecte indirectement (surintensite INA226, moteur bloque). */
#define MOTOR_PWM_FREQ_HZ  20000
#define MOTOR_TEST_STEPS   0             /* 1 = test 2.1 des paliers au demarrage, 0 = normal */
/* Zone morte mesuree en 2.1 : rien sous 70 %, demarrage entre 70 et 75 %, ~300 tr/min a 100 %.
 * Le PID sort un effort u de 0 a 1, converti en duty = MOTOR_DUTY_MIN + u * (1 - MOTOR_DUTY_MIN). */
#define MOTOR_DUTY_MIN     0.70f

/* ---- Regulation de vitesse (PID, etapes 2.3-2.4) ---- */
#define PID_TEST           0             /* 1 = echelons de consigne au demarrage (T2.5), 0 = normal */
#define SPEED_SETPOINT_RPM 180.0f        /* 60 % de la vitesse max (~300 tr/min) */
#define DEGRADE_MAX_RPM    150.0f        /* mode DEGRADE : 50 % de la vitesse max */
#define MAX_RPM            300.0f        /* vitesse max mesuree en 2.1 : consignes MQTT de 0 a MAX_RPM */
#define AUTO_START         0             /* 1 = demarrage auto 3 s apres la mise sous tension
                                            (secours sans reseau), 0 = par {"cmd":"start"} MQTT */
#define PID_KP             0.004f        /* effort par tr/min d'erreur */
#define PID_KI             0.003f        /* effort par (tr/min x s). 18 dec. : en P seul, ecart
                                            statique de ~80 tr/min (100 mesures pour 180 demandes,
                                            duty bloque a 0,80 = 0,70 + 0,004 x 80 x 0,3). L'integrale
                                            (bornee 0..1, anti-windup dans pid.c) l'annule. */
#define PID_KD             0.0f

/* ---- Detection des defauts (etape 2.5, verifiee par safety_task toutes les 10 ms) ----
 * Reperes mesures en 2.1 : ~160 mA a 100 % a vide, ~120 mA moteur cale a 70 % (piles faibles). */
#define OVERCURRENT_MA     250.0f        /* courant moteur au-dela duquel ...           */
#define OVERCURRENT_MS     200           /* ... pendant 200 ms (ignore l'appel au demarrage) */
#define STALL_DUTY_MIN     0.75f         /* commande assez forte pour que le moteur tourne ... */
#define STALL_MS           1000          /* ... mais 0 tr/min pendant 1 s : bloque ou capteur HS */
#define OVERTEMP_C         60.0f         /* surchauffe moteur */
#define SENSOR_STALE_MS    100           /* mesures plus vieilles que 100 ms : capteurs figes */
#define UNDERVOLT_V        2.5f          /* relais ferme mais moins de 2,5 V sur le moteur ... */
#define UNDERVOLT_MS       300           /* ... pendant 300 ms : alimentation absente.
                                            (3,5 V declenchait au demarrage : 3,1 V mesures le 13 dec.) */

/* ---- Actionneurs ---- */
#define PIN_RELAY          GPIO_NUM_7    /* coupure moteur, contact NO */
#define RELAY_ON_LEVEL     1             /* niveau de IN qui ferme le relais (0 si module actif bas) */
#define PIN_SERVO          GPIO_NUM_6    /* SG90, signal orange ; + sur les piles */
#define SERVO_MIN_US       500           /* impulsion pour 0 deg   */
#define SERVO_MAX_US       2500          /* impulsion pour 180 deg */
#define SERVO_TEST         0            /* 1 = balayage 0/90/180 deg (T2.3), 0 = normal */
/* Barriere d'alimentation (fiche 5.3) : ouverte en NORMAL seulement. Angles choisis au montage. */
#define BARRIER_OPEN_DEG   0.0f
#define BARRIER_CLOSED_DEG 90.0f
#define BARRIER_HOLD       0             /* 1 = le servo tient sa position : vibration a 27 Hz, Z 0,004 -> 0,15 g
                                            au repos (20 dec.), plus que le balourd : inutilisable avec l IA.
                                            0 = relache apres BARRIER_MOVE_MS */
#define BARRIER_MOVE_MS    600           /* duree d'un mouvement (si BARRIER_HOLD 0) */
#define PIN_FAN            GPIO_NUM_16   /* module ventilateur L9110 : INA ; INB a GND */
#define FAN_ON_C           35.0f         /* le ventilateur demarre a partir de ...  */
#define FAN_OFF_C          32.0f         /* ... et ne s'arrete qu'en dessous de (hysteresis) */

/* ---- Interface operateur ---- */
#define PIN_BUZZER         GPIO_NUM_12
#define PIN_LED_GREEN      GPIO_NUM_13
#define PIN_LED_RED        GPIO_NUM_14
#define PIN_LED_ORANGE     GPIO_NUM_17
#define PIN_ESTOP          GPIO_NUM_15   /* arret d'urgence, pull-up, actif bas */
#define PIN_ACK_BUTTON     GPIO_NUM_18   /* acquittement, pull-up, actif bas   */

/* ---- Taches FreeRTOS (coeur, priorite, periode en ms, pile en octets) ---- */
#define SAFETY_TASK_CORE    1
#define SAFETY_TASK_PRIO    24
#define SAFETY_TASK_MS      10
#define SAFETY_TASK_STACK   4096

#define SENSOR_TASK_CORE    1
#define SENSOR_TASK_PRIO    20
#define SENSOR_TASK_MS      20
#define SENSOR_TASK_STACK   4096

#define CONTROL_TASK_CORE   1
#define CONTROL_TASK_PRIO   18
#define CONTROL_TASK_MS     50
#define CONTROL_TASK_STACK  4096

#define AI_TASK_CORE        0
#define AI_TASK_PRIO        10
#define AI_TASK_MS          500
/* Indice de sante (5.7). AI_TEST_FORCE_HI0 = 1 : indice brut force a 0 (T5.11 : la machine
 * doit passer en DEGRADE, jamais en ALARME). */
#define AI_TEST_FORCE_HI0   0
#define AI_TASK_STACK       16384   /* 16 Ko : le SDK Edge Impulse (5.5) */

#define NET_TASK_CORE       0
#define NET_TASK_PRIO       8
#define NET_TASK_STACK      8192

#define DISPLAY_TASK_CORE   0
#define DISPLAY_TASK_PRIO   5
#define DISPLAY_TASK_MS     200
#define DISPLAY_TASK_STACK  4096

/* Mode collecte (lot 5.2) : inactive tant que le PC n'envoie pas « collect 1 ». */
#define COLLECT_TASK_CORE   0
#define COLLECT_TASK_PRIO   4
#define COLLECT_TASK_STACK  4096

/* Sous-tache de sensor_task : le DS18B20 bloque ~800 ms par conversion,
 * on l'isole pour ne pas casser la periode de 20 ms de sensor_task. */
#define TEMP_TASK_CORE      0
#define TEMP_TASK_PRIO      3
#define TEMP_TASK_MS        1000
#define TEMP_TASK_STACK     3072
