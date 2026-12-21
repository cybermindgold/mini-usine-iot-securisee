# Rapport de synthèse

## Contexte, problématique et pertinence

### Contexte

Dans l'industrie 4.0, les machines sont instrumentées et connectées. Cela permet la **maintenance prédictive** : surveiller les vibrations, le courant et la température pour anticiper une panne au lieu de subir la casse. Mais une machine connectée devient aussi une **cible** : une attaque sur ses communications peut avoir un effet physique (arrêt de production, consigne dangereuse, surchauffe). Ces deux sujets sont souvent traités séparément ; ce projet les réunit sur une maquette : un **convoyeur miniature** piloté par un microcontrôleur **ESP32-S3**.

### Problématique

> **Comment concevoir un système IoT embarqué qui prédit les défaillances d'une machine grâce à une IA exécutée localement, agit physiquement en conséquence, tout en restant sécurisé contre les attaques sur ses communications ?**

### Pertinence

- **L'IA décide sur la machine** : elle fonctionne même sans réseau, et aucune donnée brute ne sort.
- **Les niveaux de confiance sont séparés** : l'arrêt d'urgence ne dépend ni du réseau ni de l'IA ; l'IA peut seulement ralentir la machine (mode dégradé), jamais la relancer.
- **La sécurité est en couches** : certificats, droits par appareil, commandes signées, détection d'intrusion ; chaque couche arrête un attaquant qui a franchi la précédente.
- **Le coût est faible et tout est reproductible** : microcontrôleur à quelques euros, capteurs de kit, logiciels libres, dépôt Git documenté.

## Architecture du système

<!-- fig:architecture -->

Trois couches :

1. **Perception et action** : l'ESP32-S3 (FreeRTOS, deux cœurs) lit les capteurs, régule la vitesse (PID), applique la sécurité et exécute l'IA. Les tâches temps réel (sécurité toutes les 10 ms, capteurs toutes les 20 ms, régulation toutes les 50 ms) sont sur un cœur ; l'IA, le réseau et l'affichage sur l'autre.
2. **Réseau et sécurité** : la carte publie chaque seconde en **MQTT sur TLS mutuel** vers le broker **Mosquitto**, qui authentifie chaque client par certificat.
3. **Application** : **Node-RED** traite les messages et signe les commandes, **InfluxDB** les stocke, **Grafana** les affiche, **Telegram** prévient l'opérateur.

![La maquette : convoyeur et barrière, tour du ventilateur, carte ESP32-S3 et capteurs, batterie USB du moteur](images/photo_maquette.jpg 62)

La machine a quatre états : **ARRÊT**, **NORMAL**, **DÉGRADÉ** (vitesse limitée, barrière fermée, décidé par l'IA) et **ALARME** (moteur coupé par relais, levée uniquement par un acquittement local).

**Pourquoi ESP-IDF.** Le firmware est écrit en C avec **ESP-IDF**, le cadre officiel d'Espressif, plutôt qu'avec Arduino ou MicroPython. Il donne le contrôle complet de FreeRTOS (chaque tâche fixée sur un cœur avec sa priorité, mutex à héritage de priorité), fournit le TLS mutuel et la mémoire non volatile, et des bibliothèques optimisées pour l'ESP32-S3 (esp-dsp, ESP-NN) qui ont ramené l'IA de 115 à 27 ms. MicroPython, avec son ramasse-miettes, ne garantit pas les délais ; Arduino masque la configuration fine. Le prix est une prise en main plus longue.

**Organisation du code.** Une tâche FreeRTOS par fichier (`safety.c`, `sensors.c`, `control.c`, `ai.c`, `net.c`, `display.c`…), un fichier `config.h` pour tous les réglages, et deux modules partagés (`shared`, `app_state`) par lesquels passent tous les échanges entre tâches. Le régulateur PID et le modèle d'IA sont des composants séparés (`components/`). Côté PC, le dossier `pc/` est rangé par rôle : broker, supervision, PKI, IDS, attaques et tests.

## Capteurs et actionneurs : lesquels et pourquoi

| Capteur | Mesure | Pourquoi ce choix |
| --- | --- | --- |
| **MPU6050** (accéléromètre 3 axes, I2C) | vibrations à **500 Hz** | c'est la source principale de l'IA : un balourd ou un frottement modifie le spectre ; sa mémoire FIFO intégrée permet de lire 500 échantillons par seconde sans en perdre. Collé directement sur le moteur pour bien transmettre les vibrations |
| **INA226** (I2C) | courant et tension du moteur | le courant est l'image de l'effort : une surcharge le fait monter ; la tension révèle une alimentation coupée ou vide. Convertisseur 16 bits précis |
| **HC-020K** (fourche optique + disque à 20 fentes) | vitesse du rouleau | retour de la régulation de vitesse ; mesurée par la **durée entre deux fentes**, plus précise qu'un comptage à basse vitesse |
| **DS18B20** (1-Wire) | température | détecte la surchauffe : ventilation, puis arrêt ; capteur numérique déjà étalonné |

Les vibrations seules ne suffisent pas : à 180 tr/min, une machine saine vibre autant qu'une machine avec balourd à 120 tr/min. C'est pourquoi l'IA reçoit aussi le **courant et la vitesse**.

**Actionneurs** : moteur à réducteur et pont en H **DRV8833** (PWM à 20 kHz, inaudible), **relais** de coupure (moteur non alimenté sans ordre : sécurité positive), **ventilateur** (marche à 35 °C, arrêt à 32 °C), **servomoteur** qui ferme une barrière d'alimentation quand la machine n'est pas en marche normale, **écran OLED**, **trois LED**, **buzzer**, boutons d'**arrêt d'urgence** et d'**acquittement**.

## Volet IA embarquée

### Sur quoi on s'est basé

Le principe est celui de l'**analyse vibratoire**, utilisée en maintenance industrielle : chaque défaut mécanique laisse une signature dans le **spectre** des vibrations, obtenu par une **transformée de Fourier rapide (FFT)**. Pour l'apprentissage, on a utilisé **Edge Impulse**, une plateforme de **TinyML** (IA pour microcontrôleurs) : elle calcule les caractéristiques, entraîne un petit réseau de neurones, le compresse en entiers 8 bits et l'exporte en code C++ intégré au firmware.

### Concrètement

Toutes les 500 ms, l'ESP32 analyse la dernière seconde de mesures et répond **normal**, **balourd** ou **surcharge** :

1. **Spectre des vibrations** sur les 3 axes (FFT sur 256 points) : 399 valeurs.
2. **Statistiques du courant et de la vitesse** (moyenne, minimum, maximum, écart-type) : 10 valeurs.
3. **Réseau de neurones** dense, 409 → 20 → 10 → 3, quantifié en int8 : **27 ms** par analyse (objectif : moins de 50 ms), 22 Ko de mémoire.
4. **Indice de santé** de 0 à 100 : moyenne glissante de la probabilité « normal ». Sous 70, alerte de maintenance ; sous 40 pendant 10 s, passage en **mode dégradé**, barrière fermée, message Telegram. Mesuré : **18,5 s** entre la pose d'un balourd et le mode dégradé.

**Les données** : les pannes ont été provoquées sur la maquette (balourd : quatre pièces collées au bord du rouleau ; surcharge : une gomme qui freine le tapis), à trois vitesses, sur quatre séances. Les vibrations brutes sont transmises au PC par le port série **sans perte**, puis découpées en **701 segments** de 10 s étiquetés.

![Spectre vertical à 180 tr/min : le balourd ajoute un pic vers 15–25 Hz, la surcharge déplace la bosse principale](images/vibrations_spectre.png 65)

### Résultats

Dans Edge Impulse, le modèle obtient 99 à 100 % : chiffre **trompeur**, car les tests y ressemblent aux données d'entraînement. La vraie mesure a été faite **en direct, sur une séance jamais vue** :

| Modèle | Total | Normal | Balourd | Surcharge |
| --- | --- | --- | --- | --- |
| Modèle 1, testé le lendemain | 80 % | 91 % | 69 % | 87 % |
| Modèle 2, testé le soir | 73 % | 57 % | 61 % | **100 %** |

- **Détecter une panne fonctionne** : balourd ou surcharge sont reconnus comme une panne dans **1042 cas sur 1043**.
- **Nommer la panne est plus difficile** (balourd souvent pris pour une surcharge), et l'objectif de 90 % n'est pas atteint.
- **Dérive des données** : quand le convoyeur a été déplacé sur la table, la machine saine s'est mise à vibrer comme une machine en surcharge. Un modèle appris à un endroit se trompe ailleurs : il faut réentraîner sur place. Le modèle final a été entraîné sur toutes les séances, dont la position définitive.

## Volet cybersécurité

### Modèle de menaces et défenses

L'analyse suit la méthode **STRIDE** (usurpation, falsification, répudiation, fuite d'information, déni de service, élévation de privilèges). Les défenses mises en place :

1. **PKI privée** (courbe elliptique P-256) : un certificat par appareil et un pour le broker ; les clés privées ne sont jamais publiées.
2. **TLS mutuel** : le broker refuse tout client sans certificat valide, et la carte refuse un faux broker.
3. **Droits par appareil** : la carte n'écrit que ses propres sujets ; seul Node-RED peut envoyer des commandes.
4. **Commandes signées** (HMAC-SHA256) avec **horodatage** (±30 s) et **compteur** sauvegardé en mémoire non volatile : une commande modifiée ou rejouée est refusée, même après un redémarrage.
5. **Détection d'intrusion (IDS)** en Python : des règles explicables (inondation, commandes rejetées, connexions refusées, certificat inconnu, mesures physiquement impossibles) et une **Isolation Forest** entraînée sur le trafic normal. Les alertes partent sur Telegram, avec un anti-spam.

### Attaques réalisées

| Attaque | Résultat |
| --- | --- |
| **A1** écoute du Wi-Fi (Wireshark) | tout est chiffré, aucun texte MQTT lisible |
| **A2** rejeu et commandes falsifiées | **4/4 refusées** |
| **A3** faux capteur (sans certificat, fausse autorité, mauvais rôle) | **5/5 bloqués** |
| **A4** inondation par un appareil au certificat valide (200 messages/s) | **détectée en 4,2 s**, machine non perturbée |
| **A5** faux broker | **refusé** par la carte, aucune donnée livrée |
| **A6** télémétrie physiquement impossible | **détectée en 2 s** |
| Scan avec un faux certificat (50 connexions) | **0 acceptée**, alerte en 10,5 s |
| Fausses alertes de l'IDS, 30 min de marche normale | **0** (après ajout du trafic moteur en marche à l'apprentissage) |

**Risques résiduels**, assumés : la flash n'est pas chiffrée et le Secure Boot n'est pas activé (opérations irréversibles sur la puce), donc une carte volée livre ses clés ; la clé de signature est partagée entre le PC et la carte.

## Sûreté et temps réel

| Mesure | Résultat | Objectif |
| --- | --- | --- |
| Arrêt d'urgence → moteur coupé | **25 ms** | < 100 ms |
| Régularité de l'acquisition (20 ms), IA active | écart maximal **0,45 ms** | < 1 ms |
| Charge du cœur temps réel | **6 %** | < 50 % |
| Régulation de vitesse | 180 tr/min en 4 s, ±15 tr/min | erreur < 10 % |
| Endurance de 8 h | **0 redémarrage**, aucun trou de données, mémoire stable | 8 h sans incident |

Un problème a été trouvé et corrigé : une **inversion de priorité**. L'écran (priorité basse) tenait le bus I2C partagé quand l'IA (priorité moyenne) l'interrompait ; les capteurs (priorité haute) attendaient alors jusqu'à 35 ms. Le remplacement du verrou par un **mutex à héritage de priorité** a supprimé tous les retards.

## Outils utilisés

| Outil | Rôle |
| --- | --- |
| ESP-IDF 6.1 + FreeRTOS, VS Code | développement du firmware de l'ESP32-S3 |
| Edge Impulse | données, entraînement et export du modèle d'IA |
| Mosquitto | broker MQTT, TLS mutuel, droits par appareil |
| Node-RED | traitement des messages, signature des commandes, alertes |
| InfluxDB, Grafana | stockage et tableau de bord |
| Telegram (bot) | alertes sur téléphone |
| OpenSSL | création des certificats |
| Python (paho-mqtt, pandas, scikit-learn, matplotlib) | collecte des données, tests, attaques, IDS, figures |
| Wireshark | preuve du chiffrement |
| Git | versionnement, secrets exclus |
| Assistant IA conversationnel (Claude) | aide à la conception, au code, au diagnostic et à la rédaction |

## Sites et leur rôle

| Site | Rôle dans le travail |
| --- | --- |
| docs.espressif.com | guide ESP-IDF : pilotes, FreeRTOS, TLS, mémoire non volatile |
| components.espressif.com | bibliothèques ajoutées (MQTT, FFT, sonde de température) |
| studio.edgeimpulse.com | entraînement, test et export du modèle |
| mosquitto.org | configuration du broker sécurisé |
| nodered.org | flux de traitement et d'alerte |
| docs.influxdata.com, grafana.com/docs | stockage et visualisation |
| core.telegram.org/bots | création du bot d'alerte |
| fiches techniques des composants | registres et limites des capteurs |
| freertos.org | ordonnancement et mutex |
| Microsoft (STRIDE), OWASP IoT | méthode d'analyse des menaces |

## Produit final par rapport aux objectifs

| Objectif de départ | Obtenu | Statut |
| --- | --- | --- |
| Maquette : convoyeur, ventilation, barrière | les trois, pilotés par l'état de la machine | ✅ |
| Mesurer vibrations, courant, tension, température, vitesse | les cinq ; vibrations à 500 Hz sans perte | ✅ (500 Hz au lieu de 1 kHz) |
| IA embarquée et indice de santé | 3 classes en 27 ms, mode dégradé automatique | ✅ ; précision 73–80 % au lieu de 90 % ⚠️ |
| Régulation, mode dégradé, arrêt de sécurité | arrêt d'urgence en 25 ms, PID, 6 défauts surveillés | ✅ |
| Sécurité de bout en bout | TLS mutuel, droits, signature, IDS | ✅ ; Secure Boot et flash chiffrée non activés ❌ |
| Attaques démontrées et chiffrées | A1 à A6 et scan TLS | ✅ ; A7, A8 non réalisées |
| Supervision et alertes | Grafana, Telegram en moins de 10 s | ✅ |
| Reproductibilité | dépôt Git, README, scripts | ✅ |

**Conclusion.** Le produit final répond à la problématique : la machine se surveille elle-même, ralentit seule face à une panne, reste sûre sans réseau, et résiste aux attaques testées. La limite principale est la précision de l'IA en conditions réelles, liée à la quantité et à la variété des données : c'est aussi l'enseignement le plus concret du projet. Les suites naturelles sont le chiffrement de la flash, le Secure Boot, la mise à jour à distance signée et davantage de données d'entraînement.
