#include "runtime.h"
#include "board.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_ota_ops.h"
#include "esp_task_wdt.h"
#include "driver/gpio.h"
#include "freertos/task.h"
#include <math.h>
#include <string.h>
pl_shared_t pl;
SemaphoreHandle_t pl_lock;
static const char *TAG="panellog";
void pl_copy(pl_shared_t *out){xSemaphoreTake(pl_lock,portMAX_DELAY);*out=pl;xSemaphoreGive(pl_lock);}
static void lock(void){xSemaphoreTake(pl_lock,portMAX_DELAY);}
static void unlock(void){xSemaphoreGive(pl_lock);}
static bool fresh(int64_t now,int64_t then,int64_t max){return then>0&&now>=then&&now-then<=max;}
static double beta(double r,double b){
    if(!isfinite(r)||r<=0)return NAN;
    double t=1/(1/298.15+log(r/10000)/b)-273.15;
    return t>=-40&&t<=125?t:NAN;
}
static void actuator(void *arg){
    (void)arg;TickType_t tick=xTaskGetTickCount();
    esp_err_t wdt=esp_task_wdt_add(NULL);
    for(;;){
        if(wdt==ESP_OK)esp_task_wdt_reset();
        pl_cal_t cal;lock();cal=pl.cal;unlock();
        pl_adc_t d;pl_read_adc(ADC_DRAIN,&cal,&d);
        int64_t now=esp_timer_get_time();bool pg=gpio_get_level(PL_GPIO_PGOOD);
        lock();
        pl.analog.channels[ADC_DRAIN]=d;pl.analog.drain=d.valid?d.v*cal.drain_ratio:NAN;
        pl.analog.drain_us=now;pl.analog.pgood=pg;
        if(pl.armed&&now>=pl.armed_until_us){pl.armed=false;pl_actuator_command(&pl.act,false,pl.act.command_id,now,0);}
        bool valid=pl.electrical.valid&&fresh(now,pl.electrical.us,300000)&&d.valid&&cal.revision==pl.cal.revision;
        bool was_off=pl.act.off;
        pl_actuator_tick(&pl.act,now,pg,valid,pl.electrical.voltage,pl.analog.drain,pl.electrical.amps);
        if(was_off!=pl.act.off)pl_counter_break(&pl.counters[C_CURTAILED]);
        if(pl.act.feedback==PL_MISMATCH)pl.fault_latched=true;
        gpio_set_level(PL_GPIO_OFF,pl.act.off);
        unlock();vTaskDelayUntil(&tick,pdMS_TO_TICKS(40));
    }
}
static void electrical(void *arg){
    (void)arg;TickType_t tick=xTaskGetTickCount();
    for(;;){
        pl_cal_t c;double temp;lock();c=pl.cal;temp=fresh(esp_timer_get_time(),pl.analog.us,2000000)?pl.analog.pcb_temp:NAN;unlock();
        pl_electrical_t e;esp_err_t error=pl_read_ina(&c,temp,&e);
        int64_t now=esp_timer_get_time();
        lock();
        if(c.revision!=pl.cal.revision)e.valid=false;
        pl.ina_error=error;if(error!=ESP_OK){pl.ina_errors++;e.valid=false;}
        e.valid=e.valid&&pl.analog.pgood;
        pl.electrical=e;
        pl_integrate(&pl.counters[C_ENERGY],now,e.watts,e.valid,500000);
        pl_integrate(&pl.counters[C_CHARGE],now,e.amps,e.valid,500000);
        pl.seq++;unlock();vTaskDelayUntil(&tick,pdMS_TO_TICKS(100));
    }
}
static void thermal(void *arg){
    (void)arg;vTaskDelay(pdMS_TO_TICKS(100));
    TickType_t tick=xTaskGetTickCount();
    for(;;){
        pl_cal_t c;lock();c=pl.cal;unlock();
        pl_adc_t r,p,n;pl_read_adc(ADC_RAIL,&c,&r);pl_read_adc(ADC_PT,&c,&p);pl_read_adc(ADC_NTC,&c,&n);
        double rail=r.valid?r.v*c.rail_ratio:NAN;
        bool pg=gpio_get_level(PL_GPIO_PGOOD)&&rail>=2.7&&rail<=3.6;
        double rp=pg&&p.valid?pl_divider_r(c.pt_top,p.v,rail)-c.pt_lead:NAN;
        double rn=pg&&n.valid?pl_divider_r(c.ntc_top,n.v,rail):NAN;
        lock();
        if(c.revision==pl.cal.revision){
            pl.analog.channels[ADC_RAIL]=r;pl.analog.channels[ADC_PT]=p;pl.analog.channels[ADC_NTC]=n;
            pl.analog.rail=rail;pl.analog.pt_r=rp;pl.analog.ntc_r=rn;
            pl.analog.module_temp=pl_pt1000_t(rp);pl.analog.pcb_temp=beta(rn,c.ntc_beta)+c.ntc_offset;pl.analog.us=esp_timer_get_time();
        }
        unlock();vTaskDelayUntil(&tick,pdMS_TO_TICKS(1000));
    }
}
static void poa(void *arg){
    (void)arg;vTaskDelay(pdMS_TO_TICKS(100));bool init=false;unsigned delay=1000;esp_err_t previous=ESP_OK;bool was_enabled=true;
    for(;;){
        pl_cal_t c;lock();c=pl.cal;unlock();poa_sample_t s={0};
        esp_err_t e=ESP_ERR_NOT_FOUND;
        if(c.poa_enabled){
            if(!init){e=poa_i2c_init();init=e==ESP_OK;}else e=ESP_OK;
            if(e==ESP_OK)e=poa_read_sample(&c.poa,c.poa_calibrated,&s);
            if(e==ESP_OK){
                s.reference_cell_temp_c+=c.poa_temp_offset;
                double g=pl_irradiance(s.raw_counts,c.poa.current_zero_uv/7.8125,
                    c.poa.isc_ref_ma_25*c.poa.shunt_ohm/7.8125,
                    c.poa.alpha_isc_per_k,s.reference_cell_temp_c);
                s.irradiance_w_m2=isfinite(g)?fmax(0,g):NAN;
            }
        }
        int64_t now=esp_timer_get_time();
        lock();
        pl.poa_error=e;
        pl.poa_ok=e==ESP_OK&&c.revision==pl.cal.revision&&isfinite(s.irradiance_w_m2)&&s.irradiance_w_m2<=1600&&pl.analog.pgood;
        pl.poa_present=c.poa_enabled&&e==ESP_OK;
        if(pl.poa_ok){pl.poa=s;}
        else if(c.poa_enabled){pl.poa_errors++;if(e!=ESP_OK)pl.poa_recoveries++;}else pl.poa_present=false;
        pl_integrate(&pl.counters[C_IRRADIATION],now,s.irradiance_w_m2,pl.poa_ok,3000000);
        unlock();
        if(c.poa_enabled!=was_enabled||e!=previous){
            if(!c.poa_enabled) ESP_LOGI(TAG,"POA disabled");
            else if(e==ESP_OK) ESP_LOGI(TAG,"POA connected");
            else ESP_LOGW(TAG,"POA unavailable: %s; retry with backoff",esp_err_to_name(e));
        }
        previous=e;was_enabled=c.poa_enabled;
        if(!c.poa_enabled){init=false;delay=1000;vTaskDelay(pdMS_TO_TICKS(1000));}
        else if(e!=ESP_OK){init=false;vTaskDelay(pdMS_TO_TICKS(delay));if(delay<60000)delay=delay*2>60000?60000:delay*2;}
        else{delay=1000;vTaskDelay(pdMS_TO_TICKS(200));}
    }
}
static void model(void *arg){
    (void)arg;TickType_t tick=xTaskGetTickCount();
    for(;;){
        int64_t now=esp_timer_get_time();lock();
        bool ev=pl.electrical.valid&&fresh(now,pl.electrical.us,300000);
        bool gv=pl.poa_ok&&fresh(now,pl.poa.timestamp_us,2000000);
        bool tv=fresh(now,pl.analog.us,2000000)&&pl.analog.pgood;
        double p=ev?pl.electrical.watts:NAN;
        bool on=pl.act.feedback==PL_ON_PLAUSIBLE&&!pl.act.off;
        pl.result=pl_model(&pl.model.model,gv?pl.poa.irradiance_w_m2:NAN,tv?pl.analog.module_temp:NAN,p,on);
        bool valid=isfinite(pl.result.expected);
        pl_integrate(&pl.counters[C_EXPECTED],now,pl.result.expected,valid,3000000);
        bool off=pl.act.off&&pl.act.feedback==PL_OFF_PLAUSIBLE;
        pl_integrate(&pl.counters[C_CURTAILED],now,off?fmax(0,pl.result.expected-p):0,valid&&ev&&(off||on),3000000);
        unlock();vTaskDelayUntil(&tick,pdMS_TO_TICKS(500));
    }
}
static void storage(void *arg){
    (void)arg;int64_t last=0;uint64_t saved[C_COUNT]={0},rev[C_COUNT]={0};bool dirty;
    pl_shared_t s;pl_copy(&s);for(unsigned i=0;i<C_COUNT;i++){saved[i]=s.counters[i].forward;rev[i]=s.counters[i].reverse;}
    for(;;){
        vTaskDelay(pdMS_TO_TICKS(1000));pl_copy(&s);int64_t now=esp_timer_get_time();dirty=false;
        for(unsigned i=0;i<C_COUNT;i++)if(saved[i]!=s.counters[i].forward||rev[i]!=s.counters[i].reverse)dirty=true;
        if(!dirty||now-last<30000000)continue;
        bool trigger=now-last>=300000000||s.counters[C_ENERGY].forward-saved[C_ENERGY]>=10000000||
            s.counters[C_ENERGY].reverse-rev[C_ENERGY]>=10000000||!s.analog.pgood;
        if(trigger&&!s.storage_fault&&!pl_ota_active()){
            esp_err_t e=pl_save_counters(&s);last=now;
            if(e==ESP_OK){for(unsigned i=0;i<C_COUNT;i++){saved[i]=s.counters[i].forward;rev[i]=s.counters[i].reverse;}}
            else{lock();pl.storage_fault=true;unlock();ESP_LOGE(TAG,"counter persistence: %s",esp_err_to_name(e));}
        }
    }
}
void app_main(void){
    /* Earliest software action; R10 hardware maintains passive ON at reset. */
    gpio_set_level(PL_GPIO_OFF,0);gpio_set_direction(PL_GPIO_OFF,GPIO_MODE_OUTPUT);
    gpio_set_direction(PL_GPIO_PGOOD,GPIO_MODE_INPUT);gpio_set_direction(PL_GPIO_INA_ALERT,GPIO_MODE_INPUT);
    pl_lock=xSemaphoreCreateMutex();if(!pl_lock){ESP_LOGE(TAG,"mutex failure");return;}
    pl.boot_id=esp_random();pl.act.changed_us=esp_timer_get_time();pl.act.feedback=PL_UNKNOWN;
    pl.analog.module_temp=NAN;pl.analog.pcb_temp=NAN;pl.analog.rail=NAN;pl.analog.drain=NAN;
    pl.result=(pl_model_result_t){NAN,NAN,NAN,NAN,NAN};
    pl_load();
    pl_service_init();
    if(!pl.storage_fault&&!pl.counter_discontinuity&&pl_save_counters(&pl)!=ESP_OK)pl.storage_fault=true;
    esp_err_t e=pl_measure_init();if(e!=ESP_OK)ESP_LOGE(TAG,"measurement init: %s",esp_err_to_name(e));
    ESP_LOGI(TAG,"HW bring-up; boot=%lu reset=%d; UART 115200; OFF requires ARM; Zigbee",(unsigned long)pl.boot_id,esp_reset_reason());
    configASSERT(xTaskCreate(actuator,"actuator",4096,NULL,10,NULL)==pdPASS);
    configASSERT(xTaskCreate(electrical,"ina",4096,NULL,6,NULL)==pdPASS);
    configASSERT(xTaskCreate(thermal,"adc",4096,NULL,5,NULL)==pdPASS);
    configASSERT(xTaskCreate(poa,"poa",4096,NULL,4,NULL)==pdPASS);
    configASSERT(xTaskCreate(model,"model",4096,NULL,5,NULL)==pdPASS);
    configASSERT(xTaskCreate(storage,"storage",6144,NULL,3,NULL)==pdPASS);
    configASSERT(xTaskCreate(pl_uart_task,"uart",8192,NULL,3,NULL)==pdPASS);
    pl_zigbee_start();
    /* An updated image must survive local startup, independent of optional POA
       and coordinator availability. Do not mark valid on storage/setup failure. */
    esp_ota_img_states_t state;
    if(esp_ota_get_state_partition(esp_ota_get_running_partition(),&state)==ESP_OK&&state==ESP_OTA_IMG_PENDING_VERIFY){
        vTaskDelay(pdMS_TO_TICKS(5000));
        pl_shared_t check;pl_copy(&check);
        if(e==ESP_OK&&!check.storage_fault&&check.seq>0&&check.electrical.valid&&check.analog.pgood)
            ESP_ERROR_CHECK(esp_ota_mark_app_valid_cancel_rollback());
        else esp_ota_mark_app_invalid_rollback_and_reboot();
    }
}
