/*
 * ai_task : IA embarquee (fiche, BF3, BF4 et section 6).
 * Coeur 0, priorite 10.
 *
 * Lot 5, etape 5.1 (fait) : toutes les 500 ms, copie des 512 derniers echantillons a 500 Hz
 * (~1 s, recouvrement de 50 %), fenetre de Hann, FFT de 512 points (esp-dsp) sur X, Y, Z,
 * puis caracteristiques : RMS, crete, facteur de crete, energie par bande, pic principal,
 * courant et ecart de vitesse moyens.
 * A ajouter : inference (5.5), indice de sante lisse et decision (5.7).
 *
 * Pourquoi des caracteristiques plutot que les 1536 valeurs brutes : le reseau apprend sur
 * ~40 nombres qui resument la fenetre, il est donc bien plus petit et demande moins de
 * donnees. Signatures attendues : balourd = pic a la frequence de rotation ; desserrage =
 * energie large bande et facteur de crete eleve (chocs) ; surcharge = courant eleve et
 * ecart de vitesse.
 */
#include <math.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_dsp.h"

#include "config.h"
#include "shared.h"
#include "tasks.h"
#include "ai.h"

static const char *TAG = "ai";

#define AI_SUB_MS      50                         /* lecture du courant et de la vitesse */
#define AI_LSB_G       16384.0f                   /* +-2 g */

/* Bornes des bandes (Hz). Rouleau a 180 tr/min = 3 Hz ; moteur avant reducteur ~145 Hz. */
static const float AI_BAND_EDGES_HZ[AI_NB_BANDS + 1] = { 1, 5, 10, 20, 50, 100, 250 };

static float s_hann[AI_WIN_N];
static float s_fft[2 * AI_WIN_N] __attribute__((aligned(16)));   /* complexe : re, im, re, im... */
static vib_sample_t s_win[AI_WIN_N];

static portMUX_TYPE s_feat_mux = portMUX_INITIALIZER_UNLOCKED;
static ai_features_t s_feat;
static bool s_feat_ok;

bool ai_get_features(ai_features_t *out)
{
    portENTER_CRITICAL(&s_feat_mux);
    bool ok = s_feat_ok;
    if (ok) *out = s_feat;
    portEXIT_CRITICAL(&s_feat_mux);
    return ok;
}

/* Un axe : features temporelles, puis spectre d'amplitude et bandes. */
static void axis_features(int axis, ai_features_t *f)
{
    float x[AI_WIN_N];
    float mean = 0.0f;
    for (int i = 0; i < AI_WIN_N; i++) {
        int16_t r = axis == 0 ? s_win[i].x : axis == 1 ? s_win[i].y : s_win[i].z;
        x[i] = r / AI_LSB_G;
        mean += x[i];
    }
    mean /= AI_WIN_N;

    /* Temporel : on retire la moyenne (pesanteur + decalage), il reste la vibration */
    float sq = 0.0f, peak = 0.0f;
    for (int i = 0; i < AI_WIN_N; i++) {
        x[i] -= mean;
        sq += x[i] * x[i];
        if (fabsf(x[i]) > peak) peak = fabsf(x[i]);
    }
    float rms = sqrtf(sq / AI_WIN_N);
    f->rms_g[axis] = rms;
    f->peak_g[axis] = peak;
    f->crest[axis] = rms > 1e-6f ? peak / rms : 0.0f;

    /* Frequentiel : Hann (evite les « fuites » d'un bord de fenetre a l'autre), puis FFT */
    for (int i = 0; i < AI_WIN_N; i++) {
        s_fft[2 * i]     = x[i] * s_hann[i];
        s_fft[2 * i + 1] = 0.0f;
    }
    dsps_fft2r_fc32(s_fft, AI_WIN_N);
    dsps_bit_rev_fc32(s_fft, AI_WIN_N);

    /* Amplitude d'une sinusoide a la raie k : A = 2 |X| / somme(fenetre) = 4 |X| / N
     * (somme d'une fenetre de Hann = N / 2). Puissance dans une bande = somme de A^2 / 2. */
    const float df = (float)VIB_RATE_HZ / AI_WIN_N;
    float band_p[AI_NB_BANDS] = { 0 };
    float best_a = 0.0f;
    int best_k = 0;
    for (int k = 1; k < AI_WIN_N / 2; k++) {
        float re = s_fft[2 * k], im = s_fft[2 * k + 1];
        float a = 4.0f * sqrtf(re * re + im * im) / AI_WIN_N;
        float fk = k * df;
        if (a > best_a) { best_a = a; best_k = k; }
        for (int b = 0; b < AI_NB_BANDS; b++) {
            if (fk >= AI_BAND_EDGES_HZ[b] && fk < AI_BAND_EDGES_HZ[b + 1]) {
                band_p[b] += a * a / 2.0f;
                break;
            }
        }
    }
    for (int b = 0; b < AI_NB_BANDS; b++) {
        f->band_g[axis][b] = sqrtf(band_p[b]);
    }
    f->fpeak_hz[axis] = best_k * df;
    f->apeak_g[axis] = best_a;
}

void ai_task(void *arg)
{
    ESP_ERROR_CHECK(dsps_fft2r_init_fc32(NULL, AI_WIN_N));   /* table des cosinus, une fois */
    dsps_wind_hann_f32(s_hann, AI_WIN_N);
    ESP_LOGI(TAG, "demarree (coeur %d, priorite %d) : fenetre %d echantillons a %d Hz, "
             "toutes les %d ms - modele pas encore charge",
             xPortGetCoreID(), uxTaskPriorityGet(NULL), AI_WIN_N, VIB_RATE_HZ, AI_TASK_MS);

    const int subs_per_win = AI_TASK_MS / AI_SUB_MS;         /* 10 lectures par fenetre */
    float sum_ma = 0.0f, sum_rpm = 0.0f, sum_sp = 0.0f;
    int n_sub = 0;
    uint32_t seq = 0;
    TickType_t last = xTaskGetTickCount();

    while (1) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(AI_SUB_MS));

        /* Courant et vitesse : moyenne sur la demi-seconde ecoulee (une seule lecture
         * serait trop bruitee : le courant ondule avec la PWM et la charge) */
        sensor_data_t d;
        if (sensor_data_get(&d)) {
            sum_ma += d.current_ma;
            sum_rpm += d.rpm;
            sum_sp += control_get_setpoint_rpm();
            n_sub++;
        }
        static int sub = 0;
        if (++sub < subs_per_win) continue;
        sub = 0;

        ai_features_t f = { 0 };
        if (vib_ring_latest(s_win, AI_WIN_N, &f.end_sample) != AI_WIN_N) {
            continue;                                         /* pas encore 1 s de donnees */
        }
        int64_t t0 = esp_timer_get_time();
        for (int axis = 0; axis < 3; axis++) {
            axis_features(axis, &f);
        }
        if (n_sub > 0) {
            f.current_ma = sum_ma / n_sub;
            f.rpm = sum_rpm / n_sub;
            f.rpm_err = (sum_rpm - sum_sp) / n_sub;
        }
        sum_ma = sum_rpm = sum_sp = 0.0f;
        n_sub = 0;
        f.t_feat_us = (uint32_t)(esp_timer_get_time() - t0);
        f.seq = ++seq;

        portENTER_CRITICAL(&s_feat_mux);
        s_feat = f;
        s_feat_ok = true;
        portEXIT_CRITICAL(&s_feat_mux);

        if (seq % 10 == 0) {                                  /* trace toutes les 5 s */
            ESP_LOGI(TAG, "#%lu RMS %.4f %.4f %.4f g | crete Z %.3f g (x%.1f) | pic X %.1f Hz "
                          "Y %.1f Hz Z %.1f Hz (%.4f g) | %.0f mA %.0f tr/min (ecart %+.0f) | %lu us",
                     (unsigned long)f.seq, f.rms_g[0], f.rms_g[1], f.rms_g[2],
                     f.peak_g[2], f.crest[2], f.fpeak_hz[0], f.fpeak_hz[1], f.fpeak_hz[2],
                     f.apeak_g[2], f.current_ma, f.rpm, f.rpm_err, (unsigned long)f.t_feat_us);
            ESP_LOGI(TAG, "   bandes Z (g) : 1-5 %.4f | 5-10 %.4f | 10-20 %.4f | 20-50 %.4f | "
                          "50-100 %.4f | 100-250 %.4f",
                     f.band_g[2][0], f.band_g[2][1], f.band_g[2][2],
                     f.band_g[2][3], f.band_g[2][4], f.band_g[2][5]);
        }
    }
}
