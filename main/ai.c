/*
 * ai_task : IA embarquee (fiche, BF3, BF4 et section 6).
 * Coeur 0, priorite 10.
 *
 * Lot 5, etape 5.1 (fait) : toutes les 500 ms, copie des 512 derniers echantillons a 500 Hz
 * (~1 s, recouvrement de 50 %), fenetre de Hann, FFT de 512 points (esp-dsp) sur X, Y, Z,
 * puis caracteristiques : RMS, crete, facteur de crete, energie par bande, pic principal,
 * courant et ecart de vitesse moyens.
 * Etape 5.5 : en plus, inference du modele Edge Impulse (components/health_model) sur les
 * 500 derniers echantillons de la meme fenetre, voir fill_model_input().
 * Etape 5.7 : indice de sante lisse et decision, voir health_update(). L'IA ne peut que
 * RALENTIR la machine (NORMAL -> DEGRADE), jamais l'arreter ni declencher l'ALARME : un
 * modele peut se tromper, la securite reste aux regles simples de safety.c.
 *
 * Pourquoi des caracteristiques plutot que les 1536 valeurs brutes : le reseau apprend sur
 * ~40 nombres qui resument la fenetre, il est donc bien plus petit et demande moins de
 * donnees. Signatures attendues : balourd = pic a la frequence de rotation ; surcharge = courant eleve et
 * ecart de vitesse. (Desserrage abandonne : moteur colle, panne non reproductible.)
 */
#include <math.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_dsp.h"

#include "config.h"
#include "shared.h"
#include "tasks.h"
#include "ai.h"
#include "ei_bridge.h"
#include "app_state.h"

static const char *TAG = "ai";

#define AI_SUB_MS      20                         /* lecture du courant et de la vitesse :
                                                     meme cadence que la collecte (collect.c) */
#define AI_HIST_N      64                         /* 64 x 20 ms = 1,28 s > fenetre du modele */
#define AI_LSB_G       16384.0f                   /* +-2 g */

/* Bornes des bandes (Hz). Rouleau a 180 tr/min = 3 Hz ; moteur avant reducteur ~145 Hz. */
static const float AI_BAND_EDGES_HZ[AI_NB_BANDS + 1] = { 1, 5, 10, 20, 50, 100, 250 };

static float s_hann[AI_WIN_N];
static float s_fft[2 * AI_WIN_N] __attribute__((aligned(16)));   /* complexe : re, im, re, im... */
static vib_sample_t s_win[AI_WIN_N];

/* Historique des lectures courant/vitesse. tot = vib_ring_total() au moment de la lecture :
 * la lecture vaut pour tous les echantillons arrives avant (numero < tot), comme dans la
 * collecte, ou chaque paquet d'echantillons recoit la lecture faite au moment de l'envoi. */
typedef struct { uint32_t tot; float ma, rpm; } ai_hist_t;
static ai_hist_t s_hist[AI_HIST_N];
static int s_hist_head;                           /* prochaine case a ecrire */
static int s_hist_n;                              /* cases remplies (<= AI_HIST_N) */

/* Entree du modele : 500 x (ax, ay, az, mA, tr/min), unites brutes (g, mA, tr/min) comme
 * dans les CSV d'entrainement. 10 Ko : statique, pas sur la pile. */
static float s_in[HM_N_SAMPLES * HM_N_AXES];

/* ---- Indice de sante (5.7) ---- */
#define HI_ALPHA       0.1f                       /* lissage : constante de temps ~10 fenetres = 5 s */
#define HI_WARN        70.0f
#define HI_BAD         40.0f
#define HI_HOLD_WIN    (10000 / AI_TASK_MS)       /* 10 s = 20 fenetres consecutives */
#define HI_SETTLE_WIN  (2000 / AI_TASK_MS)        /* fenetres ignorees apres un demarrage */
#define HI_MIN_RPM     60.0f                      /* en dessous : pas de mesure (modele non appris) */

static int s_normal_idx = -1;                     /* rang de « normal » dans les sorties */
static portMUX_TYPE s_health_mux = portMUX_INITIALIZER_UNLOCKED;
static ai_health_t s_health = { .hi = 100.0f };

void ai_get_health(ai_health_t *out)
{
    portENTER_CRITICAL(&s_health_mux);
    *out = s_health;
    portEXIT_CRITICAL(&s_health_mux);
}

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

static void hist_push(uint32_t tot, float ma, float rpm)
{
    s_hist[s_hist_head] = (ai_hist_t){ tot, ma, rpm };
    s_hist_head = (s_hist_head + 1) % AI_HIST_N;
    if (s_hist_n < AI_HIST_N) s_hist_n++;
}

/* Remplit s_in avec les HM_N_SAMPLES derniers echantillons de s_win (qui se termine au
 * numero end - 1). Chaque echantillon recoit la premiere lecture faite APRES son arrivee
 * (tot > numero), exactement comme collect.c. Les lectures et les echantillons sont tous
 * deux ranges par ordre croissant : un seul curseur j qui avance suffit. */
static void fill_model_input(uint32_t end)
{
    const int skip = AI_WIN_N - HM_N_SAMPLES;         /* 12 premiers echantillons ignores */
    int oldest = (s_hist_head - s_hist_n + AI_HIST_N) % AI_HIST_N;
    int j = 0;                                         /* rang dans l'historique, 0 = plus ancien */
    for (int i = 0; i < HM_N_SAMPLES; i++) {
        uint32_t num = end - HM_N_SAMPLES + i;         /* numero de l'echantillon */
        while (j < s_hist_n - 1 &&
               (int32_t)(s_hist[(oldest + j) % AI_HIST_N].tot - num) <= 0) {
            j++;                                       /* cette lecture est arrivee avant lui */
        }
        const ai_hist_t *h = &s_hist[(oldest + j) % AI_HIST_N];
        const vib_sample_t *v = &s_win[skip + i];
        float *o = &s_in[i * HM_N_AXES];
        o[0] = v->x / AI_LSB_G;
        o[1] = v->y / AI_LSB_G;
        o[2] = v->z / AI_LSB_G;
        o[3] = h->ma;
        o[4] = h->rpm;
    }
}

/* Une fenetre : mise a jour de l'indice, puis decision. */
static void health_update(const ai_features_t *f)
{
    static int run_win;                    /* fenetres depuis que la machine tourne */
    static int warn_n, bad_n;              /* fenetres consecutives sous 70 / sous 40 */
    static float hi = 100.0f, raw = 100.0f;

    machine_state_t st = app_state_get();
    bool running = (st == STATE_NORMAL || st == STATE_DEGRADE);
    if (!running) {
        run_win = warn_n = bad_n = 0;      /* a l'arret : indice gele, compteurs remis a 0 */
    } else {
        run_win++;
    }
    if (run_win == 1) hi = 100.0f;         /* chaque demarrage repart de « sain » */

    bool valid = running && run_win > HI_SETTLE_WIN && f->model_ok && f->rpm > HI_MIN_RPM;
    if (valid) {
        raw = 100.0f * f->p[s_normal_idx];
#if AI_TEST_FORCE_HI0
        raw = 0.0f;                        /* T5.11 */
#endif
        hi += HI_ALPHA * (raw - hi);       /* moyenne glissante exponentielle */
        warn_n = hi < HI_WARN ? warn_n + 1 : 0;
        bad_n  = hi < HI_BAD  ? bad_n + 1  : 0;
    }
    health_level_t level = bad_n >= HI_HOLD_WIN  ? HEALTH_MAUVAIS
                         : warn_n >= HI_HOLD_WIN ? HEALTH_ALERTE : HEALTH_OK;

    if (level == HEALTH_MAUVAIS && !collect_active() &&
        app_state_request_if(STATE_NORMAL, STATE_DEGRADE, "indice de sante < 40 pendant 10 s (IA)")) {
        ESP_LOGW(TAG, "indice %.0f : passage en DEGRADE (vitesse limitee)", hi);
    }

    portENTER_CRITICAL(&s_health_mux);
    s_health = (ai_health_t){ valid, hi, raw, level, f->seq };
    portEXIT_CRITICAL(&s_health_mux);
}

void ai_task(void *arg)
{
    ESP_ERROR_CHECK(dsps_fft2r_init_fc32(NULL, AI_WIN_N));   /* table des cosinus, une fois */
    dsps_wind_hann_f32(s_hann, AI_WIN_N);
    for (int i = 0; i < HM_N_LABELS; i++) {
        if (strcmp(hm_label(i), "normal") == 0) s_normal_idx = i;
    }
    if (s_normal_idx < 0) {                /* export sans classe « normal » : pas d'indice */
        ESP_LOGE(TAG, "classe « normal » absente du modele : indice de sante desactive");
    }
    ESP_LOGI(TAG, "demarree (coeur %d, priorite %d) : fenetre %d echantillons a %d Hz, "
             "toutes les %d ms - modele : %s / %s / %s",
             xPortGetCoreID(), uxTaskPriorityGet(NULL), AI_WIN_N, VIB_RATE_HZ, AI_TASK_MS,
             hm_label(0), hm_label(1), hm_label(2));

    const int subs_per_win = AI_TASK_MS / AI_SUB_MS;         /* 25 lectures par fenetre */
    float last_ma = 0.0f, last_rpm = 0.0f;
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
            last_ma = d.current_ma;
            last_rpm = d.rpm;
        }
        static int sub = 0;
        if (++sub < subs_per_win) {
            hist_push(vib_ring_total(), last_ma, last_rpm);
            continue;
        }
        sub = 0;

        ai_features_t f = { 0 };
        bool full = vib_ring_latest(s_win, AI_WIN_N, &f.end_sample) == AI_WIN_N;
        /* La lecture de ce tour vaut jusqu'au dernier echantillon copie (end_sample) */
        hist_push(full ? f.end_sample : vib_ring_total(), last_ma, last_rpm);
        if (!full) {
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

        /* Inference (5.5). On mesure nous-memes l'appel complet (T5.6) ; le SDK donne en
         * plus la part DSP et la part reseau. */
        int64_t t1 = esp_timer_get_time();
        fill_model_input(f.end_sample);
        int64_t t2 = esp_timer_get_time();
        hm_result_t r;
        int err = hm_classify(s_in, &r);
        int64_t t3 = esp_timer_get_time();
        f.t_prep_us = (uint32_t)(t2 - t1);
        f.t_inf_us = (uint32_t)(t3 - t2);
        if (err == 0) {
            f.model_ok = true;
            memcpy(f.p, r.p, sizeof(f.p));
            f.cls = r.best;
            f.t_dsp_us = r.t_dsp_us;
            f.t_nn_us = r.t_nn_us;
        } else if (seq % 10 == 0) {
            ESP_LOGW(TAG, "hm_classify : erreur %d", err);
        }

        if (s_normal_idx >= 0) health_update(&f);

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
            if (f.model_ok) {
                ESP_LOGI(TAG, "   modele : %s (%s %.2f | %s %.2f | %s %.2f) | prep %lu us, "
                              "DSP %lu us, NN %lu us, total %lu us",
                         hm_label(f.cls), hm_label(0), f.p[0], hm_label(1), f.p[1],
                         hm_label(2), f.p[2], (unsigned long)f.t_prep_us,
                         (unsigned long)f.t_dsp_us, (unsigned long)f.t_nn_us,
                         (unsigned long)f.t_inf_us);
            }
            ai_health_t h;
            ai_get_health(&h);
            static const char *const LVL[] = { "ok", "ALERTE", "MAUVAIS" };
            ESP_LOGI(TAG, "   sante : indice %.0f (brut %.0f) %s%s", h.hi, h.hi_raw,
                     LVL[h.level], h.valid ? "" : " - gele (arret ou demarrage)");
            if (seq % 60 == 0) {                              /* memoire toutes les 30 s (T5.7) */
                ESP_LOGI(TAG, "   RAM interne libre %u Ko (min %u Ko), pile ai restante %u o",
                         (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                         (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
                         (unsigned)uxTaskGetStackHighWaterMark(NULL));
            }
        }
    }
}
