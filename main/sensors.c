/*
 * sensor_task : acquisition des capteurs (fiche, BF2 et section 5.2).
 * Coeur 1, priorite 20, periode 20 ms.
 *
 * Lot 1, etape 1.1 : scan du bus I2C au demarrage (test T1.1).
 * A ajouter ensuite : MPU6050 (1.2-1.4), INA226 (1.5), DS18B20 (1.6),
 *                     codeur PCNT (1.7), boite aux lettres (1.8).
 */
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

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

    uint32_t cycles = 0;
    TickType_t last = xTaskGetTickCount();

    while (1) {
        cycles++;
        if (cycles % (2000 / SENSOR_TASK_MS) == 0) {
            ESP_LOGI(TAG, "cycle %lu", (unsigned long)cycles);
            float v, ma;
            esp_err_t err = ina226_read(&v, &ma);
            ESP_LOGI(TAG, "INA226 : %.3f V  %.1f mA (%s)", v, ma, esp_err_to_name(err));
            float a[3] = {0}, g[3] = {0};
            err = mpu6050_read(a, g);
            ESP_LOGI(TAG, "MPU6050 : a = %+.2f %+.2f %+.2f g   w = %+.1f %+.1f %+.1f deg/s (%s)",
                     a[0], a[1], a[2], g[0], g[1], g[2], esp_err_to_name(err));
        }
        vTaskDelayUntil(&last, pdMS_TO_TICKS(SENSOR_TASK_MS));
    }
}
