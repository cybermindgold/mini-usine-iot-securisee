/*
 * control_task : regulation de vitesse du convoyeur (fiche, BF1 et section 5.4).
 * Coeur 1, priorite 18, periode 50 ms.
 *
 * Lot 2, etape 2.1 : PWM moteur en boucle ouverte (LEDC 20 kHz, 10 bits) sur le DRV8833,
 *                    et test des paliers pour relever la caracteristique du moteur (T2.1, T2.2).
 * Etape 2.2       : servo SG90 (LEDC 50 Hz, 14 bits, 2e timer) et ventilateur tout-ou-rien
 *                    avec hysteresis 35 / 32 C (T2.3, T2.4).
 * Etape 2.3       : PID (components/pid) avec saut de la zone morte, test d'echelons T2.5
 *                    active par PID_TEST, lignes CSV "PID;..." pour tracer les courbes.
 * Fonctionnement normal (PID_TEST 0) : regulation a SPEED_SETPOINT_RPM en NORMAL,
 *                    limitee a DEGRADE_MAX_RPM en DEGRADE (2.7).
 * A ajouter       : reglage du PID (2.4, ajout de Ki), demarrage a distance (lot 3).
 */
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/ledc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_task_wdt.h"

#include "pid.h"
#include "config.h"
#include "app_state.h"
#include "shared.h"
#include "tasks.h"

static const char *TAG = "control";

/* ===== PWM moteur (LEDC) =====
 * Un timer a 20 kHz (inaudible), resolution 10 bits : duty de 0 a 1023.
 * Deux canaux sur ce timer : AIN1 (GPIO 4) et AIN2 (GPIO 5) du DRV8833.
 *   AIN1 = PWM, AIN2 = 0   -> avance
 *   AIN1 = 0,   AIN2 = PWM -> recule
 *   AIN1 = 0,   AIN2 = 0   -> roue libre (arret) */
#define MOTOR_LEDC_MODE   LEDC_LOW_SPEED_MODE     /* le seul mode de l'ESP32-S3 */
#define MOTOR_LEDC_TIMER  LEDC_TIMER_0
#define MOTOR_LEDC_RES    LEDC_TIMER_10_BIT
#define MOTOR_DUTY_MAX    1023                    /* (1 << 10) - 1 */
#define MOTOR_CH_A        LEDC_CHANNEL_0          /* AIN1 */
#define MOTOR_CH_B        LEDC_CHANNEL_1          /* AIN2 */

/* Lues par display_task sur l'autre coeur : un float de 32 bits se lit et s'ecrit
 * en une seule instruction sur l'ESP32-S3, pas besoin de verrou pour un affichage. */
static volatile float s_duty;         /* derniere commande appliquee, de -1 a +1 */
static volatile float s_setpoint_rpm; /* consigne de vitesse en cours */

float control_get_duty(void)         { return s_duty; }
float control_get_setpoint_rpm(void) { return s_setpoint_rpm; }

static esp_err_t motor_init(void)
{
    const ledc_timer_config_t timer = {
        .speed_mode = MOTOR_LEDC_MODE,
        .timer_num = MOTOR_LEDC_TIMER,
        .duty_resolution = MOTOR_LEDC_RES,
        .freq_hz = MOTOR_PWM_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    esp_err_t err = ledc_timer_config(&timer);
    if (err != ESP_OK) {
        return err;
    }
    const int pins[2] = { PIN_MOTOR_A, PIN_MOTOR_B };
    const ledc_channel_t chans[2] = { MOTOR_CH_A, MOTOR_CH_B };
    for (int i = 0; i < 2; i++) {
        const ledc_channel_config_t ch = {
            .gpio_num = pins[i],
            .speed_mode = MOTOR_LEDC_MODE,
            .channel = chans[i],
            .timer_sel = MOTOR_LEDC_TIMER,
            .duty = 0,                      /* demarre a l'arret */
            .hpoint = 0,
        };
        err = ledc_channel_config(&ch);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

/* duty de -1 (arriere a fond) a +1 (avant a fond), 0 = arret. */
static void motor_set(float duty)
{
    if (duty > 1.0f)  duty = 1.0f;
    if (duty < -1.0f) duty = -1.0f;
    uint32_t level = (uint32_t)lroundf(fabsf(duty) * MOTOR_DUTY_MAX);   /* 0..1023 */
    uint32_t a = duty > 0 ? level : 0;
    uint32_t b = duty < 0 ? level : 0;
    ledc_set_duty(MOTOR_LEDC_MODE, MOTOR_CH_A, a);
    ledc_update_duty(MOTOR_LEDC_MODE, MOTOR_CH_A);
    ledc_set_duty(MOTOR_LEDC_MODE, MOTOR_CH_B, b);
    ledc_update_duty(MOTOR_LEDC_MODE, MOTOR_CH_B);
    s_duty = duty;
}

/* ===== Servo SG90 (LEDC, 2e timer) =====
 * Impulsion repetee toutes les 20 ms (50 Hz) ; sa largeur fixe l'angle :
 * 0,5 ms -> 0 deg, 1,5 ms -> 90 deg, 2,5 ms -> 180 deg.
 * 14 bits : une periode de 20 ms = 16384 pas, donc 1 ms = 819,2 pas. */
#define SERVO_LEDC_TIMER  LEDC_TIMER_1
#define SERVO_LEDC_RES    LEDC_TIMER_14_BIT
#define SERVO_CH          LEDC_CHANNEL_2
#define SERVO_FREQ_HZ     50
#define SERVO_PERIOD_US   (1000000 / SERVO_FREQ_HZ)   /* 20000 us */
#define SERVO_STEPS       (1 << 14)                   /* 16384 */

static esp_err_t servo_init(void)
{
    const ledc_timer_config_t timer = {
        .speed_mode = MOTOR_LEDC_MODE,
        .timer_num = SERVO_LEDC_TIMER,
        .duty_resolution = SERVO_LEDC_RES,
        .freq_hz = SERVO_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    esp_err_t err = ledc_timer_config(&timer);
    if (err != ESP_OK) {
        return err;
    }
    const ledc_channel_config_t ch = {
        .gpio_num = PIN_SERVO,
        .speed_mode = MOTOR_LEDC_MODE,
        .channel = SERVO_CH,
        .timer_sel = SERVO_LEDC_TIMER,
        .duty = 0,                          /* pas d'impulsion : le servo reste libre */
        .hpoint = 0,
    };
    return ledc_channel_config(&ch);
}

/* angle de 0 a 180 deg -> largeur d'impulsion -> valeur LEDC */
static void servo_set_angle(float deg)
{
    if (deg < 0.0f)   deg = 0.0f;
    if (deg > 180.0f) deg = 180.0f;
    float pulse_us = SERVO_MIN_US + deg * (SERVO_MAX_US - SERVO_MIN_US) / 180.0f;
    uint32_t duty = (uint32_t)lroundf(pulse_us * SERVO_STEPS / SERVO_PERIOD_US);
    ledc_set_duty(MOTOR_LEDC_MODE, SERVO_CH, duty);
    ledc_update_duty(MOTOR_LEDC_MODE, SERVO_CH);
    ESP_LOGI(TAG, "servo %.0f deg -> %.0f us -> LEDC %lu", deg, pulse_us, (unsigned long)duty);
}

/* Commandes « servo <angle> » et « servo off » du port serie (collect.c), pour regler la
 * barriere. off : plus d'impulsion, le servo ne force plus (pas de bourdonnement ni de courant). */
void control_servo_set(float deg)
{
    servo_set_angle(deg);
}

void control_servo_off(void)
{
    ledc_set_duty(MOTOR_LEDC_MODE, SERVO_CH, 0);
    ledc_update_duty(MOTOR_LEDC_MODE, SERVO_CH);
    ESP_LOGI(TAG, "servo relache");
}

/* Barriere d'alimentation (fiche 5.3) : ouverte en NORMAL, fermee dans tous les autres etats
 * (DEGRADE : on ne charge pas une machine malade ; ARRET, ALARME : le tapis ne tourne pas).
 * BARRIER_HOLD 1 : le servo tient sa position (le bras ne bouge pas si on le pousse). Sinon il est
 * relache apres BARRIER_MOVE_MS : plus de bourdonnement ni de courant.
 * Premier mouvement apres 3 s : son appel de courant perturbait le scan I2C au demarrage. */
static void barrier_update(machine_state_t st, uint32_t cycles)
{
    static int pos = -1;                 /* -1 : inconnue, 0 : fermee, 1 : ouverte */
    static uint32_t release_at;
    if (cycles < 3000 / CONTROL_TASK_MS) return;
    int want = (st == STATE_NORMAL);
    if (want != pos) {
        pos = want;
        servo_set_angle(want ? BARRIER_OPEN_DEG : BARRIER_CLOSED_DEG);
        release_at = BARRIER_HOLD ? 0 : cycles + BARRIER_MOVE_MS / CONTROL_TASK_MS;
        ESP_LOGI(TAG, "barriere %s", want ? "OUVERTE" : "FERMEE");
    } else if (release_at && cycles >= release_at) {
        release_at = 0;
        control_servo_off();
    }
}

/* ===== Ventilateur (module L9110, tout-ou-rien avec hysteresis) =====
 * Marche a partir de FAN_ON_C, arret seulement sous FAN_OFF_C. Entre les deux,
 * on garde l'etat precedent : pas de claquements autour d'un seuil unique.
 * Temperature invalide (NAN, sonde debranchee) -> ventilateur en marche :
 * en cas de doute, on choisit l'etat le plus sur. */
static volatile bool s_fan_on;

bool control_get_fan_on(void) { return s_fan_on; }

static esp_err_t fan_init(void)
{
    const gpio_config_t io = {
        .pin_bit_mask = 1ULL << PIN_FAN,
        .mode = GPIO_MODE_OUTPUT,
    };
    esp_err_t err = gpio_config(&io);
    gpio_set_level(PIN_FAN, 0);
    return err;
}

#define FAN_NAN_CYCLES (3000 / CONTROL_TASK_MS)   /* 3 s sans mesure valide = sonde en panne */

static void fan_update(float temp_c)
{
    static uint32_t nan_cycles;
    bool on = s_fan_on;
    if (isnan(temp_c)) {
        /* Au demarrage, la 1re conversion du DS18B20 prend ~1 s : on ne declare la
         * sonde en panne qu'apres 3 s sans mesure, sinon le ventilateur s'allume
         * pour rien a chaque boot. */
        if (++nan_cycles >= FAN_NAN_CYCLES) {
            on = true;
        }
    } else {
        nan_cycles = 0;
        if (!s_fan_on && temp_c >= FAN_ON_C) {
            on = true;
        } else if (s_fan_on && temp_c <= FAN_OFF_C) {
            on = false;
        }
    }
    if (on != s_fan_on) {
        s_fan_on = on;
        gpio_set_level(PIN_FAN, on);
        ESP_LOGW(TAG, "ventilateur %s (%.2f C)", on ? "MARCHE" : "ARRET", temp_c);
    }
}

/* ===== TEST 2.1 / T2.1 / T2.2 : paliers en boucle ouverte =====
 * Active par MOTOR_TEST_STEPS dans config.h. Passe en NORMAL (le relais se ferme),
 * applique chaque palier pendant MOTOR_STEP_MS, releve vitesse, tension et courant
 * a la fin du palier (regime etabli), puis revient en ARRET.
 * L'arret d'urgence reste actif : ALARME -> moteur coupe et test abandonne. */
#if MOTOR_TEST_STEPS
#define MOTOR_STEP_MS 3000
/* 1er essai (10 dec.) : 0 tr/min jusqu'a 50 %, 137 a 75 %, 329 a 100 %.
 * 2e essai : pas de 5 % entre 50 et 80 % pour trouver le seuil de demarrage,
 * puis un arret et la marche arriere a -75 et -100 % (T2.1). */
static const float s_steps[] = { 0.0f, 0.50f, 0.55f, 0.60f, 0.65f, 0.70f, 0.75f, 0.80f,
                                 0.90f, 1.0f, 0.0f, -0.75f, -1.0f, 0.0f };
#define N_STEPS (sizeof(s_steps) / sizeof(s_steps[0]))
#endif

/* ===== Regulation de vitesse (PID) =====
 * Le PID sort un effort u de 0 a 1. On saute la zone morte mesuree en 2.1 :
 * duty = MOTOR_DUTY_MIN + u * (1 - MOTOR_DUTY_MIN). Sans ce decalage, le PID
 * passerait du temps a monter de 0 a 70 % sans effet (l'integrale gonflerait),
 * puis le moteur partirait d'un coup avec un gros depassement. */
static pid_ctrl_t s_pid;

/* ===== Commandes reseau (lot 3, etape 3.7) ===== */
static QueueHandle_t s_cmd_q;
static float s_target_rpm = SPEED_SETPOINT_RPM;   /* consigne demandee (MQTT) */

void control_cmd_init(void)
{
    s_cmd_q = xQueueCreate(4, sizeof(ctrl_cmd_t));
}

bool control_post_cmd(const ctrl_cmd_t *c)
{
    return s_cmd_q && xQueueSend(s_cmd_q, c, 0) == pdTRUE;
}

/* Applique les commandes en attente. Les regles de securite sont ICI, pas dans
 * net_task : c'est la tache de commande qui decide, le reseau ne fait que transmettre. */
__attribute__((unused))   /* inutilisee quand un test (PID_TEST...) est actif */
static void handle_commands(machine_state_t st)
{
    ctrl_cmd_t c;
    while (s_cmd_q && xQueueReceive(s_cmd_q, &c, 0) == pdTRUE) {
        switch (c.type) {
        case CMD_STOP:   /* toujours accepte : arreter n'est jamais dangereux */
            app_state_request(STATE_ARRET, "commande stop (MQTT)");
            break;
        case CMD_START:
            if (st == STATE_ALARME) {
                ESP_LOGW(TAG, "commande start REFUSEE : ALARME (acquittement local obligatoire)");
            } else if (st == STATE_DEGRADE) {
                ESP_LOGW(TAG, "commande start refusee : mode DEGRADE");
            } else {
                app_state_request(STATE_NORMAL, "commande start (MQTT)");
            }
            break;
        case CMD_SETPOINT:
            if (st == STATE_DEGRADE) {
                ESP_LOGW(TAG, "consigne refusee : mode DEGRADE");
            } else {
                s_target_rpm = c.value;
                ESP_LOGW(TAG, "nouvelle consigne : %.0f tr/min (MQTT)", c.value);
            }
            break;
        }
    }
}

static float effort_to_duty(float u)
{
    return u > 0.0f ? MOTOR_DUTY_MIN + u * (1.0f - MOTOR_DUTY_MIN) : 0.0f;
}

#if PID_TEST
/* T2.5 : echelon 0 -> consigne, puis descente a 2/3 de la consigne, puis arret. */
typedef struct { float sp_rpm; uint32_t ms; } pid_seg_t;
static const pid_seg_t s_segs[] = {
    { SPEED_SETPOINT_RPM,               8000 },
    { SPEED_SETPOINT_RPM * 2.0f / 3.0f, 5000 },
    { 0.0f,                             2000 },
};
#define N_SEGS (sizeof(s_segs) / sizeof(s_segs[0]))

/* mesures de performance d'un segment */
typedef struct {
    int t10_ms, t90_ms;        /* 1er passage a 10 % et 90 % de l'echelon */
    float max_rpm;
    float err_sum; int err_n;  /* erreur moyenne sur les 2 dernieres secondes */
} pid_stats_t;
#endif

void control_task(void *arg)
{
    ESP_ERROR_CHECK(motor_init());
    motor_set(0.0f);
    ESP_ERROR_CHECK(servo_init());
    ESP_ERROR_CHECK(fan_init());
    pid_init(&s_pid, PID_KP, PID_KI, PID_KD, 0.0f, 1.0f);
    ESP_LOGI(TAG, "demarree (coeur %d, priorite %d), PWM %d Hz, 10 bits",
             xPortGetCoreID(), uxTaskPriorityGet(NULL), MOTOR_PWM_FREQ_HZ);

#if PID_TEST && !MOTOR_TEST_STEPS
    int seg = -1;                           /* -1 : test pas encore commence */
    uint32_t seg_cycles = 0;
    pid_stats_t stats = { -1, -1, 0.0f, 0.0f, 0 };
    vTaskDelay(pdMS_TO_TICKS(3000));
    if (app_state_request(STATE_NORMAL, "test 2.5 : echelons PID")) {
        seg = 0;
        pid_reset(&s_pid);
        ESP_LOGW(TAG, "TEST PID : Kp=%.4f Ki=%.4f Kd=%.4f, consigne %.0f puis %.0f tr/min",
                 PID_KP, PID_KI, PID_KD, s_segs[0].sp_rpm, s_segs[1].sp_rpm);
        ESP_LOGI(TAG, "PID;t_ms;consigne;mesure;u;duty;mA");
    }
#endif

#if !PID_TEST && !MOTOR_TEST_STEPS && AUTO_START
    /* Secours sans reseau : demarrage automatique 3 s apres la mise sous tension.
     * Normalement AUTO_START = 0 : on demarre par {"cmd":"start"} sur MQTT.
     * Apres une alarme, jamais de redemarrage automatique. */
    vTaskDelay(pdMS_TO_TICKS(3000));        /* laisser finir la calibration du MPU6050 */
    app_state_request(STATE_NORMAL, "demarrage automatique (AUTO_START)");
#endif

#if MOTOR_TEST_STEPS
    int step = -1;                          /* -1 : test pas encore commence */
    uint32_t step_cycles = 0;
    vTaskDelay(pdMS_TO_TICKS(3000));        /* laisser finir la calibration du MPU6050 */
    if (app_state_request(STATE_NORMAL, "test 2.1 : paliers moteur")) {
        step = 0;
        ESP_LOGW(TAG, "TEST 2.1 : %d paliers de %d ms. Arret d'urgence actif.",
                 (int)N_STEPS, MOTOR_STEP_MS);
        ESP_LOGI(TAG, "palier;duty;valeur_ledc;tr_min;tension_V;courant_mA");
    }
#endif

    uint32_t cycles = 0;
    TickType_t last = xTaskGetTickCount();
    watchdog_join();

    while (1) {
        esp_task_wdt_reset();
        cycles++;
        machine_state_t st = app_state_get();
        bool motor_allowed = (st == STATE_NORMAL || st == STATE_DEGRADE);

        sensor_data_t d;
        bool have_data = sensor_data_get(&d);

        float cmd = 0.0f;
#if !PID_TEST && !MOTOR_TEST_STEPS
        handle_commands(st);
        st = app_state_get();                  /* une commande a pu changer l'etat */
#if !SERVO_TEST
        barrier_update(st, cycles);
#endif
        motor_allowed = (st == STATE_NORMAL || st == STATE_DEGRADE);

        /* Regulation de vitesse : consigne pleine en NORMAL, limitee en DEGRADE (2.7). */
        if (motor_allowed && have_data && s_target_rpm > 0.0f) {
            float sp = s_target_rpm;
            if (st == STATE_DEGRADE && sp > DEGRADE_MAX_RPM) {
                sp = DEGRADE_MAX_RPM;
            }
            s_setpoint_rpm = sp;
            cmd = effort_to_duty(pid_update(&s_pid, sp, d.rpm, CONTROL_TASK_MS / 1000.0f));
        } else {
            s_setpoint_rpm = 0.0f;
            pid_reset(&s_pid);   /* a l'arret, on vide l'integrale : redemarrage propre */
        }
#endif
#if PID_TEST && !MOTOR_TEST_STEPS
        if (seg >= 0 && seg < (int)N_SEGS) {
            if (!motor_allowed || !have_data) {
                ESP_LOGW(TAG, "TEST PID abandonne : etat %s", app_state_name(st));
                seg = N_SEGS;
                s_setpoint_rpm = 0.0f;
                pid_reset(&s_pid);
            } else {
                const float dt = CONTROL_TASK_MS / 1000.0f;
                float sp = s_segs[seg].sp_rpm;
                s_setpoint_rpm = sp;
                float u = 0.0f;
                if (sp > 0.0f) {
                    u = pid_update(&s_pid, sp, d.rpm, dt);
                } else {
                    pid_reset(&s_pid);          /* consigne nulle : on vide l'integrale */
                }
                cmd = effort_to_duty(u);
                seg_cycles++;
                int t_ms = (int)(seg_cycles * CONTROL_TASK_MS);

                if (seg_cycles % 2 == 0) {       /* une ligne CSV toutes les 100 ms */
                    ESP_LOGI(TAG, "PID;%d;%.0f;%.1f;%.3f;%.3f;%.1f",
                             (int)(cycles * CONTROL_TASK_MS), sp, d.rpm, u, cmd, d.current_ma);
                }

                /* performances du 1er echelon (0 -> consigne) */
                if (seg == 0) {
                    if (stats.t10_ms < 0 && d.rpm >= 0.1f * sp) stats.t10_ms = t_ms;
                    if (stats.t90_ms < 0 && d.rpm >= 0.9f * sp) stats.t90_ms = t_ms;
                    if (d.rpm > stats.max_rpm) stats.max_rpm = d.rpm;
                    if (t_ms > (int)s_segs[0].ms - 2000) {
                        stats.err_sum += fabsf(sp - d.rpm);
                        stats.err_n++;
                    }
                }

                if (t_ms >= (int)s_segs[seg].ms) {   /* fin du segment */
                    if (seg == 0) {
                        float sp0 = s_segs[0].sp_rpm;
                        float over = 100.0f * (stats.max_rpm - sp0) / sp0;
                        float err = stats.err_n ? 100.0f * stats.err_sum / stats.err_n / sp0 : 0.0f;
                        ESP_LOGW(TAG, "T2.5 : montee 10-90 %% = %d ms | depassement = %.1f %% | "
                                 "erreur finale = %.1f %%  (objectifs < 1000 ms, < 10 %%, < 3 %%)",
                                 (stats.t10_ms >= 0 && stats.t90_ms >= 0) ? stats.t90_ms - stats.t10_ms : -1,
                                 over < 0 ? 0.0f : over, err);
                    }
                    seg++;
                    seg_cycles = 0;
                    if (seg == (int)N_SEGS) {
                        cmd = 0.0f;
                        s_setpoint_rpm = 0.0f;
                        app_state_request(STATE_ARRET, "fin du test PID");
                        ESP_LOGW(TAG, "TEST PID termine");
                    }
                }
            }
        }
#endif
#if MOTOR_TEST_STEPS
        if (step >= 0 && step < (int)N_STEPS) {
            if (!motor_allowed) {
                ESP_LOGW(TAG, "TEST 2.1 abandonne : etat %s", app_state_name(st));
                step = N_STEPS;
            } else {
                cmd = s_steps[step];
                step_cycles++;
                if (step_cycles == MOTOR_STEP_MS / CONTROL_TASK_MS) {   /* fin du palier */
                    sensor_data_t d;
                    sensor_data_get(&d);
                    ESP_LOGI(TAG, "%d;%+.2f;%lu;%.1f;%.3f;%.1f", step, cmd,
                             (unsigned long)lroundf(fabsf(cmd) * MOTOR_DUTY_MAX),
                             d.rpm, d.bus_v, d.current_ma);
                    step++;
                    step_cycles = 0;
                    if (step == (int)N_STEPS) {
                        cmd = 0.0f;
                        app_state_request(STATE_ARRET, "fin du test 2.1");
                        ESP_LOGW(TAG, "TEST 2.1 termine");
                    }
                }
            }
        }
#endif
        /* Regle de securite : hors NORMAL / DEGRADE, le moteur ne recoit jamais de PWM,
         * meme si le relais est deja ouvert (double barriere). */
        motor_set(motor_allowed ? cmd : 0.0f);

        if (have_data) {
            fan_update(d.temp_c);
        }

#if SERVO_TEST
        /* T2.3 : 0 -> 90 -> 180 -> 90 -> 0 ..., un angle toutes les 2 s.
         * Premier mouvement apres 3 s : le pic de courant du servo au demarrage
         * perturbait le scan I2C (adresses fantomes 0x0A, 0x2E, 0x6E). */
        if (cycles > 3000 / CONTROL_TASK_MS && cycles % (2000 / CONTROL_TASK_MS) == 1) {
            static const float angles[] = { 0.0f, 90.0f, 180.0f, 90.0f };
            static int i;
            servo_set_angle(angles[i]);
            i = (i + 1) % 4;
        }
#endif

        if (have_data && cycles % (2000 / CONTROL_TASK_MS) == 0) {
            ESP_LOGI(TAG, "etat %s | duty %+.2f | %.1f tr/min | %.3f V %.1f mA | %.2f C ventilo %s",
                     app_state_name(st), s_duty, d.rpm, d.bus_v, d.current_ma,
                     d.temp_c, s_fan_on ? "ON" : "off");
        }
        vTaskDelayUntil(&last, pdMS_TO_TICKS(CONTROL_TASK_MS));
    }
}
