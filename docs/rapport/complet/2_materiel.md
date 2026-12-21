## Capteurs : choix et intégration

### Plan de câblage

| Fonction | GPIO | Composant | Remarque |
| --- | --- | --- | --- |
| I2C SDA / SCL | 8 / 9 | MPU6050, INA226, OLED | 400 kHz, bus partagé par trois composants |
| 1-Wire | 10 | DS18B20 | résistance de tirage 4,7 kΩ vers 3,3 V |
| Codeur de vitesse | 11 | HC-020K | alimenté en 3,3 V (broches non tolérantes au 5 V) |
| PWM moteur A / B | 4 / 5 | DRV8833 (AIN1, AIN2) | 20 kHz, 10 bits |
| Servo | 6 | SG90 | 50 Hz, 14 bits |
| Relais | 7 | module relais | actif à l'état haut, contact ouvert au repos |
| Buzzer | 12 | buzzer actif | bips saccadés en alarme |
| LED verte, rouge, orange | 13, 14, 17 | LED + 220 Ω | état de la machine |
| Arrêt d'urgence | 15 | bouton | tirage interne, actif bas, interruption |
| Ventilateur | 16 | module L9110 (INA) | INB relié à la masse |
| Acquittement | 18 | bouton | tirage interne, actif bas |
Tableau : Affectation des broches de l'ESP32-S3.

Les broches 26 à 37 (flash et PSRAM octale), 0, 3, 45, 46 (configuration au démarrage) et 19, 20 (USB) sont évitées. Le bus I2C est créé une seule fois au démarrage, avant les tâches.

![La carte ESP32-S3-N16R8 sur la breadboard, au centre du câblage des capteurs et des actionneurs](images/photo_cablage.jpg 70)

### Accéléromètre MPU6050 : les vibrations

**Principe.** Le MPU6050 contient un accéléromètre et un gyroscope MEMS sur trois axes. Seul l'accéléromètre sert à l'IA : une masse décentrée ou un frottement fait vibrer le moteur, et ces vibrations se lisent en g.

**Pourquoi lui.** Il est peu coûteux, sur un bus I2C déjà présent, et surtout il possède une **mémoire FIFO** interne de 1024 octets : il échantillonne seul à cadence fixe, et l'ESP32 vient vider cette mémoire toutes les 20 ms. On obtient ainsi 500 échantillons par seconde, réguliers, sans dépendre de l'ordonnancement des tâches. Sa limite : un filtre interne d'environ 260 Hz, qui ne permet pas de voir les défauts de roulement à haute fréquence.

**Intégration.** Le module est collé à la colle chaude contre le boîtier du moteur : posé sur la breadboard, il ne voyait que 4 à 7 mg de vibrations ; collé sur le moteur, dix fois plus. Au démarrage, la carte immobile fait 200 mesures pour calculer les décalages de l'accéléromètre et du gyroscope.

```c Configuration de la FIFO du MPU6050 à 500 Hz (main/sensors.c)
/* CONFIG = 1 : filtre ~184 Hz, gyroscope interne a 1 kHz
 * SMPLRT_DIV = 1 : 1 kHz / (1 + 1) = 500 Hz
 * FIFO_EN = 0x08 : seulement l'accelerometre (6 octets par echantillon) */
esp_err_t err = write_reg8(s_mpu, MPU_REG_CONFIG, 0x01);
if (err == ESP_OK) err = write_reg8(s_mpu, MPU_REG_SMPLRT_DIV, 0x01);
if (err == ESP_OK) err = write_reg8(s_mpu, MPU_REG_USER_CTRL, 0x04);    /* vider */
if (err == ESP_OK) err = write_reg8(s_mpu, MPU_REG_FIFO_EN, 0x08);
if (err == ESP_OK) err = write_reg8(s_mpu, MPU_REG_USER_CTRL, 0x40);    /* activer */
```

Un piège a été rencontré : un compteur de FIFO qui n'est pas un multiple de 6 n'est pas une erreur, mais une lecture tombée pendant l'écriture d'un échantillon. Le traiter comme un débordement produisait cinq fausses alertes par minute ; on ne lit plus que les échantillons complets, et les octets en cours restent pour le cycle suivant.

![Le MPU6050 (à droite) fixé sur le bâti du moteur ; à gauche, le codeur HC-020K au-dessus du motoréducteur jaune](images/photo_mpu_moteur.jpg 60)

### Courant et tension : INA226

**Principe.** L'INA226 mesure la tension aux bornes d'une résistance de 0,1 Ω placée sur l'alimentation du moteur (courant), et la tension d'alimentation, avec un convertisseur 16 bits.

**Pourquoi lui.** Le courant est l'image du couple : une surcharge le fait monter (de 91 à 131 mA à 180 tr/min). La tension révèle une alimentation absente ou vide : c'est elle qui a permis de diagnostiquer la mise en veille de la batterie USB.

**Intégration.** Le registre de calibration vaut 512, pour un courant à 0,1 mA par unité ; la tension est à 1,25 mV par unité. La lecture de deux registres de 16 bits prend moins d'une milliseconde. Le module est placé après le relais : tension nulle à l'arrêt, ce qui est normal.

![Le module INA226 (WCMCU-226), fixé sur la tour du ventilateur](images/photo_ina226.jpg 45)

### Vitesse : codeur optique HC-020K

**Principe.** Une fourche optique voit passer les 20 fentes d'un disque monté sur l'axe du rouleau : une impulsion par fente.

**Pourquoi lui, et comment.** Compter les impulsions toutes les 20 ms ne marche pas à cette vitesse (0 ou 1 impulsion par fenêtre). On **chronomètre** donc le temps entre deux fentes, avec une interruption et l'horloge de l'ESP32 précise à la microseconde, et on moyenne sur un tour complet, ce qui gomme les défauts de découpe du disque.

Le comparateur du module, sans hystérésis, oscille quand le bord d'une fente s'arrête dans le faisceau : on lisait 800 à 1500 tr/min avec un rouleau immobile. Deux règles le filtrent : un écart de moins de 5 ms (plus de 600 tr/min) n'est pas une vraie fente, et l'écart est mesuré depuis le dernier front reçu, parasite compris, si bien qu'une oscillation continue ne produit jamais de mesure valide.

![Le codeur optique HC-020K monté à côté du motoréducteur (jaune), face au disque à fentes](images/photo_hc020k.jpg 55)

### Température : DS18B20

**Principe.** Capteur numérique étalonné en usine, sur un bus 1-Wire, avec une résolution de 1/16 °C.

**Intégration.** Une conversion bloque environ 800 ms : elle est isolée dans une tâche de basse priorité, pour ne pas casser la période de 20 ms des autres capteurs. Le bus 1-Wire est généré par le périphérique RMT de l'ESP32. Une valeur absente (sonde débranchée) met le ventilateur en marche par précaution ; la section 6 décrit la reprise automatique ajoutée après un incident.

### Validation des capteurs

| Test | Mesure | Résultat |
| --- | --- | --- |
| T1.1 scan I2C | adresses présentes | 0x3C (OLED), 0x40 (INA226), 0x68 (MPU6050) ✅ |
| T1.6 identité INA226 | registres fabricant et puce | 0x5449 (« TI ») et 0x2260 ✅ |
| MPU6050 | registre d'identité ; carte immobile après calibration | 0x68 ; 1,00 g sur Z, environ 0 °/s ✅ |
| DS18B20 | température ambiante, puis pincé entre les doigts | 20,6 °C, monte, pas de 1/16 °C ✅ |
| T5.1 vibrations | échantillons reçus en 10 s | 5002 à 5023 (500 Hz), 0 débordement ✅ |
| Codeur | clignotements par tour | 20 ✅ (après recentrage du disque) |
Tableau : Validation des capteurs.

![Moniteur série au démarrage (journal réel du 21/12) : tâches lancées, scan I2C et identité des capteurs ; 0x31 est une adresse fantôme due à un faux contact](images/capture_moniteur_demarrage.png 85)

Une adresse fantôme apparaît parfois au scan I2C (environ deux démarrages sur dix) : signe d'un faux contact sur les fils du bus, sans effet sur le fonctionnement mais à surveiller.

## Actionneurs et commande

### Moteur et pont en H DRV8833

Le moteur à courant continu à réducteur (type TT, 3 à 6 V) est commandé par un pont en H DRV8833 : deux signaux PWM à 20 kHz (inaudibles), dont l'un reste à zéro selon le sens. Le relais, placé en amont, coupe son alimentation : sans ordre de l'ESP32, il est ouvert (**sécurité positive**).

Un essai par paliers de rapport cyclique (T2.1, T2.2) a caractérisé le moteur, tapis en place :

| Rapport cyclique | Vitesse | Courant |
| --- | --- | --- |
| 50 à 70 % | 0 tr/min (moteur calé) | 26 à 121 mA |
| 75 % | 145 tr/min | 77 mA |
| 80 % | 174 tr/min | – |
| 90 % | 245 tr/min | – |
| 100 % | 300 tr/min | 159 mA |
| −75 % / −100 % | 141 / 345 tr/min (sens inverse) | – |
Tableau : Caractéristique du moteur (essai du 11 décembre).

Deux enseignements : le moteur ne démarre qu'entre 70 et 75 % (**zone morte** due au frottement statique), et une fois lancé, son courant baisse.

![Le module DRV8833 (double pont en H) : entrées AIN1/AIN2 vers l'ESP32, sorties AO1/AO2 vers le moteur](images/photo_drv8833.jpg 50)

### Régulation PID

Le PID calcule un effort `u` entre 0 et 1, converti en rapport cyclique `0,70 + 0,30 × u` pour sauter la zone morte. La dérivée est calculée sur la mesure (pas de pic quand la consigne change) et l'intégrale est bornée (anti-emballement).

```c Régulateur PID avec anti-emballement (components/pid/pid.c)
float pid_update(pid_ctrl_t *p, float setpoint, float meas, float dt)
{
    float e = setpoint - meas;

    /* I : accumule, puis borne (anti-windup) */
    p->integ += p->ki * e * dt;
    p->integ = clampf(p->integ, p->out_min, p->out_max);

    /* D : sur la mesure ; nulle au 1er appel pour eviter un pic */
    float d = p->has_prev ? (meas - p->prev_meas) / dt : 0.0f;
    p->prev_meas = meas;
    p->has_prev = true;

    return clampf(p->kp * e + p->integ - p->kd * d, p->out_min, p->out_max);
}
```

Réglage : un correcteur proportionnel seul (Kp = 0,004) laissait un écart de 80 tr/min (100 mesurés pour 180 demandés, commande bloquée à 80 %). L'ajout de l'intégrale (Ki = 0,003) l'annule : **180 tr/min atteints en 4 s environ, ±15 tr/min** en régime établi. La consigne se règle de 0 à 300 tr/min depuis Node-RED.

![Vitesse et consigne dans Grafana après un START](images/capture_grafana_pid.png 85)

### Ventilateur

Le module ventilateur (pont L9110 intégré) est commandé en tout ou rien, avec une **hystérésis** : marche au-dessus de 35 °C, arrêt sous 32 °C. Un seul seuil le ferait s'allumer et s'éteindre sans cesse autour de 35 °C. Sonde absente pendant 3 s : marche par précaution. Il est alimenté avant le relais, pour refroidir même moteur coupé.

```c Ventilateur avec hystérésis et repli sur sonde perdue (main/control.c)
if (isnan(temp_c)) {
    if (++nan_cycles >= FAN_NAN_CYCLES) on = true;      /* 3 s sans mesure */
} else {
    nan_cycles = 0;
    if (!s_fan_on && temp_c >= FAN_ON_C)      on = true;   /* 35 C */
    else if (s_fan_on && temp_c <= FAN_OFF_C) on = false;  /* 32 C */
}
```

Mesuré au sèche-cheveux (T2.4) : marche à **35,3 °C**, arrêt à **32,0 °C**, marche 3 s après le débranchement de la sonde.

**Limite constatée (21 décembre).** La commande est vérifiée : au-dessus de 35 °C, puis lorsque la sonde est débranchée, la carte publie `fan = true` et met la broche 16 à 1 (ordre donné 3 s après la perte de la sonde). Mais le petit moteur du ventilateur ne démarre pas seul : il frémit, puis tourne normalement dès qu'on lance l'hélice à la main. La batterie fournit 4,3 à 4,7 V, dont environ 1 V est perdu dans le pont L9110 : il reste à peine 3,5 V, ce qui ne suffit pas à vaincre le frottement au démarrage. Le logiciel n'y peut rien (commande déjà au maximum) ; la correction est matérielle : une alimentation 5 V séparée pour le module, ou, sur une vraie machine, un ventilateur 12 V commandé par transistor.

### Barrière d'alimentation (servomoteur)

Un servomoteur SG90 porte un bras au-dessus du tapis. Il est piloté par une impulsion répétée toutes les 20 ms (50 Hz), dont la largeur fixe l'angle : 0,5 ms pour 0°, 1,5 ms pour 90°, 2,5 ms pour 180°. La barrière est **ouverte (0°) en NORMAL** et **fermée (90°) dans tous les autres états** : on ne charge pas une machine malade ou arrêtée.

```c Barrière pilotée par l'état de la machine (main/control.c)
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
    } else if (release_at && cycles >= release_at) {
        release_at = 0;
        control_servo_off();             /* plus d'impulsion : le servo ne force plus */
    }
}
```

Le servo n'est alimenté que 0,6 s par mouvement, puis relâché. Un essai où il tenait sa position en permanence a montré pourquoi : il vibre alors à 27 Hz, et la vibration verticale au repos passe de 0,004 à 0,15 g, **plus qu'un balourd**. L'IA ne pourrait plus juger.

![La barrière fermée, bras en travers du tapis](images/photo_barriere.jpg 55)

### Interface opérateur

- **Écran OLED** 128 × 64 : état (en négatif en ALARME), vitesse, consigne, commande, tension et courant, température et ventilateur, indice de santé et classe de l'IA, état du réseau. Police 5 × 7 intégrée au firmware.
- **Trois LED** : verte en NORMAL, verte et orange clignotante en alerte de santé, orange en DÉGRADÉ, rouge en ALARME, rouge clignotante à l'ARRÊT.
- **Buzzer** : bips saccadés en ALARME.
- **Boutons** : arrêt d'urgence et acquittement, lus par la tâche de sécurité.

![Écran OLED : état, vitesse, consigne, commande, tension et courant, température, santé et réseau (machine à l'arrêt)](images/photo_oled.jpg 55)
