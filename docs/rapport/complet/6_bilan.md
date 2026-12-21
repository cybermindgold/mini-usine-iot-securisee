## Résultats d'ensemble et analyse

| Domaine (fiche, section 11) | Mesure | Cible | Obtenu | Statut |
| --- | --- | --- | --- | --- |
| Embarqué | gigue d'acquisition | aucune perte | écart max 0,45 ms, 0 échantillon perdu | ✅ |
| Embarqué | RAM libre après 1 h | pas de fuite | stable à 400 octets près | ✅ |
| Sécurité fonctionnelle | erreur de vitesse | < 10 % | ±15 tr/min à 180 (8 %) | ✅ |
| Sécurité fonctionnelle | arrêt d'urgence → moteur coupé | < 100 ms | 25 ms | ✅ |
| IA | précision par séance | ≥ 90 % | 73 à 80 % (détection de panne : 99,9 %) | ❌ |
| IA | latence | < 50 ms | 27 ms | ✅ |
| IA | effet de la quantification int8 | perte < 3 points | identique au modèle flottant dans Edge Impulse | ✅ |
| Réseau | perte de messages | < 1 % | 98 % reçus (redémarrage de Node-RED) | ⚠️ |
| Cyber | handshake TLS | mesuré | 1,7 à 1,9 s, ECDSA P-256 | ✅ (RSA non comparé) |
| Cyber | détection des attaques | ≥ 90 % | 7/7 bloquées ou détectées | ✅ |
| Cyber | fausses alertes | faibles (≤ 2 en 30 min) | 0 en 30 min (après ajout du trafic moteur en marche) | ✅ |
| Énergie | surcoût de TLS | mesuré | non mesuré | ❌ |
| Disponibilité | endurance | 8 h sans incident | 8 h 10 : 0 redémarrage, 0 trou > 1,1 s, mémoire stable (pas de fuite) | ✅ |
Tableau : Résultats comparés aux critères de la fiche de projet.

**Analyse.** Tout ce qui relève du temps réel, de la sûreté et de la cybersécurité atteint ou dépasse les objectifs. Le point faible est la précision de l'IA en conditions réelles : le modèle détecte presque toujours qu'il y a une panne, mais en nomme mal le type, et il est sensible à tout changement de la machine. La cause est identifiée (quantité et variété des données) et la piste de correction aussi.

## Problèmes rencontrés et solutions

| Problème | Cause | Solution |
| --- | --- | --- |
| Le relais ne collait pas | la broche 5 V de la carte ne fournit rien (pont non soudé) | bobine alimentée par la source du moteur |
| Moteur à 20–30 tr/min pour 180 demandés | piles faibles, mauvais contacts | batterie USB |
| Vitesse de 800 à 1500 tr/min, rouleau immobile | oscillation du comparateur du codeur | filtre : écart minimal de 5 ms mesuré depuis le dernier front |
| Codeur : 2–3 fentes vues par tour | disque mal centré | disque recentré, 20 fentes vues |
| PID : écart de 80 tr/min | correcteur proportionnel seul | ajout de l'intégrale, avec anti-emballement |
| Cinq fausses alertes de FIFO par minute | compteur de FIFO lu pendant l'écriture | ne lire que les échantillons complets |
| Vibrations presque nulles | MPU6050 posé sur la breadboard | collé sur le boîtier du moteur |
| La carte ne trouvait plus le broker | l'adresse IP du PC changeait (DHCP) | adresse IP fixe et certificat du broker réémis |
| Fonctionnement sain classé en panne (21/12) : DÉGRADÉ 16 s après chaque START | état mécanique modifié après les essais et les manipulations ; vitesse mesurée 10 % trop basse pour la même commande | remise en état mécanique (codeur, rouleau, tapis) : indice de santé revenu à 86–99 en marche normale |
| Ventilateur qui ne démarre pas seul | environ 3,5 V au moteur après le pont L9110 : couple de démarrage insuffisant | commande vérifiée (ordre bien donné) ; correction matérielle prévue : alimentation 5 V séparée |
| IDS : 10 fausses alertes en marche | modèle appris moteur arrêté seulement (messages plus courts) | 20 min de marche ajoutées à l'apprentissage : 0 alerte |
| Inférence en 115 ms | assembleur ESP-NN vide ; FFT en double précision | option de compilation, FFT d'esp-dsp : 27 ms |
| Alarme « tension trop basse » au démarrage | batterie USB en veille quand le moteur est arrêté | réveiller la batterie avant START ; départ déclenché par l'acquittement |
| L'IA passait en DÉGRADÉ pendant les enregistrements | indice de santé actif pendant la collecte | pas de demande de DÉGRADÉ en mode collecte |
| Retards de 3 à 15 ms de la tâche des capteurs | inversion de priorité sur le bus I2C | mutex à héritage de priorité |
| Sonde de température bloquée | canal RMT figé après une coupure en cours de lecture | recréation du bus à chaque échec |
| Ventilateur instable | fil de commande (GPIO 16) en l'air | fil remis et fixé |
| Servo qui vibre | servo maintenu en position en permanence | servo relâché après chaque mouvement |
| Fausses « surcharges » de l'IA | convoyeur déplacé (dérive des données) | réentraînement sur toutes les positions (modèle 3) |
Tableau : Problèmes rencontrés et solutions apportées.

## Outils et sites utilisés

### Outils

| Outil | Rôle dans le projet |
| --- | --- |
| **ESP-IDF 6.1.1** et **FreeRTOS** | cadre de développement et noyau temps réel de l'ESP32-S3 |
| **VS Code** et extension Espressif | édition, compilation, flash, moniteur série |
| Composants ESP-IDF : esp-mqtt, esp-tls (Mbed TLS 4), esp-dsp, ESP-NN, esp_lcd, ds18b20, onewire_bus, cJSON | MQTT, TLS, FFT, réseau de neurones, écran, sonde, JSON |
| **Edge Impulse** | préparation des données, caractéristiques, entraînement, test et export du modèle |
| **Mosquitto 2.1** | broker MQTT, TLS mutuel, ACL, journal |
| **Node-RED 5** | traitement des messages, signature des commandes, alertes |
| **InfluxDB 2.10** | base de séries temporelles |
| **Grafana** | tableau de bord |
| **Telegram** (bot) | alertes sur téléphone |
| **OpenSSL** | PKI : autorité, certificats |
| **Python 3.13** : paho-mqtt, pyserial, pandas, NumPy, SciPy, scikit-learn, matplotlib | collecte, tests, attaques, IDS, figures |
| **Wireshark** | preuve du chiffrement |
| **Git** | versionnement, secrets exclus |
| **Visual Studio Build Tools** | compilation du SDK de l'IA sur PC (outil de rejeu) |
| **LaTeX** (MiKTeX, LuaLaTeX) | mise en page des documents |
| Assistant IA conversationnel (Claude) | aide à la conception, au code, au diagnostic et à la rédaction |
Tableau : Outils utilisés.

### Sites et documentations

| Site | Rôle dans le travail |
| --- | --- |
| docs.espressif.com | guide de programmation ESP-IDF : pilotes I2C, LEDC, RMT, GPIO ; FreeRTOS SMP ; TLS ; NVS ; chien de garde |
| components.espressif.com | registre des composants ajoutés (MQTT, esp-dsp, DS18B20) |
| studio.edgeimpulse.com, docs.edgeimpulse.com | entraînement, test, export du modèle ; documentation des blocs |
| mosquitto.org | configuration du TLS mutuel, des ACL et du journal |
| nodered.org | nœuds MQTT, InfluxDB, HTTP ; fonctions |
| docs.influxdata.com | InfluxDB 2 et langage Flux |
| grafana.com/docs | tableaux de bord, source InfluxDB |
| core.telegram.org/bots | BotFather et API d'envoi de messages |
| fiches techniques MPU6050, INA226, DS18B20, DRV8833, SSD1306 | registres, calibration, limites |
| freertos.org | ordonnancement, sémaphores, mutex et héritage de priorité |
| scikit-learn.org | Isolation Forest |
| Microsoft (STRIDE), OWASP IoT Top 10 | méthode d'analyse des menaces |
Tableau : Sites de référence et leur rôle.

## Commandes de vérification

```sh Compiler et flasher le firmware (terminal ESP-IDF)
idf.py build
idf.py -p COM13 flash monitor
```

```sh Lancer la supervision et l'IDS
mosquitto.exe -c pc\mosquitto\mosquitto.conf
powershell -ExecutionPolicy Bypass -File pc\nodered\start-nodered.ps1
pc\.venv\Scripts\python pc\ids\ids.py
```

```sh Observer la carte avec le certificat de l'IDS
mosquitto_sub --cafile ca.crt --cert ids.crt --key ids.key -h localhost -p 8883 -t "usine/#" -v
```

```sh Tests de sécurité et attaques
powershell -File pc\tests\test-mtls.ps1          # TLS mutuel et ACL (9 cas)
powershell -File pc\tests\test-hmac.ps1          # commandes signees
pc\.venv\Scripts\python pc\attacks\a2_replay.py      # rejeu
pc\.venv\Scripts\python pc\attacks\a4_flood.py       # inondation
pc\.venv\Scripts\python pc\attacks\a6_fake_telemetry.py
```

```sh Mesurer l'IA en direct sur une nouvelle séance
pc\.venv\Scripts\python pc\tests\seance.py --label balourd --session j3 --minutes 3 --attend 600
pc\.venv\Scripts\python pc\ml\report_plots.py      # figures du rapport
```

## *Conclusion et perspectives

Ce projet répond à sa problématique : la mini-usine **se surveille elle-même**, reconnaît une panne grâce à une IA exécutée sur un microcontrôleur à quelques euros, **ralentit seule** quand sa santé se dégrade, reste **sûre sans réseau**, et **résiste aux attaques** testées, de l'écoute à l'appareil compromis.

Trois enseignements dépassent la maquette :

- **Mesurer avant de corriger.** L'inversion de priorité n'a été trouvée qu'en mesurant chaque étape, après deux hypothèses plausibles mais fausses.
- **Évaluer honnêtement une IA.** 100 % en laboratoire, 73 à 80 % en conditions réelles : l'écart vient des données, pas de l'algorithme, et un simple déplacement de la machine suffit à tromper le modèle.
- **La sécurité est une chaîne.** Chaque couche a été éprouvée par une attaque qui franchissait la précédente ; l'IDS couvre ce que les certificats ne peuvent pas empêcher.

Les suites naturelles : chiffrement de la flash et Secure Boot, mise à jour OTA signée, signature asymétrique des commandes, mémoire tampon hors ligne, et surtout davantage de données d'entraînement, avec un réentraînement sur site.

## *Annexes

### A. Installation

La procédure complète figure dans le `README.md` du dépôt : prérequis, création de la PKI, secrets, compilation, lancement des services, tests et attaques.

### B. Organisation du dépôt

| Dossier | Contenu |
| --- | --- |
| `main/` | firmware : tâches, sécurité, capteurs, commande, réseau, IA, écran |
| `components/pid`, `components/health_model` | régulateur PID ; modèle d'IA exporté et son pont C |
| `pc/mosquitto`, `pc/nodered`, `pc/grafana`, `pc/pki` | supervision et certificats |
| `pc/collect`, `pc/ids`, `pc/attacks`, `pc/tests`, `pc/ml` | données, IDS, attaques, essais, figures |
| `docs/feuille_de_route`, `docs/attaques`, `docs/mesures`, `docs/rapport` | feuille de route, preuves, mesures, ce rapport |
Tableau : Organisation du dépôt Git.

### C. Tableau des tests

| Lot | Tests | Statut |
| --- | --- | --- |
| 1 Capteurs | T1.1 scan I2C, T1.6 identité, T1.12 période | ✅ ; T1.7 et T1.8 (comparaison au multimètre) non faits |
| 2 Commande et sécurité | T2.1, T2.2 caractéristique, T2.3 servo, T2.4 ventilateur, T2.7 arrêt d'urgence | ✅ ; T2.7 sur 2 essais au lieu de 10 ; T2.5, T2.6 non chiffrés |
| 3 Communication | T3.1, T3.3 à T3.10, T3.12, T3.13 | ✅ ; T3.2 (coupure de la box) non refait |
| 4 Cybersécurité | T4.2 à T4.14, A1 à A3, A5 | ✅ |
| 5 IA | T5.1, T5.6, T5.7, T5.8, T5.10 | ✅ ; T5.5 et T5.9 (précision en direct) non atteints ; T5.11 non fait |
| 6 Détection d'intrusion | T6.1, T6.3 à T6.10, A4, A6 | ✅ (T6.2 au 2e essai) |
| 7 Synthèse | T7.1 endurance, T7.2 charge processeur | ✅ |
Tableau : État des tests par lot.

### D. Journal de bord

| Date | Étape |
| --- | --- |
| 6 – 7 déc. | environnement, squelette, capture en clair ; capteurs validés (lot 1) |
| 10 – 12 déc. | moteur, paliers, servo, ventilateur, arrêt d'urgence, LED, buzzer |
| 13 déc. | défauts de sécurité ; lot 3 (MQTT, Node-RED, InfluxDB, Grafana) ; lot 4 (PKI, TLS mutuel, ACL, HMAC, attaques A1 à A5) |
| 18 déc. | batterie USB ; intégrale du PID |
| 19 déc. | vibrations à 500 Hz ; collecte ; modèle 1 dans Edge Impulse et sur la carte |
| 20 déc. | indice de santé, Telegram ; modèles 2 et 3 ; inversion de priorité ; sonde ; barrière ; IDS et attaques A4, A6 |
| 21 – 23 déc. | endurance, mesures finales, rapport, répétition de la démonstration |
| 24 déc. | démonstration |
Tableau : Journal de bord du projet.
