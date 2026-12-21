# Rapport complet

## Résumé

Ce projet réalise une **mini-usine connectée** : un convoyeur miniature piloté par un ESP32-S3, qui surveille lui-même son état mécanique grâce à une intelligence artificielle exécutée sur la puce, agit physiquement quand il détecte une panne, et communique avec un poste de supervision par un canal chiffré et authentifié. Une détection d'intrusion surveille le réseau et prévient l'opérateur sur son téléphone.

Les résultats principaux, tous mesurés sur la maquette :

| Domaine | Résultat |
| --- | --- |
| Sûreté | arrêt d'urgence → moteur coupé en **25 ms** (cible < 100 ms) |
| Temps réel | période d'acquisition de 20 ms tenue à **0,45 ms** près, IA active |
| IA embarquée | inférence en **27 ms** sur l'ESP32-S3 (cible < 50 ms) ; une panne est reconnue comme panne dans **1042 cas sur 1043** |
| Cybersécurité | **100 %** des commandes forgées ou rejouées refusées ; 7 attaques démontrées, toutes bloquées ou détectées |
| Supervision | télémétrie toutes les secondes, **98 %** des points reçus, alerte Telegram en moins de 10 s |

La limite principale est assumée : sur une séance de mesures jamais vue, le modèle d'IA reconnaît la **bonne classe** de panne dans 73 à 82 % des cas, en dessous de l'objectif de 90 %. Le chapitre 6 explique pourquoi (dérive des données quand la machine est déplacée) et ce qui permettrait de l'améliorer.

## Contexte, problématique et pertinence

### Contexte

Dans l'industrie dite « 4.0 », les machines sont instrumentées et connectées. Cela ouvre deux possibilités et crée deux risques. La possibilité : **anticiper les pannes** en surveillant les vibrations, le courant et la température plutôt que d'attendre la casse (maintenance prédictive). Le risque : une machine connectée devient une **cible**. Une attaque sur ses communications peut produire un effet physique : arrêt de production, surchauffe, consigne dangereuse.

Ces deux sujets sont souvent traités séparément : d'un côté l'analyse vibratoire, de l'autre la sécurité réseau. Ce projet les réunit sur un même objet, à petite échelle.

### Problématique

> **Comment concevoir un système IoT embarqué qui prédit les défaillances d'une machine grâce à une IA exécutée localement, agit physiquement en conséquence, tout en restant sécurisé contre les attaques sur ses communications ?**

### Pertinence

- **Décider localement.** L'IA tourne sur l'ESP32 : la machine se protège même si le réseau tombe, et aucune donnée brute ne quitte l'usine.
- **Séparer les niveaux de confiance.** La sécurité des personnes (arrêt d'urgence, surintensité) ne dépend ni du réseau ni de l'IA ; l'IA ne peut que ralentir la machine, jamais l'arrêter brutalement ou la relancer.
- **Défense en profondeur.** Chaque couche de sécurité (certificats, droits, signature des commandes, détection) arrête un attaquant qui a franchi la précédente.
- **Coût et reproductibilité.** Un microcontrôleur à quelques euros, des capteurs de kit et des logiciels libres : tout est reproductible à partir du dépôt Git.

### Objectifs et périmètre

Les objectifs de la fiche de projet : maquette fonctionnelle, mesure de l'état de la machine, IA embarquée avec indice de santé, boucle fermée (régulation, mode dégradé, arrêt de sécurité, ventilation), sécurité de bout en bout, attaques réelles démontrées et chiffrées, documentation reproductible.

| Décision | Contenu | Raison |
| --- | --- | --- |
| **Gardé** | capteurs, PID, tâche de sécurité, MQTT sur TLS mutuel, droits par appareil, commandes signées, IA embarquée, indice de santé, Grafana, IDS, Telegram | cœur « indispensable » de la fiche |
| **Ajouté** | barrière d'alimentation par servomoteur, outil de rejeu de l'IA sur PC | rendre l'action de l'IA visible ; diagnostiquer le modèle |
| **Remplacé** | Docker → logiciels installés directement ; second ESP32 « attaquant » → scripts Python | place disque ; même démonstration sans second firmware |
| **Coupé** | classe « desserrage », Secure Boot, chiffrement de la flash, mise à jour OTA signée (A7, A8), mesure d'énergie de TLS | panne non reproductible ; eFuses irréversibles ; temps |

## Architecture

<!-- fig:architecture -->

Le système suit trois couches :

1. **Perception et action** : l'ESP32-S3 lit les capteurs, décide (régulation, sécurité, IA) et commande les actionneurs.
2. **Réseau et sécurité** : le broker MQTT Mosquitto authentifie chaque client par certificat et applique des droits par appareil ; un IDS en Python observe le trafic.
3. **Application** : Node-RED traite et signe les commandes, InfluxDB stocke, Grafana affiche, Telegram alerte.

### Matériel

![La maquette : convoyeur, carte ESP32-S3, capteurs et barrière](../figures/photo_maquette.jpg 70)

| Élément | Rôle | Interface |
| --- | --- | --- |
| ESP32-S3 N16R8 | microcontrôleur double cœur (jusqu'à 240 MHz, réglé à 160 MHz), 16 Mo de flash, 8 Mo de PSRAM | — |
| Moteur à réducteur (type TT) + pont en H DRV8833 | entraîne le tapis, vitesse et sens réglables | PWM 20 kHz, GPIO 4 et 5 |
| Relais | coupe l'alimentation du moteur (contact ouvert au repos) | GPIO 7 |
| MPU6050 | vibrations sur 3 axes, collé sur le moteur | I2C 0x68, FIFO à 500 Hz |
| INA226 | courant et tension du moteur | I2C 0x40 |
| HC-020K + disque à 20 fentes | vitesse du rouleau | GPIO 11 |
| DS18B20 | température | 1-Wire, GPIO 10 |
| Ventilateur (module L9110) | refroidissement | GPIO 16 |
| Servo SG90 | barrière d'alimentation | PWM 50 Hz, GPIO 6 |
| Écran OLED SSD1306, 3 LED, buzzer | information de l'opérateur | I2C 0x3C, GPIO 12, 13, 14, 17 |
| Bouton d'arrêt d'urgence, bouton d'acquittement | sécurité locale | GPIO 15 et 18 |

Le moteur, le ventilateur et le servo sont alimentés par une batterie USB, l'ESP32 par le port USB du PC, avec une masse commune. Le relais est placé en amont du moteur et de la mesure de courant : sans ordre de l'ESP32, le moteur n'est pas alimenté (**sécurité positive**). Le ventilateur est branché **avant** le relais, pour pouvoir refroidir même moteur coupé.

### Pourquoi ces capteurs

| Capteur | Ce qu'il apporte | Pourquoi lui |
| --- | --- | --- |
| **MPU6050** (accéléromètre) | la signature vibratoire : un balourd ou un frottement modifie le spectre | bon marché, FIFO intégrée qui permet 500 Hz sans perte ; limite : bande passante d'environ 260 Hz, insuffisante pour des défauts de roulement |
| **INA226** (courant, tension) | l'image du couple : une surcharge fait monter le courant ; la tension révèle une batterie vide ou une coupure | convertisseur 16 bits, mesure de précision par shunt, I2C partagé |
| **HC-020K** (vitesse) | le retour de la régulation, et une grandeur de cohérence pour l'IA et l'IDS | simple, sortie numérique ; la vitesse est mesurée par **durée entre fentes** plutôt que par comptage |
| **DS18B20** (température) | surchauffe du moteur : ventilation puis arrêt | numérique, étalonné, 1-Wire |

Les vibrations seules ne suffisent pas : à 180 tr/min, une machine saine vibre autant qu'une machine avec balourd à 120 tr/min. Le **courant et la vitesse** donnés à l'IA lèvent cette ambiguïté.

### Logiciel embarqué

Le firmware est écrit en C avec **ESP-IDF 6.1.1** et **FreeRTOS**. Il comporte huit tâches, réparties sur les deux cœurs : les tâches temps réel sur le cœur 1, les services sur le cœur 0.

| Tâche | Cœur | Priorité | Période | Rôle |
| --- | --- | --- | --- | --- |
| `safety_task` | 1 | 24 | 10 ms | arrêt d'urgence, défauts, acquittement |
| `sensor_task` | 1 | 20 | 20 ms | lecture des capteurs, vidage de la FIFO vibrations |
| `control_task` | 1 | 18 | 50 ms | PID, moteur, ventilateur, barrière |
| `ai_task` | 0 | 10 | 500 ms | FFT, modèle, indice de santé |
| `net_task` | 0 | 8 | événements | Wi-Fi, MQTT sur TLS, commandes |
| `display_task` | 0 | 5 | 200 ms | OLED, LED, buzzer |
| `collect_task` | 0 | 4 | 20 ms | envoi des vibrations brutes au PC (collecte de données) |
| `perf_task` | 0 | 1 | 10 s | charge processeur, rapports de mesure |

Les mesures circulent par une **boîte aux lettres** (file FreeRTOS de taille 1, toujours la dernière valeur) ; les vibrations vont dans un tampon circulaire de 4096 échantillons en PSRAM, lu par l'IA. La machine à états a quatre états :

| État | Entrée | Comportement | Sortie |
| --- | --- | --- | --- |
| ARRÊT | démarrage, commande STOP | relais ouvert, barrière fermée | commande START |
| NORMAL | START | régulation à la consigne, barrière ouverte, LED verte | STOP, panne, défaut |
| DÉGRADÉ | indice de santé < 40 pendant 10 s | vitesse limitée à 150 tr/min, consignes refusées, barrière fermée, LED orange | STOP puis START |
| ALARME | arrêt d'urgence, surintensité, blocage, surchauffe, sous-tension | relais ouvert, buzzer, LED rouge | acquittement **local** uniquement |

### Réseau et supervision

| Sujet MQTT | Émetteur | Contenu |
| --- | --- | --- |
| `usine/conv01/telemetry` | ESP32 | vitesse, consigne, courant, tension, température, état, mémoire (1/s) |
| `usine/conv01/health` | ESP32 | indice de santé, classe, probabilités, temps d'inférence (1/s) |
| `usine/conv01/state`, `status` | ESP32 | changement d'état (retenu) ; en ligne / hors ligne (dernière volonté) |
| `usine/conv01/alarm` | ESP32 | défauts, commandes rejetées, alerte de santé |
| `usine/conv01/cmd` | Node-RED seul | `start`, `stop`, `setpoint`, signées |
| `ids/alert` | IDS | alertes de sécurité |

## Temps réel et sûreté de fonctionnement

### Régulation de vitesse

Le moteur ne démarre qu'au-delà de 70 à 75 % de rapport cyclique (zone morte mesurée). Le PID produit donc un effort de 0 à 1, converti en rapport cyclique `0,70 + 0,30 × u`. Un régulateur proportionnel seul laissait un écart de 80 tr/min ; l'ajout d'une action intégrale (avec anti-emballement) l'annule. Résultat : **180 tr/min atteints en 4 s environ, ±15 tr/min** en régime établi. La vitesse est mesurée par la durée entre fentes, moyennée sur un tour, avec un filtre qui rejette les fronts parasites du capteur optique.

### Sécurité locale

La tâche de sécurité, la plus prioritaire, vérifie toutes les 10 ms :

| Défaut | Seuil | Réaction |
| --- | --- | --- |
| arrêt d'urgence | appui (interruption GPIO 15) | ALARME, relais ouvert |
| surintensité | > 250 mA pendant 200 ms | ALARME |
| moteur bloqué ou capteur de vitesse en panne | commande ≥ 75 % et 0 tr/min pendant 1 s | ALARME |
| surchauffe | > 60 °C | ALARME |
| sous-tension (batterie vide ou en veille) | < 2,5 V pendant 300 ms | ALARME |
| mesures figées | données de plus de 100 ms | ALARME |

La sortie d'ALARME exige un **acquittement local** au bouton : aucune commande réseau ne peut relancer une machine en défaut. Un **chien de garde** (watchdog) redémarre la carte si une tâche critique ne répond plus pendant 1 s.

### Mesures

| Mesure | Résultat | Cible | Test |
| --- | --- | --- | --- |
| Arrêt d'urgence → relais coupé | **24,6 et 26,8 ms** (2 essais) | < 100 ms (fiche) | T2.7 |
| Période de `sensor_task` (20 ms) | écart max **0,45 ms**, 0 retard > 1 ms sur ~4 500 cycles, IA active | < 1 ms | T1.12 / T5.8 |
| Échantillonnage des vibrations | **500 Hz**, 0 débordement de FIFO | 500 Hz | T5.1 |
| Charge processeur (machine à l'arrêt) | cœur 0 ≈ **12 %**, cœur 1 ≈ **6 %** | cœur 1 < 50 % | T7.2 |
| Ventilateur | marche à **35,3 °C**, arrêt à **32,0 °C** | hystérésis 35 / 32 °C | T2.4 |

### Un problème résolu : l'inversion de priorité

> **Symptôme.** Avec l'IA active, la tâche des capteurs, la plus prioritaire après la sécurité, prenait 2 à 7 retards de 3 à 15 ms toutes les 10 secondes ; sa lecture des capteurs durait parfois 35 ms au lieu de 3.

Deux premières pistes, corrigées mais insuffisantes : la tâche écrivait elle-même ses lignes de journal sur le port série (12 ms par ligne à 115 200 bauds), et l'écran envoyait ses huit lignes d'affilée sur le bus I2C. La mesure de la durée de lecture a montré la vraie cause.

Le bus I2C est partagé entre les capteurs et l'écran, et protégé par le pilote d'ESP-IDF avec un **sémaphore binaire**, qui n'a pas d'héritage de priorité. Quand la tâche de l'écran (priorité 5) tenait le bus, la tâche de l'IA (priorité 10, même cœur) l'interrompait pendant ses 27 ms de calcul : le bus restait pris, et la tâche des capteurs (priorité 20) attendait une tâche moins prioritaire qu'elle. C'est une **inversion de priorité**, le défaut qui a fait redémarrer la sonde Mars Pathfinder en 1997.

Le remède : un **mutex** FreeRTOS, qui fait hériter temporairement la tâche de l'écran de la priorité de la tâche qui attend. Résultat : plus aucun retard supérieur à 1 ms.

### Autres robustesses ajoutées

- **Sonde de température** : si son fil se coupe pendant une lecture, le périphérique RMT qui génère le protocole 1-Wire restait bloqué jusqu'au redémarrage. La tâche recrée maintenant le bus à chaque échec, et rejette une lecture de 0,0 °C exactement (trame vide qui passe le contrôle d'erreur). Sonde perdue : ventilateur en marche par précaution.
- **Barrière** : le servo n'est alimenté que 0,6 s par mouvement. Maintenu en position, il vibrait à 27 Hz assez fort (0,15 g) pour masquer un balourd aux yeux de l'IA.

## Chaîne de données et supervision

### Communication

L'ESP32 se connecte au Wi-Fi (adresse obtenue en 6 à 8 s), règle son horloge par SNTP, puis ouvre une session **MQTT sur TLS mutuel** vers Mosquitto (port 8883, connexion en **1,7 à 1,9 s**). Il publie sa télémétrie et son état de santé chaque seconde. Un message de **dernière volonté** (`offline`) est publié par le broker si la carte disparaît.

### Supervision

Node-RED reçoit les messages, les écrit dans **InfluxDB** (base de séries temporelles) et relaie les alertes vers **Telegram**. Il porte aussi les boutons START, STOP et consigne, et **signe** chaque commande. **Grafana** affiche la vitesse et la consigne, le courant, la température, l'état, la jauge de santé, les probabilités de l'IA et les événements.

![Tableau de bord Grafana pendant une panne](../figures/capture_grafana.png 90)

### Mesures

| Mesure | Résultat | Test |
| --- | --- | --- |
| Points reçus dans InfluxDB | **589 sur 600** en 10 min (98 %) ; les manquants correspondent à un redémarrage de Node-RED | T3.10 |
| Détection d'une carte hors ligne | **12,6 s** après le dernier message | T3.6 |
| Reconnexion après arrêt du broker | reprise dans la seconde suivant le redémarrage, sans redémarrer la carte | T3.12 |
| Mémoire | RAM interne libre **139 Ko** (minimum 98 Ko), tas stable sur 1 h | T3.13, T5.7 |
| Endurance de 8 h (moteur arrêté) | [À COMPLÉTER le 21/12 : redémarrages, trous de données, mémoire] | T7.1 |

Limite : les mesures prises pendant une coupure réseau sont perdues (QoS 0, pas de mémoire tampon).

## Cybersécurité

### Modèle de menaces STRIDE

| Menace | Scénario | Contre-mesure | Preuve |
| --- | --- | --- | --- |
| **S**poofing (usurpation) | faux capteur ; faux broker | TLS mutuel, autorité de certification privée ECDSA P-256 ; l'ESP32 vérifie le broker | A3, A5 ✅ |
| **T**ampering (falsification) | consigne modifiée ou rejouée ; fausse télémétrie | signature HMAC-SHA256 + horodatage + compteur ; droits par appareil ; contrôle de cohérence | A2, A3, A6 ✅ |
| **R**epudiation | « je n'ai pas envoyé cet arrêt » | émetteur identifié par certificat ; rejets et changements d'état journalisés | partiel |
| **I**nformation disclosure | écoute du Wi-Fi ; vol de la carte | TLS ; (chiffrement de la flash non activé) | A1 ✅ ; A7 risque résiduel |
| **D**enial of service | inondation MQTT | sécurité locale indépendante du réseau ; détection par l'IDS ; taille des paquets limitée | A4 ✅ |
| **E**levation of privilege | client légitime qui commande la machine ; firmware malveillant | seul Node-RED peut écrire les commandes ; (Secure Boot non activé) | A3 ✅ ; A8 risque résiduel |

### Défense en profondeur

1. **PKI** : une autorité de certification privée (courbe elliptique P-256), un certificat par appareil (`conv01`, `nodered`, `ids`) et un pour le broker. Les clés privées ne quittent pas le PC et ne sont jamais versionnées.
2. **TLS mutuel** : le broker refuse tout client sans certificat signé par l'autorité ; l'ESP32 refuse un broker dont le certificat n'est pas signé par elle.
3. **Droits par appareil (ACL)** : le nom du certificat devient l'identité MQTT. `conv01` n'écrit que sous `usine/conv01/`, et seul `nodered` peut écrire les commandes.
4. **Commandes signées** : chaque commande porte une signature HMAC-SHA256 sur `commande|valeur|horodatage|compteur`. L'ESP32 vérifie la signature en temps constant, refuse un horodatage à plus de 30 s, et un compteur déjà utilisé ; le compteur est écrit en mémoire non volatile **avant** d'exécuter la commande, donc un rejeu échoue même après un redémarrage.
5. **Détection d'intrusion** : pour ce qu'un certificat valide permet encore (appareil compromis, inondation).

| Attaquant | TLS mutuel | Droits | Signature | IDS |
| --- | --- | --- | --- | --- |
| sans certificat, fausse autorité | **bloqué** | — | — | — |
| certificat valide, mauvais rôle | passe | **bloqué** | — | — |
| certificat de Node-RED volé | passe | passe | **bloqué** | — |
| appareil légitime compromis | passe | passe | sans objet | **détecté** |

### Attaques démontrées

Toutes les attaques ont été jouées contre la maquette, sur le réseau du projet, avec des scripts du dépôt (`pc/attacks/`). Les journaux sont dans `docs/attaques/`.

| Attaque | Description | Résultat |
| --- | --- | --- |
| **A1** écoute | capture Wireshark du Wi-Fi | 31 enregistrements TLS, tous chiffrés, aucun texte MQTT lisible |
| **A2** rejeu | rejeu d'une commande capturée, commande sans signature, valeur modifiée après signature | **4/4 rejetées** |
| **A3** usurpation | faux capteur sans certificat, avec une fausse autorité, client valide qui sort de ses droits | **5/5 bloquées** |
| **A4** inondation | appareil au certificat valide qui publie 200 messages/s pendant 5 min | détectée en **4,2 s** ; la machine continue de publier (294 mesures en 300 s) |
| **A5** faux broker | broker pirate à la place du vrai | **4/4 connexions refusées** par l'ESP32, 0 mesure livrée |
| **A6** télémétrie incohérente | mesures physiquement impossibles avec un certificat volé | détectées en **2 s** (2/2) |
| Scan TLS | 50 connexions avec un faux certificat | **0 acceptée**, alerte en 10,5 s |

Coût de la sécurité : connexion TLS mutuelle de l'ESP32 en 1,7 à 1,9 s, une fois au démarrage, sans fuite de mémoire.

### Détection d'intrusion (IDS)

L'IDS est un programme Python qui lit, en lecture seule, les messages MQTT et le journal du broker. Il combine :

- des **règles** explicables : inondation (plus de 5 fois le débit normal), commandes rejetées (3 en 1 min), connexions TLS refusées (5 en 1 min), certificat inconnu, carte hors ligne (30 s), mesures incohérentes (vitesse sans courant, commande sans vitesse) ;
- une **détection d'anomalie** par **Isolation Forest**, un modèle par client, entraîné uniquement sur du trafic normal découpé en fenêtres de 10 s (nombre de messages, taille moyenne, sujets, rejets, connexions).

Les alertes partent sur le sujet `ids/alert`, puis vers Telegram par Node-RED, avec un **anti-spam** (un message par type toutes les 5 min, avec le nombre d'alertes retenues).

| Test | Résultat |
| --- | --- |
| Inondation (A4) | alerte en 4,2 s ✅ |
| Certificat inconnu | alerte en 0,2 s ✅ |
| Télémétrie incohérente (A6) | alerte en 2 s ✅ |
| Commandes rejetées (A2) | alerte ✅ |
| Connexions TLS refusées | alerte en 10,5 s ✅ |
| Alarme machine → Telegram | moins de 10 s ✅ |
| Anti-spam | 6 alertes → 2 messages ✅ |
| Aucun jeton Telegram dans Git | ✅ |
| Fausses alertes sur 30 min de marche normale | [À COMPLÉTER le 21/12] |

### Risques résiduels

1. **Clés lisibles dans la flash** : sans chiffrement de la flash, une carte volée livre son identité et la clé de signature. Non activé car irréversible (eFuses).
2. **Firmware non signé** : pas de Secure Boot ni de mise à jour OTA signée ; le flash exige un accès physique USB.
3. **Clé de signature partagée** entre Node-RED et l'ESP32 : un PC compromis peut signer. Une signature asymétrique (ECDSA) l'éviterait.
4. **Répudiation partielle** : les commandes acceptées ne sont pas journalisées de façon signée.

## IA embarquée

### Sur quoi on s'est basé

Le principe vient de la **maintenance prédictive par analyse vibratoire** : chaque défaut mécanique laisse une signature dans le spectre des vibrations. Un balourd (masse décentrée sur une pièce qui tourne) produit une vibration à la fréquence de rotation et ses multiples ; une surcharge ou un frottement change le courant et déplace certaines bosses du spectre. On calcule ce spectre par **transformée de Fourier rapide (FFT)**.

L'outil est **Edge Impulse**, une plateforme de **TinyML** (apprentissage automatique pour microcontrôleurs) : elle prend des enregistrements étiquetés, calcule les caractéristiques, entraîne un petit réseau de neurones, le **quantifie** en entiers 8 bits et l'exporte en bibliothèque C++ intégrée au firmware. Les calculs utilisent les bibliothèques optimisées d'Espressif (ESP-NN pour le réseau, esp-dsp pour la FFT).

### Ce que fait concrètement l'IA

Toutes les 500 ms, l'ESP32 prend la dernière seconde de mesures (500 échantillons de vibrations sur 3 axes, plus le courant et la vitesse), et le modèle répond par trois probabilités : **normal**, **balourd**, **surcharge**.

1. **Caractéristiques vibratoires** : filtre passe-haut, FFT sur 256 points pour chaque axe, spectre en échelle logarithmique, pics principaux et énergie par bande → 399 valeurs.
2. **Caractéristiques de procédé** : moyenne, minimum, maximum, valeur efficace et écart-type du courant et de la vitesse → 10 valeurs.
3. **Réseau de neurones** dense, 409 entrées → 20 → 10 → 3 sorties, quantifié en int8.
4. **Indice de santé** : moyenne glissante de `100 × p(normal)`. Sous 70 pendant 10 s : ALERTE (LED orange, message de maintenance). Sous 40 pendant 10 s : DÉGRADÉ (vitesse limitée, barrière fermée). L'IA ne peut ni arrêter la machine ni la relancer.

### Données

Les trois classes ont été provoquées sur la maquette : **normal** (tapis vide), **balourd** (quatre pièces de monnaie collées au bord du rouleau, environ 20 g), **surcharge** (gomme calée sur le tapis qui freine). Chaque classe est enregistrée à 120, 150 et 180 tr/min, en lisant les vibrations brutes par le port série (paquets contrôlés, **0 échantillon perdu**), puis découpée en segments de 10 s.

| Séance | Segments | Contenu |
| --- | --- | --- |
| 19 déc. | 270 | 3 classes × 3 vitesses × 5 min |
| 20 déc. midi | 161 | 3 classes, 3 min par vitesse |
| 20 déc., autre pose des pièces | 54 | balourd |
| 20 déc. soir, convoyeur à sa place définitive | 162 | 3 classes |
| 20 déc. soir, convoyeur pendant son déplacement | 54 | normal |
| **Total (modèle 3)** | **701** | |

![Spectre vertical des trois classes à 180 tr/min : le balourd ajoute un pic vers 15-25 Hz, la surcharge déplace la bosse principale](../figures/vibrations_spectre.png 75)

### Performances sur la puce

| Mesure | Résultat | Cible (fiche) |
| --- | --- | --- |
| Latence d'une inférence | **27 ms** (FFT 25 ms, réseau 1,4 ms) | < 50 ms |
| Taille du réseau | 22 Ko de flash, 1,7 Ko de RAM | — |
| RAM interne restante | 139 Ko (assez pour TLS) | > 100 Ko |
| Panne → mode DÉGRADÉ | 18,5 s | < 20 s |

Sans optimisation, l'inférence prenait 115 ms : la FFT générique recalculait ses tables en double précision, que l'ESP32-S3 ne calcule pas en matériel. Le passage à la FFT d'esp-dsp et aux noyaux ESP-NN l'a ramenée à 27 ms.

### Résultats

Dans Edge Impulse, les modèles atteignent **99 à 100 %** sur leurs données de test. Ce chiffre est **trompeur** : les segments de test sont voisins de ceux d'entraînement, issus des mêmes enregistrements. La vraie mesure est faite **en direct, sur une séance que le modèle n'a jamais vue**, en comptant chaque réponse publiée par la carte.

| Modèle | Entraîné sur | Testé en direct sur | Total | Normal | Balourd | Surcharge |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | 19 déc. | 20 déc. midi | **80 %** (58 % avec une pose de balourd trop faible) | 91 % | 69 % (16 %) | 87 % |
| 2 | 19 + 20 déc. midi | 20 déc. soir | **73 %** (82 % avec le premier essai normal du soir) | 57 % | 61 % | **100 %** |

![Matrice de confusion du modèle 2 sur la séance du soir](../figures/ia_confusion_j2_modele2.png 55)

Lecture de ces résultats :

- **Détecter qu'il y a une panne fonctionne** : balourd ou surcharge sont reconnus comme une panne dans **1042 cas sur 1043**. La machine aurait ralenti à chaque fois.
- **Nommer la panne est plus difficile** : le balourd est souvent pris pour une surcharge, car les deux augmentent les vibrations.
- **Les fausses pannes** apparaissent quand la machine saine sonne différemment de l'entraînement.
- **Ajouter des séances** aide plus que changer les réglages du réseau. Un outil de **rejeu sur PC** (le SDK d'Edge Impulse compilé sous Windows) reproduit les réponses de la carte à 3 points près et a permis de le vérifier sans refaire d'essais.

> **La dérive des données.** Le soir, le convoyeur a été déplacé sur la table. La machine saine s'est mise à vibrer davantage vers 146 Hz, comme une machine en surcharge : à 120 tr/min, le modèle 2 a annoncé « surcharge » 171 fois sur 173, alors que le courant était normal. Un modèle appris à un endroit se trompe quand la machine change de place. En industrie, on recalibre ou on réentraîne après chaque installation. Le modèle 3 a été entraîné sur toutes les séances, y compris dans la position définitive.

Le **modèle 3** (701 segments) est installé sur la carte. Au rejeu, il reconnaît mieux la marche normale sur un essai jamais vu (tapis décalé : 67 → 95 %), mais moins bien un balourd faible. Il n'a pas été testé en direct sur une nouvelle séance, par manque de temps.

### Limites et pistes

- Objectif de la fiche (≥ 90 % sur une nouvelle séance) **non atteint** : 73 à 82 %.
- Le MPU6050 ne voit pas au-delà de 250 Hz environ : un accéléromètre plus rapide (ADXL345) élargirait les défauts visibles.
- Pistes : plus de séances, réentraînement sur site, détection d'anomalie non supervisée (apprendre seulement la marche normale), séparer « panne ou pas » de « quelle panne ».

## Outils utilisés

| Outil | Rôle |
| --- | --- |
| **ESP-IDF 6.1.1** + **FreeRTOS** | cadre de développement et système temps réel de l'ESP32 |
| **VS Code** + extension Espressif | édition, compilation, flash, moniteur série |
| Composants ESP-IDF : esp-mqtt, esp-tls (Mbed TLS 4), esp-dsp, esp_lcd, ds18b20, onewire_bus, cJSON | MQTT, TLS, FFT, écran, sonde, JSON |
| **Edge Impulse** | préparation des données, caractéristiques, entraînement et export du modèle |
| **Mosquitto 2.1** | broker MQTT avec TLS mutuel et ACL |
| **Node-RED 5** | traitement des messages, signature des commandes, alertes |
| **InfluxDB 2.10** | stockage des séries temporelles |
| **Grafana** | tableau de bord |
| **Telegram** (bot) | alertes sur téléphone |
| **OpenSSL** | création de la PKI (autorité, certificats) |
| **Python 3.13** : paho-mqtt, pyserial, pandas, NumPy, SciPy, scikit-learn, matplotlib | collecte de données, tests, attaques, IDS (Isolation Forest), figures |
| **Wireshark** | preuve du chiffrement (A1) |
| **Git** | versionnement, avec exclusion des secrets |
| **Visual Studio Build Tools** | compilation du SDK de l'IA sur PC (outil de rejeu) |
| **LaTeX** (MiKTeX, LuaLaTeX) | mise en page du rapport et de la feuille de route |
| Assistant IA conversationnel (Claude) | aide à la conception, au code, au diagnostic et à la rédaction |

## Sites et documentations de référence

| Site | Rôle dans le travail |
| --- | --- |
| docs.espressif.com (ESP-IDF Programming Guide) | pilotes (I2C, LEDC, RMT, GPIO), FreeRTOS SMP, TLS, NVS, watchdog |
| components.espressif.com | composants ajoutés au projet (MQTT, esp-dsp, DS18B20) |
| studio.edgeimpulse.com et docs.edgeimpulse.com | entraînement, test et export du modèle |
| mosquitto.org (documentation) | configuration du TLS mutuel, des ACL, du journal |
| nodered.org | flux, nœuds MQTT, InfluxDB et HTTP |
| docs.influxdata.com | InfluxDB 2, langage Flux |
| grafana.com/docs | tableau de bord, source InfluxDB |
| core.telegram.org/bots (BotFather) | création du bot et API d'envoi des messages |
| Fiches techniques (datasheets) des composants : MPU6050, INA226, DS18B20, DRV8833, SSD1306 | registres, calibrations, limites |
| freertos.org | ordonnancement, mutex et héritage de priorité |
| scikit-learn.org | Isolation Forest |
| Microsoft (STRIDE), OWASP IoT Top 10 | modèle de menaces |

## Produit final et comparaison aux objectifs

| Objectif initial (fiche) | Obtenu | Statut |
| --- | --- | --- |
| Maquette de ligne de production : convoyeur, ventilation, barrière | convoyeur régulé, ventilateur, barrière par servo | ✅ |
| Mesurer vibrations, courant, tension, température, vitesse | les cinq, à 50 Hz ; vibrations à 500 Hz sans perte | ✅ (vibrations à 500 Hz au lieu de 1 kHz) |
| IA embarquée + indice de santé | 3 classes en 27 ms, indice 0–100, mode dégradé | ✅ ; précision 73–82 % au lieu de 90 % ⚠️ |
| Boucle fermée : PID, dégradé, arrêt, ventilation | tous en place | ✅ |
| Sécurité de bout en bout | TLS mutuel, ACL, commandes signées, IDS | ✅ ; Secure Boot et flash chiffrée non activés ❌ |
| Attaques réelles chiffrées | A1 à A6 + scan TLS démontrés | ✅ ; A7, A8 non réalisées |
| Supervision et alertes | Grafana, Telegram < 10 s | ✅ (cible fiche < 5 s : non chronométré précisément) |
| Reproductibilité | dépôt Git, README, scripts | ✅ |

Ce qui a été ajouté en cours de route : la barrière pilotée par l'état, la reprise automatique de la sonde de température, l'outil de rejeu de l'IA sur PC et le diagnostic de l'inversion de priorité.

## Bilan et perspectives

Le projet montre qu'un microcontrôleur à bas coût peut à la fois **réguler une machine, la surveiller par IA et la protéger**, à condition de séparer clairement les responsabilités : la sécurité des personnes en local et en priorité maximale, l'IA en conseil (elle ralentit, elle n'arrête pas), et la cybersécurité en couches successives.

Ce qui a été le plus formateur :

- **Mesurer avant de corriger** : l'inversion de priorité n'a été trouvée qu'en mesurant la durée de chaque étape, après deux hypothèses fausses.
- **Évaluer honnêtement une IA** : 100 % en laboratoire, 73 à 82 % en conditions réelles ; la différence vient des données.
- **La sécurité est une chaîne** : chaque couche a été testée par une attaque qui franchit la précédente.

Perspectives : chiffrement de la flash et Secure Boot, mise à jour OTA signée, signature asymétrique des commandes, mémoire tampon hors ligne, davantage de séances de données et réentraînement sur site.

## Annexes

### A. Installation

La procédure complète est dans le `README.md` du dépôt : prérequis, création de la PKI, secrets, compilation, lancement des services, tests et attaques.

### B. Arborescence du dépôt

| Dossier | Contenu |
| --- | --- |
| `main/` | firmware : tâches, réseau, sécurité, IA, écran |
| `components/` | régulateur PID, modèle d'IA et son pont C |
| `pc/mosquitto`, `pc/nodered`, `pc/grafana`, `pc/pki` | supervision et certificats |
| `pc/collect`, `pc/ids`, `pc/attacks`, `pc/tests`, `pc/ml` | données, IDS, attaques, essais, figures |
| `docs/` | feuille de route, preuves d'attaques, mesures, figures, rapport |

### C. Journal de bord

| Date | Étape |
| --- | --- |
| 6–7 déc. | environnement, squelette, capteurs (lot 1) |
| 10–13 déc. | moteur, PID, sécurité (lot 2) ; MQTT et supervision (lot 3) ; TLS mutuel, signature, attaques A1–A5 (lot 4) |
| 18 déc. | passage à la batterie USB, réglage de l'intégrale du PID |
| 19 déc. | vibrations à 500 Hz, collecte des données, modèle 1 intégré |
| 20 déc. | indice de santé, Telegram, modèles 2 et 3, inversion de priorité, sonde, barrière, IDS et attaques A4/A6 (lot 6) |
| 21–23 déc. | endurance, mesures finales, rapport, démonstration |
