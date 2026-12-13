/*
 * secure_cmd : commandes signees HMAC-SHA256 et anti-rejeu (lot 4, etape 4.6).
 * Voir secure_cmd.h pour le format. Appele depuis le gestionnaire MQTT (une seule tache).
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "esp_log.h"
#include "nvs.h"
#include "psa/crypto.h"

#include "secure_cmd.h"

#if __has_include("secrets.h")
#include "secrets.h"
#endif

static const char *TAG = "secure_cmd";

#define KEY_LEN      32                        /* 256 bits */
#define MAC_LEN      32                        /* SHA-256 */
#define TS_WINDOW_S  30
#define NVS_NS       "secure_cmd"
#define NVS_NONCE    "nonce"
#define MAX_EXACT    9007199254740992.0        /* 2^53 : au-dela, un double JSON perd des unites */

static psa_key_id_t s_key;
static bool         s_ready;
static uint64_t     s_last_nonce;              /* dernier nonce accepte (copie de la NVS) */
static bool         s_warned_time;

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Decode exactement 2 * n chiffres hexadecimaux ; false sinon. */
static bool hex_decode(const char *hex, uint8_t *out, size_t n)
{
    if (hex == NULL || strlen(hex) != 2 * n) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        int h = hexval(hex[2 * i]), l = hexval(hex[2 * i + 1]);
        if (h < 0 || l < 0) {
            return false;
        }
        out[i] = (uint8_t)(h << 4 | l);
    }
    return true;
}

/* Nombre JSON entier, dans [min, MAX_EXACT]. */
static bool get_int(const cJSON *root, const char *name, double min, double *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, name);
    if (!cJSON_IsNumber(v) || v->valuedouble != floor(v->valuedouble) ||
        v->valuedouble < min || v->valuedouble > MAX_EXACT) {
        return false;
    }
    *out = v->valuedouble;
    return true;
}

void secure_cmd_init(void)
{
    if (psa_crypto_init() != PSA_SUCCESS) {
        ESP_LOGE(TAG, "psa_crypto_init a echoue : commandes refusees");
        return;
    }
#ifdef CMD_KEY_HEX
    uint8_t k[KEY_LEN];
    if (!hex_decode(CMD_KEY_HEX, k, KEY_LEN)) {
        ESP_LOGE(TAG, "CMD_KEY_HEX invalide (64 chiffres hexadecimaux attendus) : commandes refusees");
        return;
    }
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_VERIFY_MESSAGE);   /* verifier seulement */
    psa_set_key_algorithm(&a, PSA_ALG_HMAC(PSA_ALG_SHA_256));
    psa_set_key_type(&a, PSA_KEY_TYPE_HMAC);
    psa_set_key_bits(&a, KEY_LEN * 8);
    psa_status_t st = psa_import_key(&a, k, sizeof(k), &s_key);
    /* Effacer la copie en RAM. Ecriture via un pointeur volatile : un memset sur un tableau
     * qui n'est plus lu ensuite peut etre supprime par l'optimiseur. */
    for (volatile uint8_t *p = k; p < k + sizeof(k); p++) {
        *p = 0;
    }
    if (st != PSA_SUCCESS) {
        ESP_LOGE(TAG, "psa_import_key : erreur %d, commandes refusees", (int)st);
        return;
    }
#else
    ESP_LOGE(TAG, "CMD_KEY_HEX absent de secrets.h : toutes les commandes seront refusees");
    return;
#endif

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u64(h, NVS_NONCE, &s_last_nonce);                 /* absent : reste a 0 */
        nvs_close(h);
    }
    s_ready = true;
    ESP_LOGI(TAG, "pret : HMAC-SHA256, fenetre %d s, dernier nonce %llu",
             TS_WINDOW_S, (unsigned long long)s_last_nonce);
}

static bool save_nonce(uint64_t n)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    bool ok = nvs_set_u64(h, NVS_NONCE, n) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

sc_result_t secure_cmd_check(const cJSON *root, bool time_ok, time_t now)
{
    if (!s_ready) {
        return SC_NO_KEY;
    }

    /* 1. Format : tous les champs, types stricts. */
    const cJSON *cmd = cJSON_GetObjectItemCaseSensitive(root, "cmd");
    const cJSON *mac = cJSON_GetObjectItemCaseSensitive(root, "mac");
    double value = 0, ts, nonce;
    uint8_t mac_bin[MAC_LEN];
    if (!cJSON_IsString(cmd) || strlen(cmd->valuestring) > 16 ||
        !get_int(root, "ts", 1, &ts) || !get_int(root, "nonce", 1, &nonce) ||
        !cJSON_IsString(mac) || !hex_decode(mac->valuestring, mac_bin, MAC_LEN)) {
        return SC_FORMAT;
    }
    if (cJSON_GetObjectItemCaseSensitive(root, "value") != NULL &&
        !get_int(root, "value", -MAX_EXACT, &value)) {
        return SC_FORMAT;                       /* une consigne signee est un entier */
    }

    /* 2. MAC sur la chaine canonique, reconstruite a l'identique de Node-RED. */
    char msg[96];
    int n = snprintf(msg, sizeof(msg), "%s|%lld|%lld|%lld", cmd->valuestring,
                     (long long)value, (long long)ts, (long long)nonce);
    if (n <= 0 || n >= (int)sizeof(msg)) {
        return SC_FORMAT;
    }
    /* psa_mac_verify compare en temps constant : le temps de reponse ne revele pas
     * combien d'octets du MAC etaient justes. */
    if (psa_mac_verify(s_key, PSA_ALG_HMAC(PSA_ALG_SHA_256), (const uint8_t *)msg, n,
                       mac_bin, MAC_LEN) != PSA_SUCCESS) {
        return SC_MAC;
    }

    /* 3. Fraicheur. */
    if (time_ok) {
        if (fabs(ts - (double)now) >= TS_WINDOW_S) {
            return SC_TS;
        }
    } else if (!s_warned_time) {
        s_warned_time = true;
        ESP_LOGW(TAG, "heure SNTP inconnue : fenetre de 30 s non verifiee (seul le nonce protege)");
    }

    /* 4. Anti-rejeu : le nonce doit augmenter. Enregistre AVANT d'executer, pour qu'une
     * coupure de courant juste apres ne permette pas de rejouer la commande. */
    if ((uint64_t)nonce <= s_last_nonce) {
        return SC_REPLAY;
    }
    if (!save_nonce((uint64_t)nonce)) {
        ESP_LOGE(TAG, "ecriture du nonce en NVS impossible : commande refusee");
        return SC_REPLAY;
    }
    s_last_nonce = (uint64_t)nonce;
    return SC_OK;
}

const char *secure_cmd_reason(sc_result_t r)
{
    switch (r) {
    case SC_OK:     return "ok";
    case SC_NO_KEY: return "cle de commande absente";
    case SC_FORMAT: return "format invalide ou mac absent";
    case SC_MAC:    return "mac invalide";
    case SC_TS:     return "horodatage hors fenetre (30 s)";
    case SC_REPLAY: return "rejeu (nonce deja utilise)";
    }
    return "?";
}
