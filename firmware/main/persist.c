#include "runtime.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_log.h"
#include "esp_random.h"
#include <math.h>
#include <string.h>
#include <stddef.h>
static nvs_handle_t nvs;
static bool ready;
static SemaphoreHandle_t persist_lock;
static const char *TAG="persist";
typedef struct {
    uint32_t magic,seq,epoch;
    uint64_t forward[C_COUNT],reverse[C_COUNT],valid_us[C_COUNT],gap_us[C_COUNT];
    double f_fraction[C_COUNT],r_fraction[C_COUNT];
    uint32_t crc;
} counter_record_t;
typedef struct { uint32_t magic; pl_cal_t data; uint32_t crc; } cal_record_t;
typedef struct { uint32_t magic; pl_model_config_t data; uint32_t crc; } model_record_t;
static uint32_t counter_seq;
static bool between(double x,double lo,double hi){return isfinite(x)&&x>=lo&&x<=hi;}
void pl_default_cal(pl_cal_t *c){
    memset(c,0,sizeof *c);c->r_shunt=.001;c->i_gain=1;c->v_gain=1;
    for(unsigned n=0;n<ADC_COUNT;n++)c->adc_gain[n]=1;
    c->rail_ratio=2;c->drain_ratio=1027400.0/27400.0;
    c->pt_top=14700;c->ntc_top=10000;c->ntc_beta=3380;c->poa=poa_default_calibration();
    c->poa_enabled=true;
}
bool pl_cal_valid(const pl_cal_t *c){
    if(!between(c->r_shunt,.0008,.0012)||!between(c->i_offset_v,-.001,.001)||
        !between(c->i_gain,.8,1.2)||!between(c->v_gain,.8,1.2)||!between(c->v_offset,-2,2)||
        !between(c->alpha_shunt,-.001,.001)||!between(c->offset_drift,-.000001,.000001)||
        !between(c->rail_ratio,1.8,2.2)||!between(c->drain_ratio,34,42)||
        !between(c->pt_top,14000,15500)||!between(c->pt_lead,0,30)||
        !between(c->ntc_top,9500,10500)||!between(c->ntc_beta,3000,4000)||
        !between(c->ntc_offset,-10,10)||!between(c->poa_temp_offset,-10,10))return false;
    for(unsigned n=0;n<ADC_COUNT;n++)if(!between(c->adc_gain[n],.8,1.2)||!between(c->adc_offset[n],-.1,.1))return false;
    const poa_calibration_t *p=&c->poa;
    return between(p->shunt_ohm,.9,1.1)&&between(p->current_zero_uv,-5000,5000)&&
      between(p->isc_ref_ma_25,20,100)&&between(p->alpha_isc_per_k,-.005,.005)&&
      between(p->ntc_beta_k,3000,4000)&&between(p->ntc_ref_ohm,45000,49000);
}
static bool get(const char *key,void *p,size_t size){
    size_t n=size;return ready&&nvs_get_blob(nvs,key,p,&n)==ESP_OK&&n==size;
}
static esp_err_t put(const char *key,const void *p,size_t size){
    if(!ready)return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(persist_lock,portMAX_DELAY);
    esp_err_t e=nvs_set_blob(nvs,key,p,size);if(e==ESP_OK)e=nvs_commit(nvs);
    uint8_t check[size];if(e==ESP_OK&&(!get(key,check,size)||memcmp(check,p,size)))e=ESP_ERR_INVALID_CRC;
    xSemaphoreGive(persist_lock);return e;
}
static bool valid_count(counter_record_t *r){
    if(r->magic!=0x504c0101||r->crc!=pl_crc32(r,offsetof(counter_record_t,crc)))return false;
    for(unsigned i=0;i<C_COUNT;i++)if(!between(r->f_fraction[i],0,1)||!between(r->r_fraction[i],0,1))return false;
    return true;
}
void pl_load(void){
    persist_lock=xSemaphoreCreateMutex();configASSERT(persist_lock);
    pl_default_cal(&pl.cal);pl.model=(pl_model_config_t){.model={400,-.0033,1,-.0234375,0}};
    esp_err_t e=nvs_flash_init();
    if(e==ESP_OK)e=nvs_open("panellog",NVS_READWRITE,&nvs);
    ready=e==ESP_OK;
    if(!ready){pl.storage_fault=true;ESP_LOGE(TAG,"NVS %s; not erasing",esp_err_to_name(e));return;}
    cal_record_t c;model_record_t m;
    size_t len=0;
    if(get("cal",&c,sizeof c)){
        if(c.magic==0x504c0102&&c.crc==pl_crc32(&c,offsetof(cal_record_t,crc))&&pl_cal_valid(&c.data))pl.cal=c.data;
        else pl.storage_fault=true;
    }else if(nvs_get_blob(nvs,"cal",NULL,&len)!=ESP_ERR_NVS_NOT_FOUND)pl.storage_fault=true;
    if(get("model",&m,sizeof m)){
        if(m.magic==0x504c0103&&m.crc==pl_crc32(&m,offsetof(model_record_t,crc))&&pl_model_valid(&m.data.model))pl.model=m.data;
        else pl.storage_fault=true;
    }else if(nvs_get_blob(nvs,"model",NULL,&len)!=ESP_ERR_NVS_NOT_FOUND)pl.storage_fault=true;
    counter_record_t a={0},b={0};
    bool va=get("count_a",&a,sizeof a)&&valid_count(&a),vb=get("count_b",&b,sizeof b)&&valid_count(&b);
    if(va||vb){
        counter_record_t *r=va&&(!vb||a.seq>=b.seq)?&a:&b;
        counter_seq=r->seq;pl.counter_epoch=r->epoch;pl.counter_discontinuity=true;
        for(unsigned i=0;i<C_COUNT;i++){pl.counters[i].forward=r->forward[i];pl.counters[i].reverse=r->reverse[i];pl.counters[i].valid_us=r->valid_us[i];pl.counters[i].gap_us=r->gap_us[i];pl.counters[i].f_fraction=r->f_fraction[i];pl.counters[i].r_fraction=r->r_fraction[i];}
    }else{
        bool empty=nvs_get_blob(nvs,"count_a",NULL,&len)==ESP_ERR_NVS_NOT_FOUND&&nvs_get_blob(nvs,"count_b",NULL,&len)==ESP_ERR_NVS_NOT_FOUND;
        if(!empty){pl.storage_fault=true;pl.counter_discontinuity=true;}
        pl.counter_epoch=esp_random();if(!pl.counter_epoch)pl.counter_epoch=1;
    }
}
esp_err_t pl_save_cal(const pl_cal_t *c){
    if(!pl_cal_valid(c))return ESP_ERR_INVALID_ARG;
    cal_record_t r={0};r.magic=0x504c0102;r.data=*c;r.crc=pl_crc32(&r,offsetof(cal_record_t,crc));return put("cal",&r,sizeof r);
}
esp_err_t pl_save_model(const pl_model_config_t *m){
    if(!pl_model_valid(&m->model))return ESP_ERR_INVALID_ARG;
    model_record_t r={0};r.magic=0x504c0103;r.data=*m;r.crc=pl_crc32(&r,offsetof(model_record_t,crc));return put("model",&r,sizeof r);
}
esp_err_t pl_save_counters(const pl_shared_t *s){
    if(s->storage_fault)return ESP_ERR_INVALID_STATE;
    counter_record_t r={0};r.magic=0x504c0101;r.seq=counter_seq+1;r.epoch=s->counter_epoch;
    for(unsigned i=0;i<C_COUNT;i++){r.forward[i]=s->counters[i].forward;r.reverse[i]=s->counters[i].reverse;r.valid_us[i]=s->counters[i].valid_us;r.gap_us[i]=s->counters[i].gap_us;r.f_fraction[i]=s->counters[i].f_fraction;r.r_fraction[i]=s->counters[i].r_fraction;}
    r.crc=pl_crc32(&r,offsetof(counter_record_t,crc));
    esp_err_t e=put(r.seq&1?"count_a":"count_b",&r,sizeof r);
    if(e==ESP_OK)counter_seq=r.seq;
    return e;
}
