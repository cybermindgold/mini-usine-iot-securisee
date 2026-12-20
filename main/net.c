/*
 * net_task : communication (fiche, BF6, BF7 et section 7).
 * Coeur 0, priorite 8.
 *
 * Lot 3 : Wi-Fi station, heure SNTP, client MQTT.
 * Lot 4 (etape 4.4) : MQTT en TLS mutuel (mqtts, port 8883). L'ESP32 verifie le broker avec
 * ca.crt et se presente avec device.crt / device.key (CN = DEVICE_ID, utilise par l'ACL).
 * Aucun repli en clair : une URI mqtt:// est refusee.
 *   usine/<id>/telemetry  ESP32 -> PC  QoS 0          mesures, 1 par seconde
 *   usine/<id>/health     ESP32 -> PC  QoS 0          indice de sante, 1 par seconde (5.8)
 *   usine/<id>/state      ESP32 -> PC  QoS 1, retenu  etat de la machine et raison
 *   usine/<id>/alarm      ESP32 -> PC  QoS 1          passage en ALARME, commande rejetee
 *                                                     ou alerte de l'indice de sante
 *   usine/<id>/status     LWT / ESP32  QoS 1, retenu  online / offline
 *   usine/<id>/cmd        PC -> ESP32  QoS 1          {"cmd":"start"|"stop"|"setpoint",
 *                                                      "value":150,"ts":..,"nonce":..,"mac":..}
 * mTLS authentifie la CONNEXION ; chaque commande est en plus signee (etape 4.6,
 * secure_cmd.c : HMAC-SHA256, fenetre de 30 s, nonce en NVS). Un rejet est publie sur alarm.
 *
 * Regle : net_task ne touche jamais au moteur ni au relais. Elle valide le format des
 * commandes puis les depose dans la file de control_task, qui decide.
 * Si le reseau tombe, la machine continue de reguler (T3.2, T3.12).
 */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <sys/time.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_heap_caps.h"

#include "config.h"
#include "app_state.h"
#include "shared.h"
#include "tasks.h"
#include "ai.h"
#include "ei_bridge.h"

static const char *TAG = "net";

/* secrets.h n'est pas dans Git : sans lui, le projet compile quand meme, reseau coupe. */
#if __has_include("secrets.h")
#include "secrets.h"
#define NET_CONFIGURED 1
#else
#define NET_CONFIGURED 0
#endif

static volatile int s_status;   /* 0 hors ligne, 1 Wi-Fi, 2 Wi-Fi + MQTT */

int net_get_status(void)
{
    return s_status;
}

#if !NET_CONFIGURED

void net_task(void *arg)
{
    ESP_LOGW(TAG, "main/secrets.h absent : reseau desactive (copier secrets.h.example)");
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}

#else

#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "nvs_flash.h"
#include "mqtt_client.h"
#include "cJSON.h"
#include "secure_cmd.h"

#define TOPIC(t)  "usine/" DEVICE_ID "/" t    /* concatenation a la compilation */

/* Certificats integres par EMBED_TXTFILES (main/CMakeLists.txt), termines par '\0'. */
extern const char ca_crt_start[]     asm("_binary_ca_crt_start");
extern const char device_crt_start[] asm("_binary_device_crt_start");
extern const char device_key_start[] asm("_binary_device_key_start");

/* Plancher de l'horloge si SNTP ne repond pas (reseau sans Internet le jour de la demo) :
 * l'heure de compilation. Elle est posterieure a la creation des certificats, donc ils
 * sont juges valides ; sinon l'ESP32 se croirait en 1970 et les jugerait "pas encore
 * valides". Les horodatages publies restent a 0 tant que SNTP n'a pas repondu. */
#define SNTP_TRIES  3

#define WIFI_OK_BIT BIT0
static EventGroupHandle_t       s_net_events;
static esp_mqtt_client_handle_t s_mqtt;
static volatile bool            s_mqtt_ok;
static volatile bool            s_time_ok;    /* vraie heure SNTP connue */
static int64_t                  s_connect_t0; /* T4.5 : debut de la tentative en cours (us) */

/* ===== Wi-Fi (etape 3.3) =====
 * ESP-IDF signale chaque etape par un evenement ; ce gestionnaire y repond.
 * Il tourne dans la tache de la boucle d'evenements, pas dans net_task. */
static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *d = data;
        xEventGroupClearBits(s_net_events, WIFI_OK_BIT);
        s_status = 0;
        ESP_LOGW(TAG, "Wi-Fi perdu (raison %d), nouvelle tentative", d->reason);
        vTaskDelay(pdMS_TO_TICKS(1000));   /* ne pas marteler la box */
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        ESP_LOGW(TAG, "T3.1 : adresse IP " IPSTR " recue %.1f s apres le demarrage",
                 IP2STR(&e->ip_info.ip), esp_timer_get_time() / 1e6);
        s_status = s_mqtt_ok ? 2 : 1;
        xEventGroupSetBits(s_net_events, WIFI_OK_BIT);
    }
}

static void wifi_start(void)
{
    /* NVS : le pilote Wi-Fi y range sa calibration radio. A initialiser en premier. */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL));

    wifi_config_t wc = { 0 };
    strncpy((char *)wc.sta.ssid, WIFI_SSID, sizeof(wc.sta.ssid));
    strncpy((char *)wc.sta.password, WIFI_PASS, sizeof(wc.sta.password));
    wc.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;   /* refuse un reseau ouvert ou WEP */
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGI(TAG, "Wi-Fi : connexion a « %s »...", WIFI_SSID);
}

/* ===== Heure (etape 3.4, indispensable au TLS du lot 4) ===== */
static void log_time(const char *what)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char buf[32];
    strftime(buf, sizeof(buf), "%d/%m/%Y %H:%M:%S", &tm);
    ESP_LOGW(TAG, "%s %s", what, buf);
}

/* Appele par SNTP a chaque synchronisation, y compris tardive (Internet revenu). */
static void sntp_synced(struct timeval *tv)
{
    if (!s_time_ok) {
        s_time_ok = true;
        log_time("T3.3 : heure SNTP");
    }
}

/* Heure de compilation (__DATE__ "Dec 13 2026", __TIME__ "18:30:00", heure locale du PC). */
static time_t build_time(void)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char mon[4] = { 0 };
    struct tm tm = { 0 };
    sscanf(__DATE__, "%3s %d %d", mon, &tm.tm_mday, &tm.tm_year);
    sscanf(__TIME__, "%d:%d:%d", &tm.tm_hour, &tm.tm_min, &tm.tm_sec);
    const char *p = strstr(months, mon);
    tm.tm_mon = p ? (int)(p - months) / 3 : 0;
    tm.tm_year -= 1900;
    tm.tm_isdst = -1;
    return mktime(&tm);
}

static void time_sync(void)
{
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);   /* heure de Paris, ete / hiver */
    tzset();
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    cfg.sync_cb = sntp_synced;
    esp_netif_sntp_init(&cfg);              /* continue de se resynchroniser ensuite */

    for (int i = 0; i < SNTP_TRIES && !s_time_ok; i++) {
        if (esp_netif_sntp_sync_wait(pdMS_TO_TICKS(10000)) == ESP_OK) {
            sntp_synced(NULL);
        } else {
            ESP_LOGW(TAG, "SNTP : pas de reponse (essai %d/%d)", i + 1, SNTP_TRIES);
        }
    }
    if (!s_time_ok) {
        struct timeval tv = { .tv_sec = build_time() };
        if (time(NULL) < tv.tv_sec) {
            settimeofday(&tv, NULL);
        }
        log_time("SNTP indisponible : horloge reglee sur l'heure de compilation");
    }
}

/* Horodatage en millisecondes depuis 1970 (0 tant que la vraie heure n'est pas connue). */
static int64_t now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return s_time_ok ? (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000 : 0;
}

/* ===== Publications (etape 3.6) ===== */
static void publish_json(const char *topic, cJSON *root, int qos, int retain)
{
    char *txt = cJSON_PrintUnformatted(root);
    if (txt) {
        esp_mqtt_client_publish(s_mqtt, topic, txt, 0, qos, retain);
        free(txt);                 /* sinon fuite memoire a chaque message (T3.13) */
    }
    cJSON_Delete(root);
}

static void publish_state(machine_state_t from, machine_state_t to, const char *reason)
{
    cJSON *r = cJSON_CreateObject();
    cJSON_AddNumberToObject(r, "ts", (double)now_ms());
    cJSON_AddStringToObject(r, "state", app_state_name(to));
    cJSON_AddStringToObject(r, "from", app_state_name(from));
    cJSON_AddStringToObject(r, "reason", reason);
    publish_json(TOPIC("state"), r, 1, 1);

    if (to == STATE_ALARME) {
        cJSON *a = cJSON_CreateObject();
        cJSON_AddNumberToObject(a, "ts", (double)now_ms());
        cJSON_AddStringToObject(a, "reason", reason);
        publish_json(TOPIC("alarm"), a, 1, 0);
    }
}

/* Arrondi calcule en double : un float 17.13 converti en double donne 17.1299991...
 * (le float ne peut pas representer 17.13 exactement), ce qui alourdit le JSON. */
static double round_to(float x, double per_unit)   /* per_unit = 10 : 1 decimale */
{
    return round((double)x * per_unit) / per_unit;
}

static void publish_telemetry(void)
{
    sensor_data_t d;
    if (!sensor_data_get(&d)) {
        return;
    }
    cJSON *r = cJSON_CreateObject();
    cJSON_AddNumberToObject(r, "ts", (double)now_ms());
    cJSON_AddNumberToObject(r, "speed_rpm", round_to(d.rpm, 10));
    cJSON_AddNumberToObject(r, "setpoint_rpm", control_get_setpoint_rpm());
    cJSON_AddNumberToObject(r, "duty", round_to(control_get_duty(), 1000));
    cJSON_AddNumberToObject(r, "current_ma", round_to(d.current_ma, 10));
    cJSON_AddNumberToObject(r, "bus_v", round_to(d.bus_v, 1000));
    if (isnan(d.temp_c)) {
        cJSON_AddNullToObject(r, "temp_c");   /* JSON n'a pas de NAN : on met null */
    } else {
        cJSON_AddNumberToObject(r, "temp_c", round_to(d.temp_c, 100));
    }
    cJSON_AddBoolToObject(r, "fan", control_get_fan_on());
    cJSON_AddStringToObject(r, "state", app_state_name(app_state_get()));
    cJSON_AddNumberToObject(r, "sensor_err", d.err);
    /* Endurance (7.2) : une fuite memoire ou un redemarrage se voient dans Grafana */
    cJSON_AddNumberToObject(r, "heap_int", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(r, "uptime_s", (double)(esp_timer_get_time() / 1000000));
    publish_json(TOPIC("telemetry"), r, 0, 0);
}

/* Indice de sante et sortie du modele (5.8). valid = false a l'arret et pendant le
 * demarrage : l'indice est alors gele, et la classe sans signification. Les probabilites
 * sont nommees plutot que rangees dans un tableau : l'ordre des classes vient de l'export
 * Edge Impulse et peut changer avec un nouveau modele. */
static void publish_health(void)
{
    static health_level_t last_level = HEALTH_OK;
    ai_features_t f;
    ai_health_t h;
    if (!ai_get_features(&f) || !f.model_ok) {
        return;
    }
    ai_get_health(&h);

    cJSON *r = cJSON_CreateObject();
    cJSON_AddNumberToObject(r, "ts", (double)now_ms());
    cJSON_AddNumberToObject(r, "hi", round_to(h.hi, 10));
    cJSON_AddBoolToObject(r, "valid", h.valid);
    cJSON_AddNumberToObject(r, "level", h.level);
    cJSON_AddStringToObject(r, "class", hm_label(f.cls));
    cJSON *p = cJSON_AddObjectToObject(r, "p");
    for (int i = 0; i < HM_N_LABELS; i++) {
        cJSON_AddNumberToObject(p, hm_label(i), round_to(f.p[i], 100));
    }
    cJSON_AddNumberToObject(r, "t_inf_ms", round_to(f.t_inf_us / 1000.0f, 10));
    publish_json(TOPIC("health"), r, 0, 0);

    /* Une seule alerte, au moment ou l'indice quitte le niveau OK */
    if (h.level != HEALTH_OK && last_level == HEALTH_OK) {
        cJSON *a = cJSON_CreateObject();
        cJSON_AddNumberToObject(a, "ts", (double)now_ms());
        cJSON_AddStringToObject(a, "type", "health");
        char txt[64];
        snprintf(txt, sizeof(txt), "indice de sante bas : %.0f (%s)", h.hi, hm_label(f.cls));
        cJSON_AddStringToObject(a, "reason", txt);
        publish_json(TOPIC("alarm"), a, 1, 0);
    }
    last_level = h.level;
}

/* Commande refusee : journal + message sur usine/<id>/alarm (l'IDS du lot 6 les compte).
 * L'etat de la machine ne change pas : une commande falsifiee n'est pas une panne. */
static void reject_cmd(const char *reason, const char *buf)
{
    ESP_LOGW(TAG, "commande rejetee (%s) : %s", reason, buf);
    cJSON *a = cJSON_CreateObject();
    cJSON_AddNumberToObject(a, "ts", (double)now_ms());
    cJSON_AddStringToObject(a, "type", "cmd_rejected");
    char r[64];
    snprintf(r, sizeof(r), "commande rejetee : %s", reason);
    cJSON_AddStringToObject(a, "reason", r);
    publish_json(TOPIC("alarm"), a, 1, 0);
}

/* ===== Commandes (etapes 3.7 et 4.6) =====
 * 1. Authentification (secure_cmd : HMAC, fenetre de 30 s, nonce).
 * 2. Liste blanche : seules trois formes sont acceptees, tout le reste est rejete. */
static void handle_cmd(const char *data, int len)
{
    char buf[256];               /* une commande signee fait ~140 octets */
    if (len <= 0 || len >= (int)sizeof(buf)) {
        ESP_LOGW(TAG, "commande rejetee : taille %d", len);
        reject_cmd("taille invalide", "-");
        return;
    }
    memcpy(buf, data, len);      /* les donnees MQTT ne finissent pas par '\0' */
    buf[len] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (root == NULL) {
        reject_cmd("JSON invalide", buf);
        return;
    }
    sc_result_t sr = secure_cmd_check(root, s_time_ok, time(NULL));
    if (sr != SC_OK) {
        reject_cmd(secure_cmd_reason(sr), buf);
        cJSON_Delete(root);
        return;
    }

    const cJSON *cmd = cJSON_GetObjectItemCaseSensitive(root, "cmd");
    ctrl_cmd_t c = { 0 };
    bool ok = false;

    if (!cJSON_IsString(cmd)) {
        ESP_LOGW(TAG, "commande rejetee (pas un JSON {\"cmd\":...}) : %s", buf);
    } else if (strcmp(cmd->valuestring, "start") == 0) {
        c.type = CMD_START; ok = true;
    } else if (strcmp(cmd->valuestring, "stop") == 0) {
        c.type = CMD_STOP; ok = true;
    } else if (strcmp(cmd->valuestring, "setpoint") == 0) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, "value");
        if (cJSON_IsNumber(v) && v->valuedouble >= 0 && v->valuedouble <= MAX_RPM) {
            c.type = CMD_SETPOINT; c.value = (float)v->valuedouble; ok = true;
        } else {
            ESP_LOGW(TAG, "consigne rejetee (attendu 0 a %.0f tr/min) : %s", MAX_RPM, buf);
        }
    } else {
        ESP_LOGW(TAG, "commande inconnue rejetee : %s", buf);
    }
    cJSON_Delete(root);

    if (ok) {
        ESP_LOGI(TAG, "T4.10 : commande signee acceptee : %s", buf);
        if (!control_post_cmd(&c)) {
            ESP_LOGW(TAG, "file des commandes pleine : commande ignoree");
        }
    }
}

/* Raison publiee avec l'etat a chaque connexion. La premiere depuis le demarrage donne la
 * cause du redemarrage (7.2) : un chien de garde ou une chute de tension ne passent pas
 * inapercus. */
static const char *connect_reason(void)
{
    static bool first = true;
    if (!first) return "reconnexion MQTT";
    first = false;
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  return "demarrage : mise sous tension";
    case ESP_RST_SW:       return "demarrage : redemarrage logiciel";
    case ESP_RST_PANIC:    return "demarrage : PLANTAGE logiciel";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:      return "demarrage : CHIEN DE GARDE";
    case ESP_RST_BROWNOUT: return "demarrage : CHUTE DE TENSION";
    default:               return "demarrage : reset (bouton ou flash)";
    }
}

/* ===== MQTT (etape 3.5) ===== */
static void mqtt_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    esp_mqtt_event_handle_t ev = data;
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_BEFORE_CONNECT:
        s_connect_t0 = esp_timer_get_time();       /* chaque tentative (re)demarre le chrono */
        break;
    case MQTT_EVENT_CONNECTED:
        s_mqtt_ok = true;
        s_status = 2;
        ESP_LOGW(TAG, "T4.3/T4.5 : MQTT connecte en mTLS a %s en %lld ms (TCP + TLS + CONNECT)",
                 MQTT_URI, (long long)((esp_timer_get_time() - s_connect_t0) / 1000));
        esp_mqtt_client_publish(s_mqtt, TOPIC("status"), "online", 0, 1, 1);
        publish_state(app_state_get(), app_state_get(), connect_reason());
        esp_mqtt_client_subscribe(s_mqtt, TOPIC("cmd"), 1);
        break;
    case MQTT_EVENT_DISCONNECTED:
        if (s_mqtt_ok) {
            ESP_LOGW(TAG, "MQTT deconnecte (reconnexion automatique)");
        }
        s_mqtt_ok = false;
        s_status = (xEventGroupGetBits(s_net_events) & WIFI_OK_BIT) ? 1 : 0;
        break;
    case MQTT_EVENT_DATA:
        handle_cmd(ev->data, ev->data_len);
        break;
    case MQTT_EVENT_ERROR:
        /* Diagnostic TLS : certificat refuse (IP hors SAN, CA inconnue, dates), memoire... */
        if (ev->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
            ESP_LOGE(TAG, "TLS/TCP : esp-tls 0x%x, Mbed TLS -0x%x, verification certificat 0x%x",
                     ev->error_handle->esp_tls_last_esp_err,
                     -ev->error_handle->esp_tls_stack_err,
                     ev->error_handle->esp_tls_cert_verify_flags);
        } else if (ev->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
            ESP_LOGE(TAG, "MQTT : connexion refusee par le broker (code %d)",
                     ev->error_handle->connect_return_code);
        }
        break;
    default:
        break;
    }
}

static void mqtt_start(void)
{
    /* Pas de repli en clair : une erreur de configuration ne doit pas desactiver la securite. */
    if (strncmp(MQTT_URI, "mqtts://", 8) != 0) {
        ESP_LOGE(TAG, "MQTT_URI doit commencer par mqtts:// (lot 4) : connexion refusee");
        return;
    }
    esp_mqtt_client_config_t cfg = {
        .broker.address.uri = MQTT_URI,
        /* Le broker est authentifie par Usine-CA ; esp-tls verifie aussi que l'IP de
         * l'URI figure dans le SAN de son certificat. */
        .broker.verification.certificate = ca_crt_start,
        /* Identite de l'ESP32 presentee au broker (mTLS). */
        .credentials.authentication.certificate = device_crt_start,
        .credentials.authentication.key = device_key_start,
        .credentials.client_id = DEVICE_ID,
        .session.keepalive = 8,   /* T3.6 : LWT apres 1,5 x 8 = 12 s (+ ~1 s broker) < 15 s ;
                                     10 s donnait 15,6 et 16,0 s mesures le 13 dec. */
        .session.last_will = {                   /* publie PAR LE BROKER si l'ESP32 disparait */
            .topic = TOPIC("status"),
            .msg = "offline",
            .qos = 1,
            .retain = 1,
        },
    };
    s_mqtt = esp_mqtt_client_init(&cfg);
    if (s_mqtt == NULL) {
        ESP_LOGE(TAG, "esp_mqtt_client_init a echoue (configuration TLS ?)");
        return;
    }
    esp_mqtt_client_register_event(s_mqtt, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_mqtt_client_start(s_mqtt);
}

void net_task(void *arg)
{
    ESP_LOGI(TAG, "demarree (coeur %d, priorite %d)", xPortGetCoreID(), uxTaskPriorityGet(NULL));
    s_net_events = xEventGroupCreate();

    wifi_start();
    secure_cmd_init();           /* apres nvs_flash_init (dans wifi_start) : lit le nonce */
    xEventGroupWaitBits(s_net_events, WIFI_OK_BIT, pdFALSE, pdTRUE, portMAX_DELAY);
    time_sync();
    mqtt_start();

    QueueHandle_t events = app_state_events();
    uint32_t ticks = 0;
    while (1) {
        /* changements d'etat : publies des qu'ils arrivent (attente max 100 ms) */
        state_event_t ev;
        while (xQueueReceive(events, &ev, pdMS_TO_TICKS(100)) == pdTRUE) {
            if (s_mqtt_ok) {
                publish_state(ev.from, ev.to, ev.reason);
            }
        }
        ticks++;
        if (ticks % 10 == 0 && s_mqtt_ok) {          /* toutes les secondes */
            publish_telemetry();
            publish_health();
        }
        if (ticks % 600 == 0) {                       /* T3.13 : fuite memoire ? */
            /* Le total inclut les 8 Mo de PSRAM : la RAM interne seule et le minimum atteint
             * depuis le demarrage montrent mieux une fuite ou le cout du TLS (~40 Ko). */
            ESP_LOGI(TAG, "T3.13 : tas libre %lu octets (RAM interne %u, minimum atteint %lu)",
                     (unsigned long)esp_get_free_heap_size(),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned long)esp_get_minimum_free_heap_size());
        }
    }
}

#endif /* NET_CONFIGURED */
