#pragma once
/*
 * Les six taches FreeRTOS du noeud A (fiche de projet, section 5.2).
 * Chaque tache vit dans son propre fichier .c.
 */

void safety_task(void *arg);   /* safety.c  : arret d'urgence, coupures      */
void sensor_task(void *arg);   /* sensors.c : MPU6050, INA226, DS18B20        */
void control_task(void *arg);  /* control.c : encodeur, PID, PWM moteur       */
void ai_task(void *arg);       /* ai.c      : FFT, TinyML, indice de sante    */
void net_task(void *arg);      /* net.c     : Wi-Fi, MQTT/TLS, commandes      */
void display_task(void *arg);  /* display.c : OLED, LED, buzzer               */
