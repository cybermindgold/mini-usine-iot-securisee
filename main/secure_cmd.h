#pragma once
/*
 * secure_cmd : authentification des commandes MQTT (lot 4, etape 4.6).
 *
 * Format : {"cmd":"setpoint","value":150,"ts":1797190000,"nonce":1797190000123,"mac":"9f1c..."}
 *   mac   = HMAC-SHA256 (hexadecimal) de la chaine "cmd|value|ts|nonce", par exemple
 *           "setpoint|150|1797190000|1797190000123", avec la cle CMD_KEY_HEX de secrets.h.
 *   value = entier (0 pour start et stop).
 *   ts    = secondes depuis 1970 au moment de la signature.
 *   nonce = entier qui augmente a chaque commande (Node-RED prend l'heure en ms).
 *
 * Verifications, dans l'ordre : format, MAC (comparaison en temps constant), fenetre de
 * 30 s sur ts, nonce strictement superieur au dernier accepte (garde en NVS : un rejeu
 * reste refuse apres un redemarrage).
 */
#include <stdbool.h>
#include <time.h>
#include "cJSON.h"

typedef enum {
    SC_OK = 0,
    SC_NO_KEY,      /* cle absente ou invalide : toutes les commandes sont refusees */
    SC_FORMAT,      /* champ manquant ou mal forme (dont "mac" absent) */
    SC_MAC,         /* empreinte fausse : cle inconnue ou message modifie */
    SC_TS,          /* horodatage hors de la fenetre de 30 s */
    SC_REPLAY,      /* nonce deja utilise ou plus ancien */
} sc_result_t;

/* A appeler une fois, apres nvs_flash_init(). */
void secure_cmd_init(void);

/* Verifie une commande signee. time_ok : l'heure de l'ESP32 vient de SNTP (sinon la
 * fenetre de temps ne peut pas etre verifiee et seul le nonce protege du rejeu).
 * En cas de succes, le nonce est enregistre en NVS avant le retour. */
sc_result_t secure_cmd_check(const cJSON *root, bool time_ok, time_t now);

const char *secure_cmd_reason(sc_result_t r);
