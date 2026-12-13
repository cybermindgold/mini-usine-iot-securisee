/*
 * net_task : communication (fiche, BF6, BF7 et section 7).
 * Coeur 0, priorite 8.
 *
 * Lot 3 (EN CLAIR, port 1883) : Wi-Fi station, heure SNTP, client MQTT.
 *   usine/<id>/telemetry  ESP32 -> PC  QoS 0          mesures, 1 par seconde
 *   usine/<id>/state      ESP32 -> PC  QoS 1, retenu  etat de la machine et raison
 *   usine/<id>/alarm      ESP32 -> PC  QoS 1          passage en ALARME
 *   usine/<id>/status     LWT / ESP32  QoS 1, retenu  online / offline
 *   usine/<id>/cmd        PC -> ESP32  QoS 1          {"cmd":"start"|"stop"} ou
 *                                                      {"cmd":"setpoint","value":150}
 * Les commandes ne sont PAS authentifiees : c'est la faille que le lot 4 ferme
 * (mTLS sur 8883, HMAC-SHA256 et compteur anti-rejeu).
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

#include "config.h"
#include "app_state.h"
#include "shared.h"
#include "tasks.h"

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

#define TOPIC(t)  "usine/" DEVICE_ID "/" t    /* concatenation a la compilation */

#define WIFI_OK_BIT BIT0
static EventGroupHandle_t       s_net_events;
static esp_mqtt_client_handle_t s_mqtt;
static volatile bool            s_mqtt_ok;
static bool                     s_time_ok;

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

/* ===== Heure (etape 3.4) ===== */
static void time_sync(void)
{
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    esp_netif_sntp_init(&cfg);
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);   /* heure de Paris, ete / hiver */
    tzset();
    if (esp_netif_sntp_sync_wait(pdMS_TO_TICKS(10000)) == ESP_OK) {
        s_time_ok = true;
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        char buf[32];
        strftime(buf, sizeof(buf), "%d/%m/%Y %H:%M:%S", &tm);
        ESP_LOGW(TAG, "T3.3 : heure SNTP %s", buf);
    } else {
        ESP_LOGW(TAG, "SNTP : pas de reponse en 10 s, horodatage a 0 en attendant");
    }
}

/* Horodatage en millisecondes depuis 1970 (0 tant que l'heure n'est pas connue). */
static int64_t now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (s_time_ok || tv.tv_sec > 1700000000) ? (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000 : 0;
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
    publish_json(TOPIC("telemetry"), r, 0, 0);
}

/* ===== Commandes (etape 3.7) =====
 * Liste blanche : seules trois formes sont acceptees, tout le reste est rejete. */
static void handle_cmd(const char *data, int len)
{
    char buf[128];
    if (len <= 0 || len >= (int)sizeof(buf)) {
        ESP_LOGW(TAG, "commande rejetee : taille %d", len);
        return;
    }
    memcpy(buf, data, len);      /* les donnees MQTT ne finissent pas par '\0' */
    buf[len] = '\0';

    cJSON *root = cJSON_Parse(buf);
    const cJSON *cmd = root ? cJSON_GetObjectItemCaseSensitive(root, "cmd") : NULL;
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
        ESP_LOGI(TAG, "commande recue : %s", buf);
        if (!control_post_cmd(&c)) {
            ESP_LOGW(TAG, "file des commandes pleine : commande ignoree");
        }
    }
}

/* ===== MQTT (etape 3.5) ===== */
static void mqtt_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    esp_mqtt_event_handle_t ev = data;
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        s_mqtt_ok = true;
        s_status = 2;
        ESP_LOGW(TAG, "MQTT connecte a %s", MQTT_URI);
        esp_mqtt_client_publish(s_mqtt, TOPIC("status"), "online", 0, 1, 1);
        publish_state(app_state_get(), app_state_get(), "connexion MQTT");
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
    default:
        break;
    }
}

static void mqtt_start(void)
{
    esp_mqtt_client_config_t cfg = {
        .broker.address.uri = MQTT_URI,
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
    esp_mqtt_client_register_event(s_mqtt, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_mqtt_client_start(s_mqtt);
}

void net_task(void *arg)
{
    ESP_LOGI(TAG, "demarree (coeur %d, priorite %d)", xPortGetCoreID(), uxTaskPriorityGet(NULL));
    s_net_events = xEventGroupCreate();

    wifi_start();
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
        }
        if (ticks % 600 == 0) {                       /* T3.13 : fuite memoire ? */
            ESP_LOGI(TAG, "T3.13 : tas libre %lu octets", (unsigned long)esp_get_free_heap_size());
        }
    }
}

#endif /* NET_CONFIGURED */
