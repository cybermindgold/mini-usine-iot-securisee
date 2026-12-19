/*
 * Pont C -> modele Edge Impulse : voir ei_bridge.h.
 */
#include <string.h>
#include "ei_bridge.h"
/* Les en-tetes du SDK (code genere) declenchent des avertissements qu'ESP-IDF traite en
 * erreurs : on les coupe pour cet #include seulement, le reste du fichier les garde. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "edge-impulse-sdk/classifier/ei_run_classifier.h"
#pragma GCC diagnostic pop

/* Si un nouvel export change la fenetre, les axes ou les classes, la compilation s'arrete
 * ici au lieu de produire un modele qui lit les mauvaises valeurs sans rien dire. */
static_assert(EI_CLASSIFIER_RAW_SAMPLE_COUNT == HM_N_SAMPLES, "fenetre du modele != 500");
static_assert(EI_CLASSIFIER_RAW_SAMPLES_PER_FRAME == HM_N_AXES, "axes du modele != 5");
static_assert(EI_CLASSIFIER_LABEL_COUNT == HM_N_LABELS, "classes du modele != 3");
static_assert(EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE == HM_N_SAMPLES * HM_N_AXES, "tampon");

/* Le SDK ne recoit pas un tableau mais une fonction qui lui fournit les valeurs par
 * morceaux (signal_t) : utile pour lire depuis une memoire externe ; ici, simple copie. */
static const float *s_buf;

static int get_data(size_t offset, size_t length, float *out)
{
    memcpy(out, s_buf + offset, length * sizeof(float));
    return 0;
}

extern "C" int hm_classify(const float *buf, hm_result_t *out)
{
    signal_t sig;
    sig.total_length = EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE;
    sig.get_data = &get_data;
    s_buf = buf;

    ei_impulse_result_t r = {};
    EI_IMPULSE_ERROR err = run_classifier(&sig, &r, false);   /* false : pas de trace */
    if (err != EI_IMPULSE_OK) {
        return (int)err;
    }
    out->best = 0;
    for (int i = 0; i < HM_N_LABELS; i++) {
        out->p[i] = r.classification[i].value;
        if (out->p[i] > out->p[out->best]) out->best = i;
    }
    out->t_dsp_us = (uint32_t)r.timing.dsp_us;
    out->t_nn_us = (uint32_t)r.timing.classification_us;
    return 0;
}

extern "C" const char *hm_label(int i)
{
    return (i >= 0 && i < HM_N_LABELS) ? ei_classifier_inferencing_categories[i] : "?";
}
