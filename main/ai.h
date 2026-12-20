#pragma once
/*
 * Caracteristiques (features) calculees par ai_task sur chaque fenetre de vibrations
 * (lot 5, etape 5.1). Une fenetre = 512 echantillons a 500 Hz (~1 s), une nouvelle toutes
 * les 500 ms (recouvrement de 50 %).
 */
#include <stdbool.h>
#include <stdint.h>

#define AI_WIN_N      512          /* puissance de 2 pour la FFT : resolution 500/512 = 0,98 Hz */
#define AI_NB_BANDS   6            /* bandes de frequence, voir AI_BAND_EDGES_HZ dans ai.c */

typedef struct {
    uint32_t seq;                  /* numero de la fenetre */
    uint32_t end_sample;           /* numero du dernier echantillon de la fenetre + 1 */
    float rms_g[3];                /* RMS par axe X Y Z, moyenne retiree (g) */
    float peak_g[3];               /* crete |x - moyenne| (g) */
    float crest[3];                /* facteur de crete = crete / RMS (chocs : grand) */
    float band_g[3][AI_NB_BANDS];  /* RMS dans chaque bande de frequence (g) */
    float fpeak_hz[3];             /* frequence du pic principal (hors continu) */
    float apeak_g[3];              /* amplitude de ce pic (g) */
    float current_ma;              /* courant moteur moyen sur la fenetre */
    float rpm;                     /* vitesse moyenne */
    float rpm_err;                 /* vitesse - consigne (moyennes) */
    uint32_t t_feat_us;            /* temps de calcul (fenetre de Hann + 3 FFT + features) */

    /* Modele Edge Impulse (5.5) : sortie sur les 500 derniers echantillons de la fenetre */
    bool  model_ok;                /* false : inference ratee ou pas encore faite */
    float p[3];                    /* probabilites, dans l'ordre de hm_label() */
    int   cls;                     /* indice de la classe la plus probable */
    uint32_t t_prep_us;            /* preparation du tampon */
    uint32_t t_dsp_us;             /* blocs Spectral + Flatten (mesure du SDK) */
    uint32_t t_nn_us;              /* reseau de neurones (mesure du SDK) */
    uint32_t t_inf_us;             /* appel hm_classify complet (T5.6) */
} ai_features_t;

/* Indice de sante (5.7), publie par ai_task a chaque fenetre. */
typedef enum {
    HEALTH_OK = 0,        /* indice >= 70, ou pas encore assez de mesures */
    HEALTH_ALERTE,        /* < 70 depuis 10 s : alerte MQTT, voyant orange clignotant */
    HEALTH_MAUVAIS,       /* < 40 depuis 10 s : DEGRADE demande */
} health_level_t;

typedef struct {
    bool  valid;          /* false : machine a l'arret ou en demarrage, indice gele */
    float hi;             /* indice lisse, 0 a 100 */
    float hi_raw;         /* 100 x p(normal) de la derniere fenetre */
    health_level_t level;
    uint32_t seq;         /* fenetre correspondante */
} ai_health_t;

void ai_get_health(ai_health_t *out);

/* Derniere fenetre calculee (copie). false si aucune encore. */
bool ai_get_features(ai_features_t *out);
