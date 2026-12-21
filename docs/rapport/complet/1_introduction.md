## *Objectif et démarche

Ce rapport présente la conception, la réalisation et l'évaluation d'une **mini-usine connectée** : un convoyeur miniature piloté par un microcontrôleur ESP32-S3, qui mesure en continu son propre état mécanique, reconnaît une panne grâce à une intelligence artificielle exécutée sur la puce, agit physiquement en conséquence (ralentissement, fermeture d'une barrière, arrêt de sécurité), et communique avec un poste de supervision par un canal chiffré et mutuellement authentifié. Une détection d'intrusion surveille le réseau et prévient l'opérateur sur son téléphone.

Le projet est mené seul, du 6 au 24 décembre 2026, à partir de la fiche de projet du module et d'une feuille de route découpée en sept lots. Chaque lot se termine par des tests chiffrés ; on ne passe au suivant que lorsque ses tests sont validés. Toutes les valeurs données dans ce rapport ont été **mesurées sur la maquette** ; lorsqu'un objectif n'est pas atteint, le rapport le dit et l'explique.

> **Démarche suivie**
> 1. Préparer l'environnement : outils ESP-IDF, squelette du firmware, plan de câblage, première capture du trafic MQTT en clair (lot 0).
> 2. Faire parler chaque capteur, seul puis tous ensemble, et vérifier ses valeurs (lot 1).
> 3. Commander le moteur, réguler sa vitesse, programmer la sécurité locale (lot 2).
> 4. Publier les mesures en MQTT et les afficher dans une supervision (lot 3).
> 5. Sécuriser la communication : PKI, TLS mutuel, droits par appareil, commandes signées, puis attaquer le système (lot 4).
> 6. Collecter des données de panne, entraîner un modèle, l'embarquer et le tester en direct (lot 5).
> 7. Détecter les intrusions et alerter sur Telegram (lot 6).
> 8. Mesurer l'ensemble, rédiger, préparer la démonstration (lot 7).

| Lot | Contenu | Dates |
| --- | --- | --- |
| 0 | environnement, squelette, capture MQTT en clair | 6 déc. |
| 1 | capteurs : I2C, MPU6050, INA226, DS18B20, codeur | 7 déc. |
| 2 | moteur, PID, servo, ventilateur, sécurité | 10 – 13 déc. |
| 3 | Wi-Fi, MQTT, Node-RED, InfluxDB, Grafana | 13 déc. |
| 4 | PKI, TLS mutuel, ACL, HMAC, attaques A1 à A5 | 13 déc. |
| 5 | vibrations à 500 Hz, données, modèles 1 à 3, indice de santé | 18 – 20 déc. |
| 6 | IDS, attaques A4 et A6, Telegram | 20 – 21 déc. |
| 7 | mesures, endurance, rapport, démonstration | 21 – 24 déc. |
Tableau : Découpage du projet en lots.

## Le projet expliqué simplement

### Une minute dans la vie de la mini-usine

L'opérateur clique sur **START** dans Node-RED. La commande part signée vers le convoyeur ; la carte vérifie la signature, l'heure et le compteur, puis ferme le relais. Le moteur démarre, la barrière s'ouvre, le tapis accélère jusqu'à 180 tr/min. Chaque seconde, la carte publie sa vitesse, son courant, sa température et un **indice de santé** de 0 à 100 ; Grafana les affiche.

On colle quatre pièces de monnaie au bord du rouleau : c'est un **balourd**. En quelques secondes, l'IA de la carte reconnaît la nouvelle signature vibratoire ; l'indice chute sous 40. Dix secondes plus tard, la machine passe d'elle-même en **mode dégradé** : vitesse limitée à 150 tr/min, barrière fermée, LED orange, message de maintenance sur le téléphone de l'opérateur.

Un attaquant qui a volé un certificat valide se met à inonder le broker de messages : l'**IDS** le voit en 4 secondes et prévient l'opérateur, pendant que la machine continue de publier normalement. Enfin, l'opérateur appuie sur l'**arrêt d'urgence** : le relais coupe le moteur en 25 ms, le buzzer sonne, un message part sur Telegram. Seul un acquittement au bouton de la machine permet de repartir.

### Les quatre idées directrices

- **Décider sur la machine.** La régulation, la sécurité et l'IA tournent sur l'ESP32. La machine reste sûre et continue de se surveiller même si le réseau tombe.
- **Séparer les niveaux de confiance.** La sécurité des personnes ne dépend ni du réseau ni de l'IA. L'IA conseille : elle peut ralentir la machine, jamais la relancer ni l'arrêter brutalement.
- **Défendre en profondeur.** Chaque couche de sécurité arrête un attaquant qui a franchi la précédente : certificats, droits, signature, détection.
- **Prouver par la mesure.** Chaque fonction a un test chiffré, et chaque attaque laisse une trace dans le dépôt.

### Comment nous avons vérifié

| Élément | Comment | Où dans ce rapport |
| --- | --- | --- |
| Capteurs | valeurs comparées à l'attendu (1 g au repos, identifiants des puces) | section 4 |
| Régulation, sécurité | paliers de commande, chronométrage de l'arrêt d'urgence | sections 5 et 6 |
| Temps réel | écart à la période de 20 ms mesuré sur des milliers de cycles | section 6 |
| Communication | points reçus, détection hors ligne, reconnexion | section 7 |
| Cybersécurité | sept attaques jouées avec des scripts, journaux conservés | sections 8 et 9 |
| IA | réponses comptées en direct sur des séances jamais vues | section 10 |
Tableau : Ce qui a été vérifié, et comment.

## Contexte, problématique et cahier des charges

### Contexte

Dans l'industrie dite « 4.0 », les machines sont instrumentées et reliées à des systèmes de supervision. Cela ouvre la voie à la **maintenance prédictive** : au lieu d'attendre la casse ou de remplacer des pièces à date fixe, on surveille les signaux qui annoncent une panne (vibrations, courant, température) et on intervient au bon moment. Mais une machine connectée devient aussi une **cible** : une attaque sur ses communications peut produire un effet physique (arrêt de production, consigne dangereuse, surchauffe). Les deux sujets sont souvent traités séparément, par des équipes différentes. Ce projet les réunit sur un même objet, à petite échelle.

### Problématique

> **Comment concevoir un système IoT embarqué qui prédit les défaillances d'une machine grâce à une IA exécutée localement, agit physiquement en conséquence, tout en restant sécurisé contre les attaques sur ses communications ?**

### Pertinence du projet

- **Pertinence technique.** Le projet couvre toute la chaîne d'un objet industriel connecté : acquisition temps réel, commande, sûreté, réseau, cybersécurité, IA embarquée, supervision.
- **Pertinence économique.** Un ESP32-S3 et des capteurs de kit coûtent quelques dizaines d'euros ; les logiciels sont libres. Le même principe peut équiper une machine existante sans la remplacer.
- **Pertinence pour la sécurité.** L'IA locale évite d'envoyer les données brutes hors de l'usine ; la sécurité en couches limite l'effet d'un certificat volé ou d'un PC compromis.
- **Pertinence pédagogique.** Chaque choix (priorités des tâches, chiffrement, données d'entraînement) a un effet mesurable, qui peut être discuté.

### Besoins fonctionnels

| ID | Besoin | Critère de la fiche | Résultat |
| --- | --- | --- | --- |
| BF1 | faire avancer des pièces à vitesse réglable | erreur < 10 % en régime établi | ±15 tr/min à 180 (8 %) ✅ |
| BF2 | mesurer vibrations, courant, tension, température, vitesse | vibrations à 1 kHz sans perte | 500 Hz sans perte ⚠️ |
| BF3 | classer l'état de la machine localement | latence < 50 ms ; précision ≥ 90 % par séance | 27 ms ✅ ; 73 à 80 % ❌ |
| BF4 | calculer un indice de santé 0–100 | indice monotone sur une dégradation | ✅ |
| BF5 | agir : dégradé, arrêt, ventilation | transition < 1 s après détection | dégradé 10 s après l'indice < 40 (choix volontaire) ⚠️ |
| BF6 | publier télémétrie et événements | 1 message/s, perte < 1 % | 1/s, 98 % reçus (redémarrage de Node-RED) ⚠️ |
| BF7 | recevoir des commandes authentifiées | 100 % des commandes forgées refusées | 100 % ✅ |
| BF8 | visualiser et alerter | tableau de bord ; Telegram < 5 s | Grafana ✅ ; Telegram < 10 s ⚠️ |
| BF9 | informer localement | OLED, 3 LED, buzzer | ✅ |
| BF10 | arrêt d'urgence | moteur coupé < 100 ms, sans réseau | 25 ms ✅ |
Tableau : Besoins fonctionnels de la fiche et résultats obtenus.

### Périmètre retenu

| Décision | Contenu | Raison |
| --- | --- | --- |
| **Gardé** | capteurs, PID, sécurité locale, MQTT sur TLS mutuel, droits par appareil, commandes signées, IA embarquée, indice de santé, Grafana, IDS, Telegram | cœur « indispensable » de la fiche |
| **Ajouté** | barrière par servomoteur pilotée par l'état ; outil de rejeu de l'IA sur PC | rendre visible l'action de l'IA ; diagnostiquer le modèle sans refaire d'essais |
| **Remplacé** | Docker → logiciels installés directement sous Windows ; second ESP32 attaquant → scripts Python | place disque ; même démonstration sans second firmware |
| **Coupé** | classe « desserrage » ; Secure Boot, chiffrement de la flash, OTA signée (A7, A8) ; mesure d'énergie de TLS | panne non reproductible ; opérations irréversibles sur la puce ; temps |
Tableau : Ce qui a été gardé, ajouté, remplacé ou coupé.

## Architecture

### Vue d'ensemble

<!-- fig:architecture -->

Le système suit trois couches :

1. **Perception et action** : l'ESP32-S3 lit les capteurs, décide (régulation, sécurité, IA) et commande les actionneurs.
2. **Réseau et sécurité** : le broker MQTT Mosquitto authentifie chaque client par certificat et applique des droits par appareil ; un IDS Python observe le trafic et le journal du broker.
3. **Application** : Node-RED traite les messages et signe les commandes, InfluxDB stocke, Grafana affiche, Telegram alerte.

![La maquette : convoyeur et barrière (ici levée), tour du ventilateur, carte ESP32-S3 et capteurs, batterie USB du moteur](images/photo_maquette.jpg 85)

### Choix de l'environnement de développement

Trois environnements permettent de programmer un ESP32-S3 : **Arduino**, **MicroPython** et **ESP-IDF**, le cadre officiel d'Espressif. Le choix a été fait d'après les exigences du projet, pas d'après la facilité de prise en main.

| Critère | Arduino | MicroPython | ESP-IDF (retenu) |
| --- | --- | --- | --- |
| Langage | C++ simplifié | Python interprété | C (et C++ pour le modèle d'IA) |
| Temps réel | FreeRTOS présent mais caché derrière `loop()` | ramasse-miettes : pauses imprévisibles | FreeRTOS complet : cœur, priorité, mutex à héritage de priorité |
| Configuration | réglages figés dans la bibliothèque précompilée | limitée | `menuconfig` : PSRAM, partitions, TLS, chien de garde, cache |
| Sécurité | bibliothèques tierces | limitée | esp-tls (Mbed TLS), NVS, Secure Boot et flash chiffrée disponibles |
| Calcul de l'IA | possible | trop lent pour une FFT toutes les 500 ms | esp-dsp et ESP-NN, optimisés pour les instructions vectorielles du S3 |
| Prise en main | rapide | très rapide | plus longue |
Tableau : Comparaison des environnements de développement pour l'ESP32-S3.

Quatre exigences ont décidé du choix :

1. **Le temps réel.** L'acquisition à 20 ms et la sécurité à 10 ms doivent tenir pendant que l'IA et le Wi-Fi travaillent. Il faut donc fixer chaque tâche sur un cœur, lui donner une priorité et protéger le bus I2C par un mutex à héritage de priorité. C'est précisément ce qui a résolu l'inversion de priorité décrite au chapitre suivant ; MicroPython, avec son ramasse-miettes, ne pouvait pas offrir cette garantie.
2. **La sécurité.** Le TLS mutuel, le stockage du compteur anti-rejeu en mémoire non volatile (NVS) et, à terme, le Secure Boot sont fournis et documentés par ESP-IDF.
3. **Les performances de l'IA.** Les bibliothèques esp-dsp (FFT) et ESP-NN (réseau de neurones) ont fait passer l'inférence de 115 ms à 27 ms. Edge Impulse exporte d'ailleurs directement une bibliothèque compatible avec ESP-IDF.
4. **La structure du code.** Le système de composants d'ESP-IDF (CMake) permet d'isoler le régulateur PID et le modèle d'IA dans leurs propres dossiers, et le gestionnaire de composants télécharge les bibliothèques officielles (MQTT, cJSON, esp-dsp, sonde DS18B20) avec leur version.

Le prix de ce choix est une prise en main plus longue. Le développement s'est fait dans **VS Code** avec l'extension ESP-IDF, qui compile, flashe et ouvre le moniteur série.

### Le firmware en tâches

Le firmware est écrit en C avec **ESP-IDF 6.1.1**, le cadre officiel d'Espressif, et **FreeRTOS**, le noyau temps réel qu'il intègre. Le travail est réparti en tâches, chacune avec une priorité, une période et un cœur. Les tâches dont dépend la sécurité sont placées sur le cœur 1, à l'abri du Wi-Fi et des calculs de l'IA, qui sont sur le cœur 0.

| Tâche | Cœur | Priorité | Période | Rôle |
| --- | --- | --- | --- | --- |
| `safety_task` | 1 | 24 | 10 ms | arrêt d'urgence, défauts, acquittement, relais |
| `sensor_task` | 1 | 20 | 20 ms | lecture des capteurs, vidage de la FIFO des vibrations |
| `control_task` | 1 | 18 | 50 ms | PID, moteur, ventilateur, barrière, commandes reçues |
| `ai_task` | 0 | 10 | 500 ms | FFT, modèle, indice de santé |
| `net_task` | 0 | 8 | événements | Wi-Fi, SNTP, MQTT sur TLS, vérification des commandes |
| `display_task` | 0 | 5 | 200 ms | écran OLED, LED, buzzer |
| `temp_task` | 0 | 3 | 1 s | sonde de température (conversion lente de 800 ms) |
| `collect_task` | 0 | 4 | 20 ms | envoi des vibrations brutes au PC, à la demande |
| `perf_task` | 0 | 1 | 10 s | charge processeur, rapports de mesure |
Tableau : Tâches FreeRTOS du firmware.

Les tâches échangent des données sans se bloquer :

- une **boîte aux lettres** (file FreeRTOS de taille 1, écrasée à chaque cycle) contient toujours la dernière mesure complète, lue par la régulation, la sécurité, l'IA et le réseau ;
- un **tampon circulaire** de 4096 échantillons de vibrations, placé en PSRAM, est rempli par la tâche des capteurs et lu par l'IA ;
- les changements d'état passent par une file d'événements lue par la tâche réseau, qui les publie.

### Machine à états

| État | Entrée | Comportement | Sortie |
| --- | --- | --- | --- |
| ARRÊT | démarrage, commande STOP | relais ouvert, barrière fermée, LED rouge clignotante | commande START signée |
| NORMAL | START | régulation à la consigne, barrière ouverte, LED verte | STOP ; panne détectée par l'IA ; défaut |
| DÉGRADÉ | indice de santé < 40 pendant 10 s | vitesse limitée à 150 tr/min, consignes et START refusés, barrière fermée, LED orange | STOP, puis START |
| ALARME | arrêt d'urgence, surintensité, blocage, surchauffe, sous-tension, capteurs figés | relais ouvert, buzzer, LED rouge, écran en négatif | acquittement **local** au bouton, défaut disparu |
Tableau : Machine à états de la mini-usine.

Deux règles structurent ces états : **aucune commande réseau ne peut sortir de l'ALARME** (il faut une personne devant la machine), et **l'IA ne peut que demander le passage de NORMAL à DÉGRADÉ** (jamais depuis l'ARRÊT, ce qui relancerait le moteur).

### Mémoire et partitions

La carte dispose de 16 Mo de flash et 8 Mo de PSRAM. La table des partitions prévoit deux emplacements d'application de 4 Mo (pour une future mise à jour OTA A/B), une partition pour le modèle et une zone de stockage. Le firmware complet occupe 1,16 Mo, soit 28 % d'un emplacement.

| Partition | Taille | Rôle |
| --- | --- | --- |
| `nvs` | 24 Ko | réglages et compteur anti-rejeu des commandes |
| `ota_0`, `ota_1` | 4 Mo chacune | firmware actif et emplacement de mise à jour |
| `model` | 1 Mo | réservée au modèle d'IA |
| `storage` | 2 Mo | stockage de fichiers |
Tableau : Table des partitions de la flash.

### Organisation du code

Le dépôt sépare le firmware de la carte (`main/`, `components/`), les outils du PC (`pc/`) et la documentation (`docs/`). Dans le firmware, **chaque tâche FreeRTOS vit dans son propre fichier**, et tout ce qui est partagé passe par deux modules (`shared` et `app_state`) : une tâche ne touche jamais directement aux variables d'une autre.

```text Arborescence du dépôt (fichiers principaux)
Projet/
|-- main/                  firmware de l'ESP32-S3 (composant principal)
|   |-- main.c             point d'entrée : lance les tâches
|   |-- config.h           brochage, périodes, priorités, seuils
|   |-- shared.c/.h        bus I2C, mutex, boîte aux lettres des mesures
|   |-- app_state.c/.h     machine à états
|   |-- safety.c  sensors.c  control.c  ai.c  net.c
|   |-- secure_cmd.c/.h    commandes signées
|   |-- display.c  collect.c  perf.c
|   `-- certs/             certificats intégrés au firmware
|-- components/
|   |-- pid/               régulateur PID réutilisable
|   `-- health_model/      modèle Edge Impulse et pont C
|-- pc/                    broker, supervision, PKI, IDS, attaques, tests
`-- docs/                  feuille de route, mesures, preuves, rapport
```

| Fichier | Tâche (cœur, priorité) | Rôle |
| --- | --- | --- |
| `main.c` | – | initialise l'état et les ressources partagées, puis crée les tâches |
| `config.h` | – | brochage, périodes, priorités et seuils : un seul endroit à modifier |
| `shared.c` | – | bus I2C et son mutex, boîte aux lettres des mesures, tampon des vibrations |
| `app_state.c` | – | machine à états et règles de transition (qui peut demander quoi) |
| `safety.c` | `safety_task` (1, 24) | arrêt d'urgence, défauts, relais, acquittement local |
| `sensors.c` | `sensor_task` (1, 20), `temp_task` (0, 3) | MPU6050 et sa FIFO, INA226, codeur, DS18B20 |
| `control.c` | `control_task` (1, 18) | PID, moteur, ventilateur, barrière, application des commandes |
| `ai.c` | `ai_task` (0, 10) | FFT, appel du modèle, indice de santé, mode dégradé |
| `net.c` | `net_task` (0, 8) | Wi-Fi, heure SNTP, MQTT sur TLS, publication des mesures |
| `secure_cmd.c` | appelé par `net_task` | vérification HMAC, horodatage, compteur anti-rejeu en NVS |
| `display.c` | `display_task` (0, 5) | écran OLED, LED, buzzer |
| `collect.c` | `collect_task` (0, 4) | envoi des vibrations brutes au PC, commandes de maintenance |
| `perf.c` | `perf_task` (0, 1) | charge processeur, chien de garde |
| `components/pid` | – | régulateur PID avec anti-emballement, sans dépendance au matériel |
| `components/health_model` | – | bibliothèque exportée par Edge Impulse et pont C vers `ai.c` |
Tableau : Rôle de chaque module du firmware.

Côté PC, chaque dossier de `pc/` correspond à un rôle : `mosquitto/` (configuration du broker et droits), `nodered/` (flux de supervision et de signature des commandes), `grafana/` (tableau de bord), `pki/` (création des certificats), `collect/` (collecte et découpage des données d'entraînement), `ids/` (détection d'intrusion), `attacks/` (scripts des attaques A2 à A6), `tests/` (séances de test et vérifications) et `ml/` (figures du rapport).

Deux règles protègent les secrets : la clé privée de la carte et le fichier `secrets.h` (Wi-Fi, clé de signature) sont exclus de Git ; seul un modèle `secrets.h.example` est versionné. Si un certificat manque, la compilation s'arrête avec un message clair plutôt que de produire un firmware sans chiffrement.
