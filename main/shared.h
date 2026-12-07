#pragma once
/*
 * Ressources partagees entre les taches (feuille de route, lot 1).
 *
 *   g_i2c_bus   : bus I2C unique (MPU6050, INA226, OLED), cree une fois
 *                 dans app_main avant le lancement des taches.
 *   g_i2c_mutex : a prendre pour une SEQUENCE de plusieurs echanges qui ne
 *                 doit pas etre coupee (ex. lire le compteur FIFO puis la FIFO).
 *                 Un echange isole n'en a pas besoin : le pilote I2C
 *                 d'ESP-IDF serialise deja chaque transaction
 * Partie melanger avec HC-020k
 */
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"

extern i2c_master_bus_handle_t g_i2c_bus;
extern SemaphoreHandle_t       g_i2c_mutex;

/* ---- Mesures des capteurs (etape 1.8) ----
 * Une photo complete de tous les capteurs, prise par sensor_task toutes les 20 ms. */
#define SENSOR_ERR_INA226   (1u << 0)   /* derniere lecture INA226 ratee  */
#define SENSOR_ERR_MPU6050  (1u << 1)   /* derniere lecture MPU6050 ratee */

typedef struct {
    uint32_t seq;           /* numero de la mesure : augmente de 1 a chaque publication */
    int64_t  t_us;          /* heure de la mesure (esp_timer_get_time, en us)          */
    float    acc_g[3];      /* MPU6050, accelerations X Y Z (g), decalages corriges    */
    float    gyro_dps[3];   /* MPU6050, vitesses angulaires X Y Z (deg/s)              */
    float    bus_v;         /* INA226, tension d'alimentation du moteur (V)            */
    float    current_ma;    /* INA226, courant moteur (mA), negatif si sens inverse    */
    float    temp_c;        /* DS18B20, temperature du moteur (C), NAN si indisponible */
    float    rpm;           /* HC-020K, vitesse du rouleau (tr/min), 0 a l'arret       */
    float    belt_mps;      /* vitesse du tapis (m/s), 0 si diametre non renseigne     */
    uint32_t err;           /* combinaison de SENSOR_ERR_*, 0 = tout va bien           */
} sensor_data_t;

/* Boite aux lettres : file FreeRTOS de taille 1.
 * Une variable globale partagee entre les deux coeurs pourrait etre lue a moitie
 * ecrite (« lecture dechiree »). La file copie la structure entiere d'un bloc. */
extern QueueHandle_t g_sensor_mbox;

/* Ecrivain unique (sensor_task) : remplace la mesure precedente. */
void sensor_data_publish(const sensor_data_t *d);

/* Lecteurs (control, ai, net, display) : copie la derniere mesure SANS la retirer,
 * plusieurs taches peuvent donc lire la meme. false si aucune mesure publiee. */
bool sensor_data_get(sensor_data_t *out);

/* Cree le bus I2C, le mutex et la boite aux lettres. A appeler une seule fois, dans app_main. */
esp_err_t shared_init(void);

/* Interroge les adresses 0x08 a 0x77 et range celles qui repondent dans
 * found[] (max cases). Renvoie le nombre d'appareils trouves. */
int i2c_scan(uint8_t *found, int max);
