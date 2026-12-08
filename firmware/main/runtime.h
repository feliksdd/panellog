#pragma once
#include "panel_core.h"
#include "poa_soft_i2c.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stdbool.h>
#include <stdint.h>

enum { ADC_RAIL, ADC_DRAIN, ADC_PT, ADC_NTC, ADC_COUNT };
enum { C_ENERGY,C_CHARGE,C_IRRADIATION,C_EXPECTED,C_CURTAILED,C_COUNT };
typedef struct {
    uint32_t revision;
    double r_shunt, i_offset_v, i_gain, v_gain, v_offset;
    double alpha_shunt, offset_drift;
    double adc_gain[ADC_COUNT], adc_offset[ADC_COUNT];
    double rail_ratio, drain_ratio, pt_top, pt_lead, ntc_top, ntc_beta, ntc_offset;
    double poa_temp_offset;
    bool calibrated, poa_calibrated, poa_enabled;
    poa_calibration_t poa;
} pl_cal_t;
typedef struct { uint32_t revision; pl_model_t model; } pl_model_config_t;
typedef struct {
    int raw; double v; bool valid;
} pl_adc_t;
typedef struct {
    uint16_t shunt, bus, die, current, diag, config, adc_config, shunt_cal, manufacturer_id;
    uint32_t power;
    double voltage, amps, watts, ina_temp, shunt_mv;
    int64_t us;
    bool valid;
} pl_electrical_t;
typedef struct {
    pl_adc_t channels[ADC_COUNT];
    double rail, drain, pt_r, ntc_r, module_temp, pcb_temp;
    int64_t us, drain_us;
    bool pgood;
} pl_analog_t;
typedef struct {
    pl_electrical_t electrical;
    pl_analog_t analog;
    poa_sample_t poa;
    bool poa_ok, poa_present;
    esp_err_t ina_error, poa_error;
    uint32_t ina_errors, poa_errors, poa_recoveries;
    pl_cal_t cal;
    pl_model_config_t model;
    pl_model_result_t result;
    pl_counter_t counters[C_COUNT];
    pl_actuator_t act;
    uint32_t boot_id, counter_epoch, seq;
    bool storage_fault, counter_discontinuity, armed;
    bool fault_latched;
    int64_t armed_until_us;
} pl_shared_t;
extern pl_shared_t pl;
extern SemaphoreHandle_t pl_lock;
void pl_copy(pl_shared_t *out);
void pl_default_cal(pl_cal_t *c);
bool pl_cal_valid(const pl_cal_t *c);
esp_err_t pl_measure_init(void);
esp_err_t pl_read_ina(const pl_cal_t *cal, double temp, pl_electrical_t *out);
esp_err_t pl_read_adc(unsigned channel,const pl_cal_t *cal,pl_adc_t *out);
void pl_load(void);
esp_err_t pl_save_cal(const pl_cal_t *c);
esp_err_t pl_save_model(const pl_model_config_t *m);
esp_err_t pl_save_counters(const pl_shared_t *s);
void pl_uart_task(void *arg);

#include "cJSON.h"
void pl_service_init(void);
cJSON *pl_status_json(bool raw);
cJSON *pl_config_json(bool model);
esp_err_t pl_config_set(const char *json,bool model);
esp_err_t pl_act_command(const char *line,bool local);
void pl_zigbee_start(void);
cJSON *pl_zigbee_status(void);
esp_err_t pl_zigbee_command(const char *cmd);
bool pl_ota_active(void);
