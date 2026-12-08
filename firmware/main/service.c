#include "runtime.h"
#include "board.h"
#include "driver/uart.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_log.h"
#include "cJSON.h"
#include "freertos/task.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
static const char *TAG="service";
static void number(cJSON *o,const char *key,double x){if(isfinite(x))cJSON_AddNumberToObject(o,key,x);else cJSON_AddNullToObject(o,key);}
static void boolean(cJSON *o,const char *key,bool x){cJSON_AddBoolToObject(o,key,x);}
static void send(cJSON *o){
    char *p=cJSON_PrintUnformatted(o);if(p){printf("%s\n",p);fflush(stdout);cJSON_free(p);}
    cJSON_Delete(o);
}
static void answer(const char *cmd,esp_err_t e){cJSON *o=cJSON_CreateObject();cJSON_AddStringToObject(o,"command",cmd);cJSON_AddStringToObject(o,"result",esp_err_to_name(e));send(o);}
static bool fresh(int64_t now,int64_t ts,int64_t max){return ts>0&&now>=ts&&now-ts<=max;}
cJSON *pl_status_json(bool raw){
    pl_shared_t s;pl_copy(&s);int64_t now=esp_timer_get_time();
    cJSON *o=cJSON_CreateObject();
    bool ev=s.electrical.valid&&fresh(now,s.electrical.us,300000)&&s.analog.pgood;
    bool tv=fresh(now,s.analog.us,2000000)&&s.analog.pgood;
    bool gv=s.poa_ok&&fresh(now,s.poa.timestamp_us,2000000)&&s.analog.pgood;
    bool dv=s.analog.channels[ADC_DRAIN].valid&&fresh(now,s.analog.drain_us,300000);
    bool mv=gv&&tv&&isfinite(s.result.expected);
    number(o,"schema_version",1);number(o,"boot_id",s.boot_id);number(o,"window_seq",s.seq);number(o,"sample_end_ms",s.electrical.us/1000.0);
    number(o,"uptime_s",now/1e6);number(o,"reset_reason",esp_reset_reason());cJSON_AddStringToObject(o,"firmware_version",PL_VERSION);
    number(o,"calibration_revision",s.cal.revision);number(o,"model_revision",s.model.revision);number(o,"counter_epoch",s.counter_epoch);
    number(o,"voltage",ev?s.electrical.voltage:NAN);number(o,"current",ev?s.electrical.amps:NAN);number(o,"power",ev?s.electrical.watts:NAN);
    number(o,"shunt_voltage",ev?s.electrical.shunt_mv:NAN);number(o,"ina_temperature",ev?s.electrical.ina_temp:NAN);
    number(o,"module_temperature",tv?s.analog.module_temp:NAN);number(o,"pcb_temperature",tv?s.analog.pcb_temp:NAN);
    number(o,"pt1000_resistance",tv?s.analog.pt_r:NAN);number(o,"pcb_ntc_resistance",tv?s.analog.ntc_r:NAN);
    number(o,"supply_voltage",tv?s.analog.rail:NAN);number(o,"drain_voltage",dv?s.analog.drain:NAN);
    number(o,"irradiance",gv?s.poa.irradiance_w_m2:NAN);number(o,"irradiance_raw",gv?s.poa.irradiance_raw:NAN);
    number(o,"reference_cell_temperature",gv?s.poa.reference_cell_temp_c:NAN);number(o,"reference_ntc_resistance",gv?s.poa.ntc_ohm:NAN);
    number(o,"reference_current",gv?s.poa.current_ma:NAN);number(o,"reference_voltage",gv?s.poa.shunt_mv:NAN);
    number(o,"poa_supply_voltage",gv?s.poa.supply_v:NAN);number(o,"poa_age_s",s.poa.timestamp_us?(now-s.poa.timestamp_us)/1e6:NAN);
    number(o,"module_temperature_age_s",s.analog.us?(now-s.analog.us)/1e6:NAN);
    number(o,"power_expected",mv?s.result.expected:NAN);number(o,"power_normalized_25c",tv&&ev?s.result.normalized:NAN);
    number(o,"temperature_factor",tv?s.result.factor:NAN);number(o,"power_deviation",mv&&ev&&s.act.feedback==PL_ON_PLAUSIBLE?s.result.deviation:NAN);
    number(o,"performance_ratio",mv&&ev&&s.act.feedback==PL_ON_PLAUSIBLE?s.result.ratio:NAN);
    boolean(o,"measurement_valid",ev);boolean(o,"model_valid",mv);boolean(o,"pgood",s.analog.pgood);boolean(o,"poa_present",s.poa_present);
    boolean(o,"calibrated",s.cal.calibrated);boolean(o,"poa_calibrated",s.cal.poa_calibrated);
    boolean(o,"temperature_curves_provisional",true);
    boolean(o,"storage_fault",s.storage_fault);boolean(o,"counter_discontinuity",s.counter_discontinuity);
    number(o,"energy",s.storage_fault?NAN:s.counters[C_ENERGY].forward/1e9);
    number(o,"energy_reverse",s.storage_fault?NAN:s.counters[C_ENERGY].reverse/1e9);
    number(o,"charge",s.storage_fault?NAN:s.counters[C_CHARGE].forward/1e6);
    number(o,"charge_reverse",s.storage_fault?NAN:s.counters[C_CHARGE].reverse/1e6);
    number(o,"irradiation",s.storage_fault?NAN:s.counters[C_IRRADIATION].forward/1e9);
    number(o,"energy_expected",s.storage_fault?NAN:s.counters[C_EXPECTED].forward/1e9);
    number(o,"energy_curtailed_estimated",s.storage_fault?NAN:s.counters[C_CURTAILED].forward/1e9);
    const char *names[]={"energy","charge","irradiation","expected","curtailed"};
    cJSON *valid=cJSON_AddObjectToObject(o,"valid_seconds"),*gap=cJSON_AddObjectToObject(o,"gap_seconds");
    for(unsigned i=0;i<C_COUNT;i++){number(valid,names[i],s.counters[i].valid_us/1e6);number(gap,names[i],s.counters[i].gap_us/1e6);}
    cJSON_AddStringToObject(o,"state",s.act.off?"OFF":"ON");
    cJSON_AddStringToObject(o,"shutdown_feedback",pl_feedback_name(s.act.feedback));boolean(o,"shutdown_fault",s.fault_latched);
    boolean(o,"armed",s.armed);number(o,"last_command_id",s.act.command_id);number(o,"lease_remaining_s",s.act.off?fmax(0,(s.act.lease_end_us-now)/1e6):0);
    uint32_t q=(ev?1u:0)|(tv&&isfinite(s.analog.module_temp)?2u:0)|(tv&&isfinite(s.analog.pcb_temp)?4u:0)|
        (ev?8u:0)|(gv?16u:0)|(gv&&s.cal.poa_calibrated?32u:0)|(mv?64u:0)|
        ((s.act.feedback==PL_ON_PLAUSIBLE||s.act.feedback==PL_OFF_PLAUSIBLE)?128u:0)|
        (tv&&s.analog.rail>=2.7&&s.analog.rail<=3.6?256u:0)|
        (s.act.feedback==PL_TRANSITION?1024u:0)|((!s.cal.calibrated||(s.cal.poa_enabled&&!s.cal.poa_calibrated))?2048u:0)|(s.counter_discontinuity?4096u:0);
    uint32_t f=(s.ina_error!=ESP_OK?1u:0)|(!tv?4u:0)|(tv&&!isfinite(s.analog.module_temp)?8u:0)|
        (tv&&!isfinite(s.analog.pcb_temp)?16u:0)|(s.cal.poa_enabled&&!gv?32u:0)|
        (!s.analog.pgood?128u:0)|(s.fault_latched?256u:0)|(s.storage_fault?512u:0);
    number(o,"quality_flags",q);number(o,"fault_flags",f);
    if(raw){
        cJSON *r=cJSON_AddObjectToObject(o,"raw");cJSON *a=cJSON_AddArrayToObject(r,"adc");
        for(unsigned i=0;i<ADC_COUNT;i++){cJSON *n=cJSON_CreateObject();number(n,"channel",i);number(n,"counts",s.analog.channels[i].raw);number(n,"mv",s.analog.channels[i].valid?s.analog.channels[i].v*1000:NAN);cJSON_AddItemToArray(a,n);}
        number(r,"ina_vshunt",s.electrical.shunt);number(r,"ina_vbus",s.electrical.bus);number(r,"ina_dietemp",s.electrical.die);
        number(r,"ina_config",s.electrical.config);number(r,"ina_adc_config",s.electrical.adc_config);number(r,"ina_shunt_cal",s.electrical.shunt_cal);number(r,"ina_manufacturer_id",s.electrical.manufacturer_id);number(r,"ina_current",s.electrical.current);number(r,"ina_power",s.electrical.power);number(r,"ina_diag_alrt",s.electrical.diag);
        number(r,"poa_n01",s.poa.timestamp_us?s.poa.raw_counts:NAN);number(r,"poa_n2",gv?s.poa.ntc_raw:NAN);number(r,"poa_n3",gv?s.poa.rail_raw:NAN);
        number(r,"ina_errors",s.ina_errors);number(r,"poa_errors",s.poa_errors);number(r,"poa_recoveries",s.poa_recoveries);
        cJSON_AddStringToObject(r,"ina_error",esp_err_to_name(s.ina_error));cJSON_AddStringToObject(r,"poa_error",esp_err_to_name(s.poa_error));
        number(r,"free_heap",esp_get_free_heap_size());number(r,"min_free_heap",esp_get_minimum_free_heap_size());
    }
    return o;
}
static cJSON *config_json(const pl_shared_t *s,bool model){
    cJSON *o=cJSON_CreateObject();
    if(model){number(o,"revision",s->model.revision);number(o,"p_stc_w",s->model.model.p_stc);number(o,"gamma_p_per_k",s->model.model.gamma);number(o,"module_gain",s->model.model.gain);number(o,"low_light_k",s->model.model.low_light_k);number(o,"delta_cell_k",s->model.model.cell_delta);return o;}
    const pl_cal_t *c=&s->cal;
    number(o,"revision",c->revision);
#define N(k) number(o,#k,c->k)
    N(r_shunt);N(i_offset_v);N(i_gain);N(v_gain);N(v_offset);N(alpha_shunt);N(offset_drift);N(rail_ratio);N(drain_ratio);
    N(pt_top);N(pt_lead);N(ntc_top);N(ntc_beta);N(ntc_offset);N(poa_temp_offset);
#undef N
    for(unsigned i=0;i<ADC_COUNT;i++){char k[24];snprintf(k,sizeof k,"adc_gain_%u",i);number(o,k,c->adc_gain[i]);snprintf(k,sizeof k,"adc_offset_%u",i);number(o,k,c->adc_offset[i]);}
#define PN(k) number(o,"poa_"#k,c->poa.k)
    PN(shunt_ohm);PN(current_zero_uv);PN(isc_ref_ma_25);PN(alpha_isc_per_k);PN(ntc_beta_k);PN(ntc_ref_ohm);
#undef PN
    boolean(o,"calibrated",c->calibrated);boolean(o,"poa_calibrated",c->poa_calibrated);boolean(o,"poa_enabled",c->poa_enabled);
    return o;
}
/* Full object required; compare exact permitted keys, reject duplicate keys. */
static bool same_keys(cJSON *in,cJSON *expected){
    if(!cJSON_IsObject(in))return false;
    unsigned n=0;
    for(cJSON *p=in->child;p;p=p->next){
        cJSON *e=cJSON_GetObjectItemCaseSensitive(expected,p->string);
        if(!e||(!(cJSON_IsBool(e)&&cJSON_IsBool(p))&&e->type!=p->type))return false;
        if(cJSON_IsNumber(p)&&!isfinite(p->valuedouble))return false;
        for(cJSON *q=p->next;q;q=q->next)if(!strcmp(p->string,q->string))return false;
        n++;
    }
    unsigned m=0;for(cJSON *p=expected->child;p;p=p->next)m++;
    return n==m;
}
static double getn(cJSON *o,const char *k){return cJSON_GetObjectItemCaseSensitive(o,k)->valuedouble;}
static bool getb(cJSON *o,const char *k){return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o,k));}
static esp_err_t config_set_unlocked(const char *json,bool model){
    pl_shared_t s;pl_copy(&s);
    cJSON *o=cJSON_ParseWithOpts(json,NULL,true),*expected=config_json(&s,model);
    if(!same_keys(o,expected)){cJSON_Delete(o);cJSON_Delete(expected);return ESP_ERR_INVALID_ARG;}
    double revision=getn(o,"revision");
    uint32_t old=model?s.model.revision:s.cal.revision;
    if(revision==old&&cJSON_Compare(o,expected,true)){cJSON_Delete(o);cJSON_Delete(expected);return ESP_OK;}
    cJSON_Delete(expected);
    if(revision<=old||revision>UINT32_MAX||floor(revision)!=revision){cJSON_Delete(o);return ESP_ERR_INVALID_ARG;}
    esp_err_t e;
    if(model){
        pl_model_config_t m={.revision=(uint32_t)revision,.model={getn(o,"p_stc_w"),getn(o,"gamma_p_per_k"),getn(o,"module_gain"),getn(o,"low_light_k"),getn(o,"delta_cell_k")}};
        e=pl_save_model(&m);
        if(e==ESP_OK){xSemaphoreTake(pl_lock,portMAX_DELAY);pl.model=m;pl_counter_break(&pl.counters[C_EXPECTED]);pl_counter_break(&pl.counters[C_CURTAILED]);pl.result=(pl_model_result_t){NAN,NAN,NAN,NAN,NAN};xSemaphoreGive(pl_lock);}
    }else{
        pl_cal_t c=s.cal;c.revision=(uint32_t)revision;
#define N(k) c.k=getn(o,#k)
        N(r_shunt);N(i_offset_v);N(i_gain);N(v_gain);N(v_offset);N(alpha_shunt);N(offset_drift);N(rail_ratio);N(drain_ratio);
        N(pt_top);N(pt_lead);N(ntc_top);N(ntc_beta);N(ntc_offset);N(poa_temp_offset);
#undef N
        for(unsigned i=0;i<ADC_COUNT;i++){char k[24];snprintf(k,sizeof k,"adc_gain_%u",i);c.adc_gain[i]=getn(o,k);snprintf(k,sizeof k,"adc_offset_%u",i);c.adc_offset[i]=getn(o,k);}
#define PN(k) c.poa.k=getn(o,"poa_"#k)
        PN(shunt_ohm);PN(current_zero_uv);PN(isc_ref_ma_25);PN(alpha_isc_per_k);PN(ntc_beta_k);PN(ntc_ref_ohm);
#undef PN
        c.calibrated=getb(o,"calibrated");c.poa_calibrated=getb(o,"poa_calibrated");c.poa_enabled=getb(o,"poa_enabled");
        if(s.act.off){cJSON_Delete(o);return ESP_ERR_INVALID_STATE;}
        e=pl_save_cal(&c);
        if(e==ESP_OK){
            xSemaphoreTake(pl_lock,portMAX_DELAY);pl.cal=c;pl.electrical.valid=false;pl.poa_ok=false;pl.analog.us=0;
            for(unsigned i=0;i<C_COUNT;i++)pl_counter_break(&pl.counters[i]);
            pl.result=(pl_model_result_t){NAN,NAN,NAN,NAN,NAN};xSemaphoreGive(pl_lock);
        }
    }
    cJSON_Delete(o);return e;
}
static SemaphoreHandle_t config_lock;
void pl_service_init(void){config_lock=xSemaphoreCreateMutex();configASSERT(config_lock);}
esp_err_t pl_config_set(const char *json,bool model){
    xSemaphoreTake(config_lock,portMAX_DELAY);
    esp_err_t e=config_set_unlocked(json,model);
    xSemaphoreGive(config_lock);return e;
}
cJSON *pl_config_json(bool model){pl_shared_t s;pl_copy(&s);return config_json(&s,model);}
esp_err_t pl_act_command(const char *line,bool local){
    int64_t now=esp_timer_get_time();esp_err_t e=ESP_OK;
    xSemaphoreTake(pl_lock,portMAX_DELAY);
    if(!strcmp(line,"arm")){
        if(!local||pl_ota_active()) e=ESP_ERR_INVALID_STATE;
        else {pl.armed=true;pl.armed_until_us=now+600000000;}
    }else if(!strcmp(line,"on")||!strcmp(line,"disarm")){
        if(!strcmp(line,"disarm"))pl.armed=false;
        pl_actuator_command(&pl.act,false,pl.act.command_id+1,now,0);pl_counter_break(&pl.counters[C_CURTAILED]);
    }else if(!strncmp(line,"off ",4)){
        char *end;long lease=strtol(line+4,&end,10);
        if(*end||lease<30||lease>600)e=ESP_ERR_INVALID_ARG;
        else if(pl_ota_active()||!pl.armed||now>=pl.armed_until_us||pl.fault_latched||!pl.analog.pgood||pl.storage_fault||!pl.electrical.valid||
            !fresh(now,pl.electrical.us,300000)||pl.electrical.voltage<18||
            !pl.analog.channels[ADC_DRAIN].valid)e=ESP_ERR_INVALID_STATE;
        else if(!pl.act.off&&now-pl.act.changed_us<30000000)e=ESP_ERR_INVALID_STATE;
        else{
            if(!pl.act.off)pl_counter_break(&pl.counters[C_CURTAILED]);
            pl_actuator_command(&pl.act,true,pl.act.command_id+1,now,(unsigned)lease);
        }
    }else if(!strcmp(line,"ack_fault")){if(pl.act.feedback==PL_MISMATCH)e=ESP_ERR_INVALID_STATE;else pl.fault_latched=false;}
    else e=ESP_ERR_INVALID_ARG;
    xSemaphoreGive(pl_lock);return e;
}
static void command(char *line){
    if(!strcmp(line,"status")){send(pl_status_json(false));return;}
    if(!strcmp(line,"raw")){send(pl_status_json(true));return;}
    if(!strcmp(line,"get_cal")||!strcmp(line,"get_model")){pl_shared_t s;pl_copy(&s);send(config_json(&s,!strcmp(line,"get_model")));return;}
    if(!strncmp(line,"set_cal ",8)){answer("set_cal",pl_config_set(line+8,false));return;}
    if(!strncmp(line,"set_model ",10)){answer("set_model",pl_config_set(line+10,true));return;}
    if(!strcmp(line,"help")){printf("status | raw | get_cal | get_model | set_cal {full JSON} | set_model {full JSON} | arm | on | off SECONDS | disarm | ack_fault | zigbee_status | zigbee_pair | zigbee_rejoin | zigbee_reset\n");return;}
    if(!strncmp(line,"zigbee_",7)){
        if(!strcmp(line,"zigbee_status"))send(pl_zigbee_status());
        else answer(line,pl_zigbee_command(line));
        return;
    }
    answer(line,pl_act_command(line,true));
}
void pl_uart_task(void *arg){
    (void)arg;const uart_config_t cfg={.baud_rate=115200,.data_bits=UART_DATA_8_BITS,.parity=UART_PARITY_DISABLE,.stop_bits=UART_STOP_BITS_1,.flow_ctrl=UART_HW_FLOWCTRL_DISABLE,.source_clk=UART_SCLK_DEFAULT};
    esp_err_t e=uart_param_config(UART_NUM_0,&cfg);
    if(e==ESP_OK)e=uart_set_pin(UART_NUM_0,PL_GPIO_UART_TX,PL_GPIO_UART_RX,UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE);
    if(e==ESP_OK)e=uart_driver_install(UART_NUM_0,4096,0,0,NULL,0);
    if(e!=ESP_OK){ESP_LOGE(TAG,"UART %s",esp_err_to_name(e));vTaskDelete(NULL);return;}
    char line[2048];unsigned n=0;bool overflow=false;
    printf("PanelLog UART ready. Type help.\n");fflush(stdout);
    for(;;){
        uint8_t ch;
        if(uart_read_bytes(UART_NUM_0,&ch,1,pdMS_TO_TICKS(100))!=1)continue;
        if(ch=='\r'||ch=='\n'){
            if(overflow)answer("line",ESP_ERR_INVALID_SIZE);
            else if(n){line[n]=0;command(line);}
            n=0;overflow=false;
        }else if(ch==8||ch==127){if(n)n--;}
        else if(ch>=32&&ch<127){if(n+1<sizeof line&&!overflow)line[n++]=ch;else overflow=true;}
    }
}
