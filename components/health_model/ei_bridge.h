#pragma once
/*
 * Pont C -> modele Edge Impulse (lot 5, etape 5.5).
 *
 * Le SDK Edge Impulse est en C++ ; ai.c est en C. Ce pont expose une seule fonction C,
 * hm_classify(), compilee en C++ dans ei_bridge.cpp (extern "C" : nom de symbole sans la
 * « decoration » C++, donc appelable depuis le C).
 *
 * Entree attendue (identique aux CSV d'entrainement) : HM_N_SAMPLES echantillons a 500 Hz,
 * entrelaces dans cet ordre, en unites BRUTES :
 *   ax, ay, az (g), current_ma (mA), speed_rpm (tr/min), ax, ay, az, ...
 * La mise a l'echelle (Flatten x 0,01), le filtre passe-haut et la FFT sont faits par le
 * SDK : ne rien normaliser avant.
 */
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HM_N_SAMPLES   500      /* 1 s a 500 Hz */
#define HM_N_AXES      5        /* ax, ay, az, current_ma, speed_rpm */
#define HM_N_LABELS    3

typedef struct {
    float p[HM_N_LABELS];       /* probabilites, dans l'ordre de hm_label() */
    int best;                   /* indice de la classe la plus probable */
    uint32_t t_dsp_us;          /* temps du traitement (FFT + Flatten) */
    uint32_t t_nn_us;           /* temps du reseau de neurones */
} hm_result_t;

/* buf : HM_N_SAMPLES * HM_N_AXES floats. Retourne 0 si OK, le code d'erreur EI sinon. */
int hm_classify(const float *buf, hm_result_t *out);

/* Nom de la classe i (0 <= i < HM_N_LABELS) : "balourd", "normal", "surcharge". */
const char *hm_label(int i);

#ifdef __cplusplus
}
#endif
