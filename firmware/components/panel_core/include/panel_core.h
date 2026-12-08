#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    double p_stc, gamma, gain, low_light_k, cell_delta;
} pl_model_t;
typedef struct {
    double expected, normalized, factor, ratio, deviation;
} pl_model_result_t;
double pl_pt1000_r(double t);
double pl_pt1000_t(double r);
double pl_divider_r(double top, double v, double rail);
double pl_ntc_t(double r, const double *temps, const double *ohms, unsigned n);
bool pl_model_valid(const pl_model_t *m);
pl_model_result_t pl_model(const pl_model_t *m, double g, double t, double p, bool running);
double pl_irradiance(double counts, double dark, double sensitivity, double alpha, double t);

/* Monotonic time. Stored separately from endpoint state; reset never bridges a gap.
 * µWh/µAh/µWh/m² depending on input unit; split signed segments at zero crossing. */
typedef struct {
    uint64_t forward, reverse, valid_us, gap_us;
    double f_fraction, r_fraction, previous;
    int64_t previous_us;
    bool initialized, previous_valid;
} pl_counter_t;
void pl_integrate(pl_counter_t *c, int64_t now_us, double value, bool valid, int64_t max_gap_us);
void pl_counter_break(pl_counter_t *c);

typedef enum { PL_UNKNOWN, PL_ON_PLAUSIBLE, PL_OFF_PLAUSIBLE, PL_MISMATCH, PL_TRANSITION } pl_feedback_t;
typedef struct {
    bool off;
    uint32_t command_id;
    int64_t lease_end_us, changed_us, evidence_us;
    pl_feedback_t feedback;
} pl_actuator_t;
void pl_actuator_command(pl_actuator_t *a, bool off, uint32_t id, int64_t now, unsigned lease_s);
void pl_actuator_tick(pl_actuator_t *a, int64_t now, bool pgood, bool valid, double vdc, double drain, double current);
const char *pl_feedback_name(pl_feedback_t f);
uint32_t pl_crc32(const void *ptr, unsigned n);
