/*
 * sensor_task : acquisition des capteurs (fiche, BF2 et section 5.2).
 * Coeur 1, priorite 20, periode 20 ms.
 *
 * Lot 1, etape 1.1 : scan du bus I2C au demarrage (test T1.1).
 * A ajouter ensuite : MPU6050 (1.2-1.4), INA226 (1.5), DS18B20 (1.6),
 *                     codeur PCNT (1.7), boite aux lettres (1.8).
 */
#include <stdbool.h>
#include <stdlib.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_task_wdt.h"
#include "driver/gpio.h"
#include "ds18b20.h"
#include "onewire_bus.h"

#include "config.h"
#include "shared.h"
#include "tasks.h"

static const char *TAG = "sensors";

/* T1.1 : on attend exactement l'OLED (0x3C), l'INA226 (0x40) et le MPU6050 (0x68). */
static void check_i2c_bus(void)
{
    static const struct { uint8_t addr; const char *name; } expected[] = {
        { I2C_ADDR_OLED,    "OLED SSD1306" },
        { I2C_ADDR_INA226,  "INA226" },
        { I2C_ADDR_MPU6050, "MPU6050" },
    };
    const int n_expected = sizeof(expected) / sizeof(expected[0]);

    uint8_t found[16];
    int n = i2c_scan(found, sizeof(found));

    ESP_LOGI(TAG, "scan I2C : %d appareil(s)", n);
    for (int i = 0; i < n; i++) {
        const char *name = "inconnu";
        for (int j = 0; j < n_expected; j++) {
            if (found[i] == expected[j].addr) {
                name = expected[j].name;
            }
        }
        ESP_LOGI(TAG, "  0x%02X  %s", found[i], name);
    }

    int missing = 0;
    for (int j = 0; j < n_expected; j++) {
        bool seen = false;
        for (int i = 0; i < n; i++) {
            seen |= (found[i] == expected[j].addr);
        }
        if (!seen) {
            ESP_LOGW(TAG, "  0x%02X  %s ABSENT : verifier VCC 3,3 V, GND, SDA, SCL",
                     expected[j].addr, expected[j].name);
            missing++;
        }
    }
    if (missing == 0 && n == n_expected) {
        ESP_LOGI(TAG, "T1.1 OK : 0x3C, 0x40, 0x68");
    } else {
        ESP_LOGW(TAG, "T1.1 ECHEC : %d absent(s), %d en trop", missing, n - (n_expected - missing));
    }
}

/* Lit un registre de 16 bits (octet de poids fort en premier). */
static esp_err_t read_reg16(i2c_master_dev_handle_t dev, uint8_t reg, uint16_t *out)
{
    uint8_t buf[2];
    esp_err_t err = i2c_master_transmit_receive(dev, &reg, 1, buf, 2, 50);
    if (err != ESP_OK) {
        return err;
    }
    *out = (buf[0] << 8) | buf[1];
    return ESP_OK;
}

/* T1.6 : lit les registres d'identite 0xFE et 0xFF a l'adresse addr. */
static void identify(uint8_t addr)
{
    i2c_master_dev_handle_t dev;
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = I2C_FREQ_HZ,
    };
    if (i2c_master_bus_add_device(g_i2c_bus, &cfg, &dev) != ESP_OK) {
        return;
    }
    uint16_t manuf = 0, die = 0;
    esp_err_t e1 = read_reg16(dev, 0xFE, &manuf);
    esp_err_t e2 = read_reg16(dev, 0xFF, &die);
    ESP_LOGI(TAG, "0x%02X : fabricant=0x%04X (%s)  puce=0x%04X (%s)",
             addr, manuf, esp_err_to_name(e1), die, esp_err_to_name(e2));
    i2c_master_bus_rm_device(dev);
}

/* ===== INA226 : courant et tension du moteur (etape 1.5) =====
 * Shunt R100 = 0,1 ohm, plage +-81,92 mV -> courant max ~0,82 A.
 * CAL = 0,00512 / (LSB_courant x R_shunt) = 0,00512 / (0,0001 x 0,1) = 512 (exact). */
#define INA_REG_BUS        0x02
#define INA_REG_CURRENT    0x04
#define INA_REG_CAL        0x05
#define INA_CAL_VALUE      512
#define INA_BUS_LSB_V      0.00125f   /* 1 unite du registre tension = 1,25 mV */
#define INA_CURRENT_LSB_MA 0.1f       /* 1 unite du registre courant = 0,1 mA */

static i2c_master_dev_handle_t s_ina;   /* garde pour toute la duree du programme */

/* Ecrit un registre 16 bits : [numero du registre][octet fort][octet faible] */
static esp_err_t write_reg16(i2c_master_dev_handle_t dev, uint8_t reg, uint16_t val)
{
    uint8_t buf[3] = { reg, val >> 8, val & 0xFF };
    return i2c_master_transmit(dev, buf, sizeof(buf), 50);
}

static esp_err_t ina226_init(void)
{
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = I2C_ADDR_INA226,
        .scl_speed_hz = I2C_FREQ_HZ,
    };
    esp_err_t err = i2c_master_bus_add_device(g_i2c_bus, &cfg, &s_ina);
    if (err != ESP_OK) {
        return err;
    }
    return write_reg16(s_ina, INA_REG_CAL, INA_CAL_VALUE);
}

static esp_err_t ina226_read(float *volts, float *milliamps)
{
    uint16_t raw_bus = 0, raw_cur = 0;
    esp_err_t err = read_reg16(s_ina, INA_REG_BUS, &raw_bus);
    if (err == ESP_OK) {
        err = read_reg16(s_ina, INA_REG_CURRENT, &raw_cur);
    }
    *volts = raw_bus * INA_BUS_LSB_V;
    *milliamps = (int16_t)raw_cur * INA_CURRENT_LSB_MA;   /* (int16_t) : le courant peut etre negatif */
    return err;
}

/* ===== MPU6050 : accelerometre + gyroscope (etapes 1.2 a 1.4) =====
 * Registres de 8 bits. Demarre endormi (bit SLEEP de PWR_MGMT_1) : ecrire 0x00 pour le reveiller.
 * Mesures a la suite a partir de 0x3B : AX AY AZ TEMP GX GY GZ (2 octets signes chacun). */
#define MPU_REG_ACCEL      0x3B
#define MPU_REG_PWR_MGMT_1 0x6B
#define MPU_REG_WHO_AM_I   0x75
#define MPU_ACCEL_LSB_G    16384.0f   /* +-2 g       : 16384 unites = 1 g     */
#define MPU_GYRO_LSB_DPS   131.0f     /* +-250 deg/s : 131 unites = 1 deg/s   */

static i2c_master_dev_handle_t s_mpu;

/* Ecrit un registre de 8 bits : [numero du registre][valeur] */
static esp_err_t write_reg8(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(dev, buf, sizeof(buf), 50);
}

static esp_err_t mpu6050_init(void)
{
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = I2C_ADDR_MPU6050,
        .scl_speed_hz = I2C_FREQ_HZ,
    };
    esp_err_t err = i2c_master_bus_add_device(g_i2c_bus, &cfg, &s_mpu);
    if (err != ESP_OK) {
        return err;
    }

    uint8_t reg = MPU_REG_WHO_AM_I, who = 0;
    err = i2c_master_transmit_receive(s_mpu, &reg, 1, &who, 1, 50);
    ESP_LOGI(TAG, "MPU6050 WHO_AM_I = 0x%02X (attendu 0x68)", who);
    if (err != ESP_OK) {
        return err;
    }
    return write_reg8(s_mpu, MPU_REG_PWR_MGMT_1, 0x00);   /* reveil */
}

/* Lit les 14 octets en une seule transaction : les 6 valeurs viennent du meme echantillon.
 * Valeurs brutes converties en g et deg/s, SANS correction des decalages. */
static esp_err_t mpu6050_read_raw(float acc[3], float gyro[3])
{
    uint8_t reg = MPU_REG_ACCEL;
    uint8_t b[14];
    esp_err_t err = i2c_master_transmit_receive(s_mpu, &reg, 1, b, sizeof(b), 50);
    if (err != ESP_OK) {
        return err;
    }
    for (int i = 0; i < 3; i++) {
        int16_t raw_a = (int16_t)((b[2*i] << 8) | b[2*i + 1]);
        int16_t raw_g = (int16_t)((b[8 + 2*i] << 8) | b[9 + 2*i]);   /* apres les 2 octets TEMP */
        acc[i]  = raw_a / MPU_ACCEL_LSB_G;
        gyro[i] = raw_g / MPU_GYRO_LSB_DPS;
    }
    return ESP_OK;
}

/* ----- Calibration au demarrage -----
 * Chaque puce a un decalage de zero (accelero) et un biais (gyro) qui lui sont propres.
 * Carte IMMOBILE et A PLAT : on moyenne N lectures.
 *   gyro   : la moyenne est le biais (immobile -> 0 deg/s attendu)
 *   accelero : la moyenne moins (0, 0, 1 g), car a plat seule la pesanteur agit, sur Z. */
#define MPU_CAL_SAMPLES 200

static float s_acc_off[3], s_gyro_off[3];

static esp_err_t mpu6050_calibrate(void)
{
    float sum_a[3] = {0}, sum_g[3] = {0};
    int n = 0;
    for (int k = 0; k < MPU_CAL_SAMPLES; k++) {
        float a[3], g[3];
        if (mpu6050_read_raw(a, g) == ESP_OK) {
            for (int i = 0; i < 3; i++) {
                sum_a[i] += a[i];
                sum_g[i] += g[i];
            }
            n++;
        }
        vTaskDelay(pdMS_TO_TICKS(2));   /* 200 x 2 ms = 0,4 s */
    }
    if (n < MPU_CAL_SAMPLES / 2) {
        return ESP_FAIL;                /* trop de lectures ratees : on garde 0 comme decalage */
    }
    const float gravity[3] = { 0.0f, 0.0f, 1.0f };
    for (int i = 0; i < 3; i++) {
        s_acc_off[i]  = sum_a[i] / n - gravity[i];
        s_gyro_off[i] = sum_g[i] / n;
    }
    ESP_LOGI(TAG, "MPU6050 calibre sur %d mesures : offset a = %+.3f %+.3f %+.3f g, w = %+.2f %+.2f %+.2f deg/s",
             n, s_acc_off[0], s_acc_off[1], s_acc_off[2], s_gyro_off[0], s_gyro_off[1], s_gyro_off[2]);
    return ESP_OK;
}

/* Lecture corrigee : valeur brute moins le decalage mesure au demarrage. */
static esp_err_t mpu6050_read(float acc[3], float gyro[3])
{
    esp_err_t err = mpu6050_read_raw(acc, gyro);
    if (err != ESP_OK) {
        return err;
    }
    for (int i = 0; i < 3; i++) {
        acc[i]  -= s_acc_off[i];
        gyro[i] -= s_gyro_off[i];
    }
    return ESP_OK;
}

/* ===== MPU6050 : acquisition a 500 Hz par la FIFO (lot 5, etape 5.1) =====
 * 50 Hz suffisent a la regulation, pas aux vibrations : un defaut sur le moteur (rapport
 * 1:48, ~145 tr/s) ou ses harmoniques depasse vite 25 Hz. Nyquist : a 500 Hz, on voit
 * jusqu'a 250 Hz. La puce mesure SEULE a ce rythme et range l'accelerometre dans sa FIFO
 * (1024 octets = 170 echantillons = 340 ms) ; on la vide a chaque cycle de 20 ms
 * (~10 echantillons, 60 octets). sensor_task reste ainsi le seul utilisateur du MPU6050.
 *   CONFIG     (0x1A) = 1 : filtre anti-repliement ~184 Hz, gyro interne a 1 kHz
 *   SMPLRT_DIV (0x19) = 1 : 1 kHz / (1 + 1) = 500 Hz
 *   FIFO_EN    (0x23) = 0x08 : seulement l'accelerometre (6 octets : X, Y, Z poids fort d'abord)
 *   USER_CTRL  (0x6A) = 0x40 : FIFO active (0x04 : la vider)
 *   INT_STATUS (0x3A) bit 4 : FIFO_OFLOW_INT, debordement (remis a 0 par la lecture) */
#define MPU_REG_SMPLRT_DIV 0x19
#define MPU_REG_CONFIG     0x1A
#define MPU_REG_FIFO_EN    0x23
#define MPU_REG_INT_STATUS 0x3A
#define MPU_REG_USER_CTRL  0x6A
#define MPU_REG_FIFO_COUNT 0x72
#define MPU_REG_FIFO_RW    0x74
#define MPU_FIFO_SIZE      1024
#define MPU_FIFO_MAX_READ  32          /* echantillons lus par cycle au maximum (192 octets) */

static uint32_t s_fifo_overflows;       /* T5.1 : doit rester a 0 */

static esp_err_t read_regs(uint8_t reg, uint8_t *buf, size_t len)
{
    return i2c_master_transmit_receive(s_mpu, &reg, 1, buf, len, 50);
}

static esp_err_t mpu6050_fifo_start(void)
{
    esp_err_t err = write_reg8(s_mpu, MPU_REG_CONFIG, 0x01);
    if (err == ESP_OK) err = write_reg8(s_mpu, MPU_REG_SMPLRT_DIV, 0x01);
    if (err == ESP_OK) err = write_reg8(s_mpu, MPU_REG_USER_CTRL, 0x04);    /* vider */
    if (err == ESP_OK) err = write_reg8(s_mpu, MPU_REG_FIFO_EN, 0x08);
    if (err == ESP_OK) err = write_reg8(s_mpu, MPU_REG_USER_CTRL, 0x40);    /* activer */
    uint8_t st;
    if (err == ESP_OK) err = read_regs(MPU_REG_INT_STATUS, &st, 1);         /* efface l'indicateur */
    ESP_LOGI(TAG, "MPU6050 : FIFO a %d Hz (filtre 184 Hz) %s", VIB_RATE_HZ,
             err == ESP_OK ? "OK" : esp_err_to_name(err));
    return err;
}

/* Vide la FIFO dans le tampon circulaire. Renvoie le nombre d'echantillons lus, -1 si erreur. */
static int mpu6050_fifo_drain(void)
{
    uint8_t st, cnt[2];
    if (read_regs(MPU_REG_INT_STATUS, &st, 1) != ESP_OK ||
        read_regs(MPU_REG_FIFO_COUNT, cnt, 2) != ESP_OK) {
        return -1;
    }
    int count = (cnt[0] << 8) | cnt[1];
    /* Debordement : les plus vieux octets ont ete ecrases, la FIFO n'est plus alignee
     * sur 6 octets (on lirait Y a la place de X). On la vide et on repart proprement. */
    if ((st & 0x10) || count >= MPU_FIFO_SIZE - 6) {
        s_fifo_overflows++;
        write_reg8(s_mpu, MPU_REG_USER_CTRL, 0x44);
        return 0;
    }
    /* Un compteur non multiple de 6 n'est PAS une erreur : la puce ecrit les 6 octets d'un
     * echantillon l'un apres l'autre, on a pu lire pendant l'ecriture (19 dec. : 5 fausses
     * alertes en 60 s quand on vidait la FIFO dans ce cas). On ne lit que les echantillons
     * complets ; les octets en cours restent pour le cycle suivant, l'alignement est garde. */
    int n = count / 6;
    if (n > MPU_FIFO_MAX_READ) n = MPU_FIFO_MAX_READ;
    if (n == 0) return 0;

    uint8_t b[MPU_FIFO_MAX_READ * 6];
    if (read_regs(MPU_REG_FIFO_RW, b, n * 6) != ESP_OK) {   /* lecture en rafale de la FIFO */
        return -1;
    }
    vib_sample_t s[MPU_FIFO_MAX_READ];
    for (int i = 0; i < n; i++) {
        const uint8_t *p = &b[6 * i];
        s[i].x = (int16_t)((p[0] << 8) | p[1]);
        s[i].y = (int16_t)((p[2] << 8) | p[3]);
        s[i].z = (int16_t)((p[4] << 8) | p[5]);
    }
    vib_ring_push(s, n);
    return n;
}

/* ===== DS18B20 : temperature du moteur (etape 1.6) =====
 * Bus 1-Wire sur PIN_ONEWIRE, pull-up 4,7 kohm externe.
 * Une conversion 12 bits bloque ~800 ms (vTaskDelay dans le composant) : si on l'appelait
 * dans sensor_task, sa periode de 20 ms deviendrait ~820 ms et le MPU6050 serait echantillonne
 * 40 fois trop lentement pour l'IA. D'ou une tache a part, de basse priorite. */
static volatile float s_temp_c = NAN;   /* NAN = « pas encore de mesure » */

/* Une mesure. Au premier echec, on detruit le bus ; il est recree au tour suivant.
 * Pourquoi : si DATA se debranche PENDANT une lecture, le canal RMT (le peripherique qui genere
 * les impulsions 1-Wire) attend un front qui ne vient plus et refuse ensuite toute lecture,
 * meme sonde rebranchee : il fallait redemarrer la carte (vu le 20 dec.). */
static bool temp_read(float *t)
{
    static onewire_bus_handle_t    bus;
    static ds18b20_device_handle_t ds;
    if (bus == NULL) {
        const onewire_bus_config_t bus_cfg = { .bus_gpio_num = PIN_ONEWIRE };
        const onewire_bus_rmt_config_t rmt_cfg = { .max_rx_bytes = 10 };
        if (onewire_new_bus_rmt(&bus_cfg, &rmt_cfg, &bus) != ESP_OK) {
            bus = NULL;
            return false;
        }
    }
    const ds18b20_config_t ds_cfg = {};
    if (ds == NULL && ds18b20_new_device_from_bus(bus, &ds_cfg, &ds) != ESP_OK) {
        ds = NULL;
    }
    /* 0,0 C exactement = trame de zeros : DATA a la masse ou sonde sans alimentation. Le CRC de
     * zeros vaut 0, donc le pilote l'accepte ; en interieur ce n'est jamais une vraie mesure. */
    if (ds != NULL && ds18b20_trigger_temperature_conversion(ds) == ESP_OK &&
        ds18b20_get_temperature(ds, t) == ESP_OK && *t != 0.0f) {
        return true;
    }
    if (ds != NULL) {
        ds18b20_del_device(ds);
        ds = NULL;
    }
    onewire_bus_del(bus);
    bus = NULL;
    return false;
}

static void temp_task(void *arg)
{
    /* Sonde absente : les composants ecriraient 3 erreurs par seconde. On n'annonce nous-memes
     * que les changements (perdue / retrouvee). */
    static const char *quiet[] = { "rmt", "1-wire.rmt", "ds18b20" };
    for (int i = 0; i < 3; i++) esp_log_level_set(quiet[i], ESP_LOG_NONE);

    int seen = -1;                       /* -1 : rien annonce, 0 : perdue, 1 : presente */
    while (1) {
        float t = NAN;
        bool ok = temp_read(&t);
        s_temp_c = ok ? t : NAN;         /* sonde perdue : on ne garde pas une vieille valeur */
        if (seen != ok) {
            if (ok) {
                ESP_LOGI(TAG, "DS18B20 presente : %.1f C", t);
            } else {
                ESP_LOGE(TAG, "DS18B20 muette sur GPIO %d : verifier VCC, GND, DATA et la 4,7 kohm"
                              " (nouvel essai chaque seconde)", PIN_ONEWIRE);
            }
            seen = ok;
        }
        vTaskDelay(pdMS_TO_TICKS(TEMP_TASK_MS));
    }
}

/* ===== HC-020K : vitesse du rouleau (etape 1.7) =====
 * Disque a ENCODER_SLOTS fentes sur l'axe du rouleau, une impulsion par fente.
 * Compter les impulsions toutes les 20 ms ne marche pas (0 ou 1 impulsion par fenetre).
 * On CHRONOMETRE donc le temps entre deux fentes (interruption + esp_timer, precision 1 us)
 * et on fait la moyenne sur un tour complet (gomme les defauts de decoupe du disque). */
/* Filtre anti-parasites. Le moteur ne depasse pas ~350 tr/min, soit ~8,6 ms entre fentes.
 * Le 13 dec., rouleau IMMOBILE, on a lu 800 a 1500 tr/min : quand le bord d'une fente
 * s'arrete dans le faisceau, le comparateur LM393 du HC-020K (sans hysteresis) oscille
 * et envoie des fronts toutes les 2 a 4 ms. Le PID croyait alors le tapis trop rapide
 * et coupait le moteur.
 * Deux regles :
 *  1. un ecart de moins de 5 ms (= plus de 600 tr/min) n'est pas une vraie fente ;
 *  2. l'ecart se mesure depuis le DERNIER front recu, parasite compris. Une oscillation
 *     continue ne produit donc jamais d'ecart valide, alors qu'en ne comptant que les
 *     fronts valides, elle en produirait un toutes les ~5 ms (fausse vitesse ~600 tr/min). */
#define ENC_MIN_PERIOD_US  5000
#define ENC_TIMEOUT_US     1000000   /* plus de fente valide depuis 1 s : rouleau a l'arret */

static portMUX_TYPE s_enc_mux = portMUX_INITIALIZER_UNLOCKED;
static int64_t  s_enc_edge_us;                  /* heure du dernier front, parasite compris */
static int64_t  s_enc_last_us;                  /* heure du dernier front VALIDE */
static uint32_t s_enc_periods[ENCODER_SLOTS];   /* les 20 dernieres periodes (tampon circulaire) */
static int      s_enc_idx, s_enc_count;

/* Interruption : le strict minimum (relever l'heure, ranger la periode), rien d'autre.
 * IRAM_ATTR : le code est en RAM, il reste executable meme pendant une ecriture en flash. */
static void IRAM_ATTR encoder_isr(void *arg)
{
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL_ISR(&s_enc_mux);
    int64_t dt = now - s_enc_edge_us;
    s_enc_edge_us = now;                 /* regle 2 : tout front relance le chronometre */
    if (dt >= ENC_MIN_PERIOD_US) {       /* regle 1 */
        if (now - s_enc_last_us <= ENC_TIMEOUT_US) {
            s_enc_periods[s_enc_idx] = (uint32_t)dt;
            s_enc_idx = (s_enc_idx + 1) % ENCODER_SLOTS;
            if (s_enc_count < ENCODER_SLOTS) {
                s_enc_count++;
            }
        } else {
            s_enc_count = 0;   /* redemarrage apres un arret : l'ancienne periode est fausse */
        }
        s_enc_last_us = now;
    }
    portEXIT_CRITICAL_ISR(&s_enc_mux);
}
static esp_err_t encoder_init(void)
{
    const gpio_config_t in = {
        .pin_bit_mask = 1ULL << PIN_ENCODER,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_POSEDGE,          /* un front montant par fente */
    };
    esp_err_t err = gpio_config(&in);
    if (err != ESP_OK) {
        return err;
    }
    err = gpio_install_isr_service(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {   /* deja installe : pas grave */
        return err;
    }
    return gpio_isr_handler_add(PIN_ENCODER, encoder_isr, NULL);
}

/* Vitesse du rouleau en tours par minute, 0 si arrete. */
static float encoder_rpm(void)
{
    uint64_t sum = 0;
    portENTER_CRITICAL(&s_enc_mux);   /* copie coherente : l'ISR ne peut pas modifier en meme temps */
    int n = s_enc_count;
    int64_t last = s_enc_last_us;
    for (int i = 0; i < n; i++) {
        sum += s_enc_periods[i];
    }
    portEXIT_CRITICAL(&s_enc_mux);

    if (n == 0 || esp_timer_get_time() - last > ENC_TIMEOUT_US) {
        return 0.0f;
    }
    float period_us = (float)sum / n;                     /* temps moyen entre deux fentes */
    return 60e6f / (period_us * ENCODER_SLOTS);           /* 60 s / duree d'un tour */
}

/* Regularite de la boucle : accumulee par sensor_task, relevee et remise a zero par
 * sensors_report(). */
typedef struct {
    int64_t  dev_max, dev_sum;      /* ecart a 20 ms entre deux debuts de cycle, en us */
    uint32_t n, late, busy_max;     /* cycles, cycles a plus de 1 ms, acquisition la plus longue */
} sensor_stat_t;
static sensor_stat_t s_stat;
static portMUX_TYPE  s_stat_mux = portMUX_INITIALIZER_UNLOCKED;

/* Appelee toutes les 10 s par perf_task (coeur 0, priorite 1), jamais par sensor_task. */
void sensors_report(void)
{
    static uint32_t tot0;
    static int64_t  t0;
    taskENTER_CRITICAL(&s_stat_mux);
    sensor_stat_t st = s_stat;
    s_stat = (sensor_stat_t){ 0 };
    taskEXIT_CRITICAL(&s_stat_mux);
    uint32_t tot = vib_ring_total();
    int64_t  now = esp_timer_get_time();

    sensor_data_t d;
    if (sensor_data_get(&d)) {
        ESP_LOGI(TAG, "#%lu  %.3f V %.1f mA | a %+.2f %+.2f %+.2f g | %.2f C | %.1f tr/min | err 0x%lx",
                 (unsigned long)d.seq, d.bus_v, d.current_ma, d.acc_g[0], d.acc_g[1], d.acc_g[2],
                 d.temp_c, d.rpm, (unsigned long)d.err);
    }
    /* T5.1 : attendu 500 Hz +- 1 %, 0 debordement. Le 1er releve (demarrage) est ignore. */
    if (t0 != 0) {
        ESP_LOGW(TAG, "T5.1 : %lu echantillons en %.2f s = %.1f Hz | debordements FIFO : %lu",
                 (unsigned long)(tot - tot0), (now - t0) / 1e6f, (tot - tot0) * 1e6f / (now - t0),
                 (unsigned long)s_fifo_overflows);
        ESP_LOGW(TAG, "T1.12 : %lu cycles, ecart a %d ms : moyen %lld us, max %lld us, %lu a plus de 1 ms"
                      " | acquisition max %lu us",
                 (unsigned long)st.n, SENSOR_TASK_MS, st.n ? st.dev_sum / st.n : 0, st.dev_max,
                 (unsigned long)st.late, (unsigned long)st.busy_max);
    }
    tot0 = tot;
    t0 = now;
}

void sensor_task(void *arg)
{
    ESP_LOGI(TAG, "demarree (coeur %d, priorite %d)", xPortGetCoreID(), uxTaskPriorityGet(NULL));

    check_i2c_bus();
    identify(0x40);                     /* T1.6 : attendu 0x5449 / 0x2260 */
    ESP_ERROR_CHECK(ina226_init());
    ESP_ERROR_CHECK(mpu6050_init());
    vTaskDelay(pdMS_TO_TICKS(100));     /* laisser le MPU6050 se stabiliser apres le reveil */
    if (mpu6050_calibrate() != ESP_OK) {
        ESP_LOGW(TAG, "MPU6050 : calibration ratee, valeurs non corrigees");
    }
    if (mpu6050_fifo_start() != ESP_OK) {
        ESP_LOGE(TAG, "MPU6050 : FIFO non demarree, pas de vibrations a 500 Hz");
    }
    ESP_ERROR_CHECK(encoder_init());
    xTaskCreatePinnedToCore(temp_task, "temp", TEMP_TASK_STACK, NULL,
                            TEMP_TASK_PRIO, NULL, TEMP_TASK_CORE);

    sensor_data_t d = { 0 };
    TickType_t last = xTaskGetTickCount();
    int64_t  prev = 0;                                    /* T1.12 / T5.8 : ecart a 20 ms */
    watchdog_join();

    while (1) {
        esp_task_wdt_reset();
        /* 1. Acquisition de tous les capteurs, a chaque cycle (20 ms) */
        int64_t t0 = esp_timer_get_time();
        if (prev != 0) {
            int64_t dev = llabs(t0 - prev - SENSOR_TASK_MS * 1000);
            taskENTER_CRITICAL(&s_stat_mux);
            if (dev > s_stat.dev_max) s_stat.dev_max = dev;
            if (dev >= 1000) s_stat.late++;
            s_stat.dev_sum += dev;
            s_stat.n++;
            taskEXIT_CRITICAL(&s_stat_mux);
        }
        prev = t0;
        d.seq++;
        d.t_us = t0;
        d.err = 0;
        /* Mutex (et non le seul verrou du pilote) : voir oled_flush(), inversion de priorite.
         * Attente bornee : une tache temps reel ne bloque jamais sans limite. */
        if (xSemaphoreTake(g_i2c_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            if (ina226_read(&d.bus_v, &d.current_ma) != ESP_OK) {
                d.err |= SENSOR_ERR_INA226;
            }
            if (mpu6050_read(d.acc_g, d.gyro_dps) != ESP_OK) {
                d.err |= SENSOR_ERR_MPU6050;
            }
            if (mpu6050_fifo_drain() < 0) {                   /* vibrations a 500 Hz */
                d.err |= SENSOR_ERR_MPU6050;
            }
            xSemaphoreGive(g_i2c_mutex);
        } else {
            d.err |= SENSOR_ERR_INA226 | SENSOR_ERR_MPU6050;
        }
        d.temp_c = s_temp_c;                                   /* derniere valeur de temp_task */
        d.rpm = encoder_rpm();
        d.belt_mps = d.rpm * 3.14159f * ROLLER_DIAMETER_MM / 60000.0f;

        /* 2. Publication dans la boite aux lettres : copie d'un bloc, ecrase l'ancienne */
        sensor_data_publish(&d);

        /* 3. Temps d'acquisition (budget : 20 000 us). Aucun ESP_LOG dans cette boucle : une
         * ligne de 140 caracteres bloque ~12 ms a 115 200 bauds. sensors_report() ecrit a
         * notre place. */
        uint32_t busy = (uint32_t)(esp_timer_get_time() - t0);
        taskENTER_CRITICAL(&s_stat_mux);
        if (busy > s_stat.busy_max) s_stat.busy_max = busy;
        taskEXIT_CRITICAL(&s_stat_mux);

        vTaskDelayUntil(&last, pdMS_TO_TICKS(SENSOR_TASK_MS));
    }
}
