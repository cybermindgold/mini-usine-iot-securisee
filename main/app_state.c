#include "app_state.h"
#include "freertos/FreeRTOS.h"
#include "esp_log.h"

static const char *TAG = "state";

static portMUX_TYPE    s_lock  = portMUX_INITIALIZER_UNLOCKED;
static machine_state_t s_state = STATE_ARRET;

void app_state_init(void)
{
    s_state = STATE_ARRET;
    ESP_LOGI(TAG, "etat initial : %s", app_state_name(s_state));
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
    }
    return changed;
}
