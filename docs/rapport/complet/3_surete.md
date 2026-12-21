## Sûreté de fonctionnement et temps réel

### Principe : la sécurité d'abord, localement

La sécurité des personnes et de la machine est confiée à une tâche dédiée, la plus prioritaire du système (24), sur le cœur temps réel, exécutée toutes les 10 ms. Elle ne dépend ni du réseau, ni de l'IA, ni de l'écran. Son principe : **couper d'abord, journaliser ensuite**.

```c Boucle de la tâche de sécurité (main/safety.c)
while (1) {
    esp_task_wdt_reset();
    bool estop_pressed = gpio_get_level(PIN_ESTOP) == 0;
    bool ack_pressed   = gpio_get_level(PIN_ACK_BUTTON) == 0;
    estop_count = estop_pressed ? estop_count + 1 : 0;
    ack_count   = ack_pressed   ? ack_count + 1   : 0;

    if (estop_count == DEBOUNCE_TICKS) {
        relay_set(false);  /* couper d'abord, journaliser ensuite */
        app_state_request(STATE_ALARME, "arret d'urgence");
    }
    if (ack_count == DEBOUNCE_TICKS) {
        if (estop_pressed) {
            /* on n'acquitte pas tant que la cause est encore la */
        } else {
            app_state_acknowledge();
        }
    }
    check_faults(app_state_get());          /* surintensite, blocage, surchauffe... */

    machine_state_t s = app_state_get();
    relay_set(s == STATE_NORMAL || s == STATE_DEGRADE);
    vTaskDelayUntil(&last, pdMS_TO_TICKS(SAFETY_TASK_MS));
}
```

### Défauts surveillés

| Défaut | Seuil | Réaction |
| --- | --- | --- |
| Arrêt d'urgence | appui confirmé sur 3 lectures (GPIO 15) | ALARME, relais ouvert |
| Surintensité | courant > 250 mA pendant 200 ms | ALARME |
| Moteur bloqué ou capteur de vitesse en panne | commande ≥ 75 % et 0 tr/min pendant 1 s | ALARME |
| Surchauffe | température > 60 °C | ALARME |
| Sous-tension | tension < 2,5 V pendant 300 ms, relais fermé | ALARME |
| Mesures figées | dernière mesure vieille de plus de 100 ms | ALARME |
| INA226 muet | lectures en erreur répétées | ALARME |
Tableau : Défauts détectés par la tâche de sécurité.

Les seuils ont été ajustés sur la maquette : la sous-tension à 3,5 V se déclenchait au démarrage (3,1 V mesurés pendant l'appel de courant), elle a été descendue à 2,5 V. Les durées ignorent les pics normaux, comme l'appel de courant au démarrage.

La sortie de l'ALARME exige un **acquittement au bouton de la machine**, refusé tant que l'arrêt d'urgence est enfoncé ; aucune commande réseau ne peut relancer une machine en défaut.

### Chien de garde

Les tâches temps réel s'inscrivent auprès du chien de garde matériel (*task watchdog*) et le réarment à chaque tour. Si l'une d'elles reste bloquée plus d'une seconde, la carte redémarre : le relais s'ouvre et la machine revient à l'ARRÊT, l'état le plus sûr. La cause du dernier redémarrage est publiée sur le réseau à la reconnexion.

### Mesures temps réel

| Mesure | Résultat | Objectif | Test |
| --- | --- | --- | --- |
| Arrêt d'urgence → relais coupé | **24,6 ms et 26,8 ms** (2 essais) | < 50 ms (feuille de route), < 100 ms (fiche) | T2.7 |
| Période de `sensor_task` (20 ms), IA active | écart maximal **0,45 ms**, moyenne 9 µs, 0 retard > 1 ms sur environ 4 500 cycles | < 1 ms | T1.12, T5.8 |
| Durée d'une acquisition complète | 7 à 9 ms au pire (3 ms en moyenne) | < 20 ms | T1.12 |
| Charge du cœur 1 (temps réel) | **6 %** | < 50 % | T7.2 |
| Charge du cœur 0 (services, IA) | **12 %** au repos | marge | T7.2 |
| Inférence de l'IA | 27 ms toutes les 500 ms | < 50 ms | T5.6 |
Tableau : Mesures de temps réel.

L'arrêt d'urgence n'a été chronométré que deux fois sur les dix prévues : c'est une limite de ce rapport, mais les deux valeurs sont quatre fois sous l'objectif de la fiche.

![Rapport de la tâche perf (journal réel) : charge des deux cœurs et temps d'inférence de l'IA](images/capture_perf_t712.png 85)

### Un problème résolu : l'inversion de priorité

> **Symptôme**
> Avec l'IA active, la tâche des capteurs, deuxième plus prioritaire du système, prenait 2 à 7 retards de 3 à 15 ms toutes les 10 secondes, et sa lecture des capteurs durait parfois 35 ms au lieu de 3. Les vibrations n'étaient pas perdues (la FIFO du MPU6050 les gardait), mais l'objectif de régularité (écart < 1 ms) était manqué.

**Démarche.** Deux hypothèses ont été testées avant la bonne, chacune par une mesure :

1. La tâche écrivait elle-même ses lignes de journal sur le port série : 140 caractères prennent environ 12 ms à 115 200 bauds. Le journal a été sorti de la boucle temps réel (confié à la tâche `perf`) ; les retards ont persisté.
2. L'écran envoyait ses huit lignes d'affilée sur le bus I2C, environ 24 ms. Une pause de 5 ms a été ajoutée entre les lignes ; les retards ont encore persisté.
3. La mesure de la **durée de chaque acquisition** a alors montré que c'était la lecture elle-même qui s'allongeait : le bus I2C était occupé par quelqu'un d'autre, bien plus longtemps qu'une ligne d'écran.

**Cause.** Le bus I2C est partagé par les capteurs et l'écran. Le pilote d'ESP-IDF le protège avec un **sémaphore binaire**, qui n'a pas d'héritage de priorité. Quand la tâche de l'écran (priorité 5) tenait le bus, la tâche de l'IA (priorité 10, même cœur) pouvait l'interrompre pendant ses 27 ms de calcul : le bus restait pris, et la tâche des capteurs (priorité 20) attendait une tâche moins prioritaire qu'elle. C'est une **inversion de priorité**, le même type de défaut qui a fait redémarrer en boucle la sonde Mars Pathfinder en 1997.

**Remède.** Un **mutex** FreeRTOS, qui fait hériter temporairement la tâche qui le tient de la priorité de la tâche qui l'attend. L'écran prend le mutex pour chaque ligne ; les capteurs le prennent pour toute leur acquisition, avec une attente bornée.

```c Côté écran : une ligne à la fois, sous mutex (main/display.c)
static void oled_flush(void)
{
    for (int p = 0; p < OLED_LINES; p++) {
        xSemaphoreTake(g_i2c_mutex, portMAX_DELAY);
        esp_lcd_panel_draw_bitmap(s_panel, 0, p * 8, OLED_W, p * 8 + 8, s_fb[p]);
        xSemaphoreGive(g_i2c_mutex);
        vTaskDelay(pdMS_TO_TICKS(5));    /* laisse passer les capteurs */
    }
}
```

```c Côté capteurs : acquisition complète sous mutex, attente bornée (main/sensors.c)
/* Mutex (et non le seul verrou du pilote) : voir oled_flush(), inversion de priorite.
 * Attente bornee : une tache temps reel ne bloque jamais sans limite. */
if (xSemaphoreTake(g_i2c_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    if (ina226_read(&d.bus_v, &d.current_ma) != ESP_OK) d.err |= SENSOR_ERR_INA226;
    if (mpu6050_read(d.acc_g, d.gyro_dps) != ESP_OK)    d.err |= SENSOR_ERR_MPU6050;
    if (mpu6050_fifo_drain() < 0)                       d.err |= SENSOR_ERR_MPU6050;
    xSemaphoreGive(g_i2c_mutex);
} else {
    d.err |= SENSOR_ERR_INA226 | SENSOR_ERR_MPU6050;   /* la securite le verra */
}
```

| | Avant | Après |
| --- | --- | --- |
| Retards > 1 ms par 10 s | 2 à 7 | **0** (sur environ 4 500 cycles) |
| Écart maximal à la période | 3 à 15 ms | **0,45 ms** |
| Acquisition la plus longue | jusqu'à 35 ms | 7 à 9 ms |
Tableau : Effet de la correction de l'inversion de priorité.

**Enseignement.** La priorité d'une tâche ne suffit pas à garantir son temps de réponse dès qu'elle partage une ressource ; et les deux premières hypothèses, plausibles, étaient fausses. Seule la mesure de chaque étape a permis de trouver la cause.

### Un second problème : la sonde de température bloquée

Si le fil de données de la sonde DS18B20 se coupait **pendant une lecture**, le périphérique RMT qui génère le protocole 1-Wire attendait un front qui ne venait plus, et refusait ensuite toute lecture, même sonde rebranchée : il fallait redémarrer la carte. En démonstration, un faux contact aurait figé la température et mis le ventilateur en marche pour rien.

```c Reprise automatique de la sonde (main/sensors.c, extrait)
/* 0,0 C exactement = trame de zeros : DATA a la masse ou sonde sans alimentation.
 * Le CRC de zeros vaut 0, donc le pilote l'accepte : on la rejette. */
if (ds != NULL && ds18b20_trigger_temperature_conversion(ds) == ESP_OK &&
    ds18b20_get_temperature(ds, t) == ESP_OK && *t != 0.0f) {
    return true;
}
if (ds != NULL) {               /* echec : on detruit tout, le bus est recree au tour suivant */
    ds18b20_del_device(ds);
    ds = NULL;
}
onewire_bus_del(bus);
bus = NULL;
return false;
```

Vérifié sur la carte : sonde perdue à 19:29:04, ventilateur en marche 3 s après, sonde retrouvée seule au rebranchement, sans redémarrage.
