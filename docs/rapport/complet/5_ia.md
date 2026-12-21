## IA embarquée : maintenance prédictive

### Sur quoi on s'est basé

**L'analyse vibratoire.** En maintenance industrielle, chaque défaut mécanique laisse une signature dans les vibrations d'une machine. Un **balourd** (masse décentrée sur une pièce qui tourne) produit une force qui tourne avec l'arbre, donc une vibration à la fréquence de rotation et à ses multiples, d'autant plus forte que la vitesse est élevée (la force croît avec le carré de la vitesse). Une **surcharge** ou un frottement augmente le couple, donc le courant, et modifie la répartition de l'énergie vibratoire. On lit ces signatures dans le **spectre** des vibrations, obtenu par une **transformée de Fourier rapide (FFT)**.

**Le TinyML.** Plutôt que d'écrire des seuils à la main pour chaque vitesse, on apprend la frontière entre « normal », « balourd » et « surcharge » à partir d'exemples. Le **TinyML** désigne l'apprentissage automatique sur microcontrôleur : de petits modèles, réduits en entiers 8 bits (**quantification**), qui tiennent en quelques dizaines de kilo-octets et répondent en millisecondes.

**L'outil : Edge Impulse.** Cette plateforme en ligne prend des enregistrements étiquetés, calcule les caractéristiques (blocs de traitement du signal), entraîne un réseau de neurones, le quantifie et l'exporte en bibliothèque C++ autonome. Côté carte, les calculs utilisent les bibliothèques optimisées d'Espressif : **ESP-NN** pour le réseau, **esp-dsp** pour la FFT.

### Les pannes provoquées

| Classe | Réalisation sur la maquette |
| --- | --- |
| **normal** | tapis vide, machine propre |
| **balourd** | quatre pièces de monnaie (environ 20 g) collées au bord de la face du rouleau entraîné |
| **surcharge** | une gomme calée sur le tapis, qui le freine |
Tableau : Les trois classes et leur réalisation.

Une quatrième classe, le **desserrage** du moteur, était prévue ; elle a été abandonnée, le moteur étant collé et la panne non reproductible.

![Le balourd : masse fixée au scotch bleu sur le bord du rouleau (en haut, au fond)](images/photo_balourd.jpg 55)

![La surcharge : freins en carton (scotch bleu) en appui sur les extrémités du rouleau](images/photo_surcharge.jpg 60)

### Collecte des données

Les vibrations brutes à 500 Hz ne passent pas par MQTT : ce serait inutilement lourd sur TLS. Un mode **collecte** de la carte, activé par la commande `collect 1` sur le port série, envoie tous les échantillons au PC par l'USB. À 115 200 bauds, des lignes CSV ne passeraient pas ; on envoie donc un paquet toutes les 20 ms (une dizaine d'échantillons) en hexadécimal, avec un numéro et une somme de contrôle.

```c Format des paquets de collecte (main/collect.c)
/* Format d'une ligne :  V,<numero du 1er echantillon>,<n>,<mA>,<tr/min>,<hex>,<cs>
 *   hex : n x 6 octets (X, Y, Z en int16 poids fort d'abord, 16384 = 1 g)
 *   cs  : somme des octets modulo 256, en hexadecimal : detecte une ligne abimee
 * Le PC verifie la somme et la continuite des numeros : une perte se voit. */
```

Le script `collect.py` règle la consigne par une commande signée, attend la stabilisation, puis écrit un fichier CSV au format attendu par Edge Impulse. Résultat : **0 échantillon perdu** sur tous les enregistrements. Le script `split.py` découpe ensuite chaque enregistrement en segments de 10 s, pour qu'Edge Impulse puisse répartir les données entre entraînement et test.

| Séance | Segments | Contenu |
| --- | --- | --- |
| 19 déc. | 270 | 3 classes × 3 vitesses × 5 min |
| 20 déc. midi | 161 | 3 classes, 3 min par vitesse |
| 20 déc., autre pose des pièces | 54 | balourd |
| 20 déc. soir, convoyeur à sa place définitive | 162 | 3 classes |
| 20 déc. soir, convoyeur pendant son déplacement | 54 | normal |
| **Total (modèle 3)** | **701** | |
Tableau : Jeu de données étiqueté.

| Vitesse | Normal | Balourd | Surcharge |
| --- | --- | --- | --- |
| 120 tr/min | 31 mg, 74 mA | 57 mg, 79 mA | 51 mg, 85 mA |
| 150 tr/min | 41 mg, 82 mA | 64 mg, 89 mA | 57 mg, 111 mA |
| 180 tr/min | 56 mg, 91 mA | 75 mg, 98 mA | 69 mg, 131 mA |
Tableau : Vibration verticale (valeur efficace) et courant moyen, séance du 19 décembre.

Ce tableau montre pourquoi les vibrations seules ne suffisent pas : une machine saine à 180 tr/min (56 mg) vibre autant qu'un balourd à 120 tr/min (57 mg). Le **courant et la vitesse** donnés au modèle lèvent cette ambiguïté.

![Spectre vertical des trois classes à 180 tr/min : le balourd ajoute un pic vers 15–25 Hz, la surcharge déplace la bosse principale vers 105 Hz](images/vibrations_spectre.png 80)

![Intensité des vibrations par classe et par vitesse, deux journées](images/vibrations_rms.png 85)

### Le modèle

| Étape | Réglage |
| --- | --- |
| Fenêtre | 1 s (500 échantillons), pas de 0,5 s |
| Entrées | 5 axes entrelacés : accélérations X, Y, Z ; courant ; vitesse |
| Bloc « analyse spectrale » (X, Y, Z) | filtre passe-haut 1 Hz, FFT 256 points, échelle logarithmique, recouvrement, 3 pics, énergies par bande → 399 valeurs |
| Bloc « aplatissement » (courant, vitesse) | moyenne, minimum, maximum, valeur efficace, écart-type, échelle 0,01 → 10 valeurs |
| Réseau | dense : 409 → 20 → 10 → 3 (softmax) |
| Entraînement | 50 cycles, taux d'apprentissage 0,0005 |
| Export | bibliothèque C++, quantifiée en int8, compilateur EON |
Tableau : Configuration du modèle dans Edge Impulse.

![Edge Impulse : réglages d'entraînement et architecture du réseau (409 → 20 → 10 → 3), précision de validation 99,2 %](images/capture_ei_impulse.png 85)

![Edge Impulse : bloc d'analyse spectrale (filtre passe-haut, FFT de 256 points) sur un segment normal à 180 tr/min](images/capture_ei_features.png 85)

![Edge Impulse : test du modèle quantifié int8 (99,41 % sur les données de test)](images/capture_ei_test.png 85)

### Intégration sur la carte

La bibliothèque exportée est placée telle quelle dans un composant ESP-IDF (`components/health_model/`), avec un petit pont C : la tâche de l'IA reste en C, et le C++ d'Edge Impulse est isolé. Des vérifications à la compilation garantissent qu'un nouvel export a bien la même fenêtre, les mêmes axes et les mêmes classes.

```c Pont entre la tâche C et le modèle C++ (components/health_model/ei_bridge.cpp)
/* Si un nouvel export change la fenetre, les axes ou les classes, la compilation s'arrete
 * ici au lieu de produire un modele qui lit les mauvaises valeurs sans rien dire. */
static_assert(EI_CLASSIFIER_RAW_SAMPLE_COUNT == HM_N_SAMPLES, "fenetre du modele != 500");
static_assert(EI_CLASSIFIER_RAW_SAMPLES_PER_FRAME == HM_N_AXES, "axes du modele != 5");
static_assert(EI_CLASSIFIER_LABEL_COUNT == HM_N_LABELS, "classes du modele != 3");

extern "C" int hm_classify(const float *buf, hm_result_t *out)
{
    signal_t sig;
    sig.total_length = EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE;
    sig.get_data = &get_data;
    s_buf = buf;
    ei_impulse_result_t r = {};
    EI_IMPULSE_ERROR err = run_classifier(&sig, &r, false);
    if (err != EI_IMPULSE_OK) return (int)err;
    for (int i = 0; i < HM_N_LABELS; i++) out->p[i] = r.classification[i].value;
    ...
}
```

La tâche de l'IA reproduit exactement le format de la collecte : elle prend les 500 derniers échantillons du tampon circulaire et y associe le courant et la vitesse mesurés aux mêmes instants (un petit historique les garde), pour que le modèle voie en direct ce qu'il a vu à l'entraînement.

**Optimisation.** La première intégration prenait **115 ms** par inférence. Deux causes : les fichiers assembleur d'ESP-NN étaient vides faute d'une option de compilation, et la FFT générique (kissfft) recalculait ses tables de cosinus en double précision à chaque appel, que l'ESP32-S3 ne calcule pas en matériel. En branchant le modèle sur la FFT d'esp-dsp et en activant ESP-NN, l'inférence est tombée à **27 ms** : 25 ms de traitement du signal, 1,4 ms de réseau.

| Mesure | Résultat | Objectif |
| --- | --- | --- |
| Latence d'une inférence | 27 ms (FFT 25 ms, réseau 1,4 ms) | < 50 ms ✅ |
| Taille du réseau | 22 Ko de flash, 1,7 Ko de RAM | – |
| RAM interne restante | 139 Ko (minimum 98 Ko) | > 100 Ko pour TLS ✅ |
| Pile de la tâche IA | 13 Ko restants sur 16 | – |
| Charge du cœur 0 avec l'IA | 7 % pour l'IA | marge ✅ |
Tableau : Performances du modèle sur l'ESP32-S3.

### Indice de santé et action

Le modèle ne commande rien directement. Sa sortie alimente un **indice de santé** : une moyenne glissante exponentielle de `100 × p(normal)`, qui lisse les réponses isolées. L'indice est gelé à l'arrêt, pendant les 2 premières secondes d'un démarrage, et sous 60 tr/min (vitesses non apprises).

```c Indice de santé et passage en mode dégradé (main/ai.c)
bool valid = running && run_win > HI_SETTLE_WIN && f->model_ok && f->rpm > HI_MIN_RPM;
if (valid) {
    raw = 100.0f * f->p[s_normal_idx];
    hi += HI_ALPHA * (raw - hi);           /* moyenne glissante exponentielle */
    warn_n = hi < HI_WARN ? warn_n + 1 : 0;  /* sous 70 */
    bad_n  = hi < HI_BAD  ? bad_n + 1  : 0;  /* sous 40 */
}
health_level_t level = bad_n >= HI_HOLD_WIN  ? HEALTH_MAUVAIS
                     : warn_n >= HI_HOLD_WIN ? HEALTH_ALERTE : HEALTH_OK;

/* L'IA ne fait que DEMANDER NORMAL -> DEGRADE : jamais depuis l'ARRET (relance) */
if (level == HEALTH_MAUVAIS && !collect_active() &&
    app_state_request_if(STATE_NORMAL, STATE_DEGRADE, "indice de sante < 40 pendant 10 s (IA)")) {
    ESP_LOGW(TAG, "indice %.0f : passage en DEGRADE (vitesse limitee)", hi);
}
```

| Niveau | Condition | Effet |
| --- | --- | --- |
| OK | indice ≥ 70 | LED verte |
| ALERTE | indice < 70 pendant 10 s | LED orange clignotante, message de maintenance |
| MAUVAIS | indice < 40 pendant 10 s | mode DÉGRADÉ : 150 tr/min, barrière fermée, Telegram |
Tableau : Niveaux de l'indice de santé.

Mesuré (T5.10) : avec les pièces posées avant le démarrage, **ALERTE au bout de 14 s, DÉGRADÉ au bout de 18,5 s** ; une fois les pièces retirées et la machine relancée, l'indice remonte au-dessus de 94.

### Résultats

#### Le piège du test hors ligne

Dans Edge Impulse, les modèles obtiennent **99 à 100 %** sur leurs données de test. Ce chiffre est trompeur : les segments de test sont voisins de ceux d'entraînement, extraits des mêmes enregistrements. La vraie mesure est faite **en direct, sur une séance que le modèle n'a jamais vue** : un script démarre la machine à chaque vitesse, enregistre, et compte chaque réponse publiée par la carte.

#### Modèle 1, testé le lendemain

| Classe | 120 tr/min | 150 tr/min | 180 tr/min |
| --- | --- | --- | --- |
| Normal | 94 % | 95 % | 83 % |
| Balourd (2e pose) | 47 % | 62 % | 97 % |
| Surcharge | 79 % | 90 % | 91 % |
Tableau : Modèle 1 en direct, séance du 20 décembre midi (total 80 %).

Une première pose des pièces, plus faible, n'était reconnue qu'à 3, 7 et 37 % : le total tombait alors à 58 %. Un balourd faible n'est pas détecté.

![Modèle 1 : matrice de confusion en direct](images/ia_confusion_j2_modele1.png 60)

#### Modèle 2, testé le soir

| Classe | 120 tr/min | 150 tr/min | 180 tr/min | Total |
| --- | --- | --- | --- | --- |
| Normal | 1 % | 75 % | 94 % | 57 % |
| Balourd | 68 % | 41 % | 75 % | 61 % |
| Surcharge | 100 % | 100 % | 100 % | 100 % |
Tableau : Modèle 2 en direct, séance du 20 décembre soir (total 73 %).

![Modèle 2 : matrice de confusion en direct](images/ia_confusion_j2_modele2.png 60)

![Modèle 2 : réponses correctes par vitesse](images/ia_vitesse_j2_modele2.png 80)

#### Lecture des résultats

- **Détecter une panne fonctionne.** Balourd ou surcharge sont reconnus comme une panne dans **1042 cas sur 1043** : la machine aurait ralenti à chaque fois.
- **Nommer la panne est plus difficile.** Le balourd est souvent pris pour une surcharge : les deux augmentent les vibrations.
- **Les fausses pannes** apparaissent quand la machine saine vibre différemment de l'entraînement.

### Diagnostic : un outil de rejeu sur PC

Pour comprendre ces erreurs sans refaire des heures d'essais, le SDK d'Edge Impulse a été compilé sous Windows (Visual Studio). Ce programme rejoue n'importe quel enregistrement à travers n'importe quel modèle. Il **reproduit les réponses de la carte à 3 points près**, ce qui met le firmware hors de cause.

Il a permis une expérience simple : entraîner sur toutes les séances sauf une, et tester sur celle-ci. Résultat : changer les réglages (normalisation, bruit ajouté, moins de cycles, régression logistique) aide peu et pas partout ; **ajouter des séances aide davantage** (sur la séance du midi cachée, la marche normale à 180 tr/min passe de 73 à 93 %, le balourd à 120 tr/min de 50 à 92 %).

### La dérive des données

> **Un modèle appris à un endroit se trompe ailleurs**
> Le soir, le convoyeur a été déplacé sur la table. La machine saine s'est mise à vibrer davantage vers 146 Hz, exactement comme une machine en surcharge : à 120 tr/min, le modèle 2 a répondu « surcharge » 171 fois sur 173, alors que le courant était normal (71 mA). Rien n'était cassé : la résonance de l'ensemble avait changé. En industrie, on recalibre ou on réentraîne un modèle après chaque installation ; c'est ce que montre cet essai.

![Modèle 2, marche normale enregistrée pendant le déplacement du convoyeur (18 h 19) : à comparer avec la marche normale à la position définitive, figure précédente](images/ia_vitesse_j2_modele2_normal_convoyeur_bouge.png 75)

### Le modèle 3

Le modèle 3 est entraîné sur **toutes les séances** (701 segments), y compris la position définitive du convoyeur et une position intermédiaire. Au rejeu, sur un essai jamais vu (tapis décalé), la marche normale passe de 67 à 95 % ; en revanche, il reconnaît moins bien un balourd faible (33 à 63 %). Il est installé sur la carte ; il n'a pas été testé en direct sur une nouvelle séance, faute de temps.

### Limites et pistes

- **Objectif de la fiche non atteint** : 73 à 80 % de bonnes classes sur une nouvelle séance, pour 90 % visés.
- **Capteur** : au-delà de 250 Hz environ, le MPU6050 ne voit plus rien ; un accéléromètre plus rapide (ADXL345) élargirait les défauts visibles.
- **Données** : quatre séances, une seule machine. Plus de séances, à des jours et des positions différentes, et un réentraînement sur site.
- **Méthode** : séparer « panne ou pas » (très fiable ici) de « quelle panne », ou apprendre seulement la marche normale (détection d'anomalie non supervisée), ce qui ne demande pas de provoquer chaque panne.
