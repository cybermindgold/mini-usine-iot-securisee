/*
 * control_task : regulation de vitesse du convoyeur (fiche, BF1 et section 5.4).
 * Coeur 1, priorite 18, periode 50 ms.
 *
 * Lot 2, etape 2.1 : PWM moteur en boucle ouverte (LEDC 20 kHz, 10 bits) sur le DRV8833,
 *                    et test des paliers pour relever la caracteristique du moteur (T2.1, T2.2).
 * A ajouter       : PID avec anti-windup (2.3-2.4), limite a 50 % en DEGRADE (2.7).
 */
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/ledc.h"
#include "esp_log.h"
#include "esp_timer.h"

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

static float s_duty;   /* derniere commande appliquee, de -1 a +1 */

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

void control_task(void *arg)
{
    ESP_ERROR_CHECK(motor_init());
    motor_set(0.0f);
    ESP_LOGI(TAG, "demarree (coeur %d, priorite %d), PWM %d Hz, 10 bits",
             xPortGetCoreID(), uxTaskPriorityGet(NULL), MOTOR_PWM_FREQ_HZ);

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

    while (1) {
        cycles++;
        machine_state_t st = app_state_get();
        bool motor_allowed = (st == STATE_NORMAL || st == STATE_DEGRADE);

        float cmd = 0.0f;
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

        if (cycles % (2000 / CONTROL_TASK_MS) == 0) {
            sensor_data_t d;
            if (sensor_data_get(&d)) {
                ESP_LOGI(TAG, "etat %s | duty %+.2f | %.1f tr/min | %.3f V %.1f mA",
                         app_state_name(st), s_duty, d.rpm, d.bus_v, d.current_ma);
            }
        }
        vTaskDelayUntil(&last, pdMS_TO_TICKS(CONTROL_TASK_MS));
    }
}
