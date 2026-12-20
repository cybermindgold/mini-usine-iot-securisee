#include "app_state.h"
#include "freertos/FreeRTOS.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "state";

static portMUX_TYPE    s_lock  = portMUX_INITIALIZER_UNLOCKED;
static machine_state_t s_state = STATE_ARRET;
static QueueHandle_t   s_events;   /* file des changements d'etat, lue par net_task */

void app_state_init(void)
{
    s_state = STATE_ARRET;
    s_events = xQueueCreate(8, sizeof(state_event_t));
    ESP_LOGI(TAG, "etat initial : %s", app_state_name(s_state));
}

QueueHandle_t app_state_events(void)
{
    return s_events;
}

/* Hors section critique : une file FreeRTOS ne doit pas etre appelee avec les
 * interruptions masquees. Delai 0 : si la file est pleine (reseau absent), on perd
 * l'evenement plutot que de bloquer la tache de securite. */
static void post_event(machine_state_t from, machine_state_t to, const char *reason)
{
    if (s_events) {
        state_event_t ev = { from, to, reason ? reason : "-", esp_timer_get_time() };
        xQueueSend(s_events, &ev, 0);
    }
}

machine_state_t app_state_get(void)
{
    taskENTER_CRITICAL(&s_lock);
    machine_state_t s = s_state;
    taskEXIT_CRITICAL(&s_lock);
    return s;
}

const char *app_state_name(machine_state_t s)
{
    switch (s) {
    case STATE_ARRET:   return "ARRET";
    case STATE_NORMAL:  return "NORMAL";
    case STATE_DEGRADE: return "DEGRADE";
    case STATE_ALARME:  return "ALARME";
    default:            return "?";
    }
}

bool app_state_request(machine_state_t target, const char *reason)
{
    machine_state_t from;
    bool changed = false;

    taskENTER_CRITICAL(&s_lock);
    from = s_state;
    /* L'alarme est verrouillee : on ne la quitte que par acquittement local. */
    if (from != target && from != STATE_ALARME) {
        s_state = target;
        changed = true;
    }
    taskEXIT_CRITICAL(&s_lock);

    if (changed) {
        ESP_LOGW(TAG, "%s -> %s (%s)", app_state_name(from),
                 app_state_name(target), reason ? reason : "-");
        post_event(from, target, reason);
    }
    return changed;
}

bool app_state_request_if(machine_state_t from, machine_state_t target, const char *reason)
{
    bool changed = false;

    taskENTER_CRITICAL(&s_lock);
    if (s_state == from && from != target && from != STATE_ALARME) {
        s_state = target;
        changed = true;
    }
    taskEXIT_CRITICAL(&s_lock);

    if (changed) {
        ESP_LOGW(TAG, "%s -> %s (%s)", app_state_name(from),
                 app_state_name(target), reason ? reason : "-");
        post_event(from, target, reason);
    }
    return changed;
}

bool app_state_acknowledge(void)
{
    bool changed = false;

    taskENTER_CRITICAL(&s_lock);
    if (s_state == STATE_ALARME) {
        s_state = STATE_ARRET;
        changed = true;
    }
    taskEXIT_CRITICAL(&s_lock);

    if (changed) {
        ESP_LOGW(TAG, "ALARME -> ARRET (acquittement local)");
        post_event(STATE_ALARME, STATE_ARRET, "acquittement local");
    }
    return changed;
}
