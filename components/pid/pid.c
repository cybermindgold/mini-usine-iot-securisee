#include "pid.h"

static float clampf(float x, float lo, float hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}

void pid_init(pid_ctrl_t *p, float kp, float ki, float kd, float out_min, float out_max)
{
    p->kp = kp;
    p->ki = ki;
    p->kd = kd;
    p->out_min = out_min;
    p->out_max = out_max;
    pid_reset(p);
}

void pid_reset(pid_ctrl_t *p)
{
    p->integ = 0.0f;
    p->prev_meas = 0.0f;
    p->has_prev = false;
}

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
