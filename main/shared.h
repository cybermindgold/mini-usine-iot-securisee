#pragma once
/*
 * Ressources partagees entre les taches (feuille de route, lot 1).
 *
 *   g_i2c_bus   : bus I2C unique (MPU6050, INA226, OLED), cree une fois
 *                 dans app_main avant le lancement des taches.
 *   g_i2c_mutex : a prendre pour une SEQUENCE de plusieurs echanges qui ne
 *                 doit pas etre coupee (ex. lire le compteur FIFO puis la FIFO).
 *                 Un echange isole n'en a pas besoin : le pilote I2C
 *                 d'ESP-IDF serialise deja chaque transaction.
 */
#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

extern i2c_master_bus_handle_t g_i2c_bus;
extern SemaphoreHandle_t       g_i2c_mutex;

/* Cree le bus I2C et le mutex. A appeler une seule fois, dans app_main. */
esp_err_t shared_init(void);

/* Interroge les adresses 0x08 a 0x77 et range celles qui repondent dans
 * found[] (max cases). Renvoie le nombre d'appareils trouves. */
int i2c_scan(uint8_t *found, int max);
