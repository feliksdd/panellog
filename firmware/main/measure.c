#include "runtime.h"
#include "board.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_timer.h"
#include <math.h>
#include <string.h>
static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t ina;
static bool configured;
static adc_oneshot_unit_handle_t adc;
static adc_cali_handle_t cal_handles[ADC_COUNT];
static adc_channel_t channels[ADC_COUNT];
static SemaphoreHandle_t adc_mutex;
static const int pins[]={PL_GPIO_RAIL,PL_GPIO_DRAIN,PL_GPIO_PT,PL_GPIO_NTC};
static esp_err_t wr(uint8_t reg,uint16_t v) {
    uint8_t x[]={reg,v>>8,v&255};
    return i2c_master_transmit(ina,x,sizeof x,15);
}
static esp_err_t rd(uint8_t reg,uint16_t *v) {
    uint8_t x[2];esp_err_t e=i2c_master_transmit_receive(ina,&reg,1,x,2,15);
    if(e==ESP_OK)*v=((uint16_t)x[0]<<8)|x[1];
    return e;
}
static esp_err_t setup_ina(void){
    uint16_t v;
    esp_err_t e=rd(0x3e,&v);if(e!=ESP_OK)return e;if(v!=0x5449)return ESP_ERR_INVALID_RESPONSE;
    /* INA237 documents MANUFACTURER_ID only, not INA228-style DEVICE_ID. */
    if((e=wr(0,0x0010))!=ESP_OK)return e; /* ADCRANGE=1 */
    if((e=wr(2,6554))!=ESP_OK)return e; /* 2 mA LSB, 1 mΩ */
    e=rd(0,&v);if(e!=ESP_OK)return e;
    if(!(v&0x0010))return ESP_ERR_INVALID_RESPONSE;
    e=rd(2,&v);if(e!=ESP_OK)return e;
    if(v!=6554)return ESP_ERR_INVALID_RESPONSE;
    configured=true;return ESP_OK;
}
esp_err_t pl_measure_init(void){
    adc_mutex=xSemaphoreCreateMutex(); if(!adc_mutex)return ESP_ERR_NO_MEM;
    adc_oneshot_unit_init_cfg_t u={.unit_id=ADC_UNIT_1};
    esp_err_t e=adc_oneshot_new_unit(&u,&adc);
    if(e!=ESP_OK)return e;
    for(unsigned i=0;i<ADC_COUNT;i++){
        adc_unit_t unit;e=adc_oneshot_io_to_channel(pins[i],&unit,&channels[i]);
        if(e!=ESP_OK)return e;
        if(unit!=ADC_UNIT_1)return ESP_ERR_INVALID_STATE;
        adc_atten_t atten=i==ADC_PT?ADC_ATTEN_DB_0:ADC_ATTEN_DB_12;
        adc_oneshot_chan_cfg_t cc={.atten=atten,.bitwidth=ADC_BITWIDTH_DEFAULT};
        e=adc_oneshot_config_channel(adc,channels[i],&cc);if(e!=ESP_OK)return e;
        adc_cali_curve_fitting_config_t cfg={.unit_id=unit,.chan=channels[i],.atten=atten,.bitwidth=ADC_BITWIDTH_DEFAULT};
        e=adc_cali_create_scheme_curve_fitting(&cfg,&cal_handles[i]);
        if(e!=ESP_OK)cal_handles[i]=NULL;
    }
    i2c_master_bus_config_t bc={.i2c_port=I2C_NUM_0,.sda_io_num=PL_GPIO_INA_SDA,.scl_io_num=PL_GPIO_INA_SCL,.clk_source=I2C_CLK_SRC_DEFAULT,.glitch_ignore_cnt=7};
    e=i2c_new_master_bus(&bc,&bus);if(e!=ESP_OK)return e;
    i2c_device_config_t dc={.dev_addr_length=I2C_ADDR_BIT_LEN_7,.device_address=0x40,.scl_speed_hz=100000};
    e=i2c_master_bus_add_device(bus,&dc,&ina);return e;
}
esp_err_t pl_read_adc(unsigned c,const pl_cal_t *cal,pl_adc_t *out){
    *out=(pl_adc_t){.raw=-1,.v=NAN};
    if(c>=ADC_COUNT||!adc||!adc_mutex||!cal_handles[c])return ESP_ERR_INVALID_STATE;
    if(xSemaphoreTake(adc_mutex,pdMS_TO_TICKS(10))!=pdTRUE)return ESP_ERR_TIMEOUT;
    int raw=0,sum=0,mv;
    esp_err_t e=ESP_OK;
    /* first conversion discarded after MUX change; individual raw values averaged */
    e=adc_oneshot_read(adc,channels[c],&raw);
    for(int j=0;j<16&&e==ESP_OK;j++){e=adc_oneshot_read(adc,channels[c],&raw);sum+=raw;}
    raw=(sum+8)/16;
    if(e==ESP_OK)e=adc_cali_raw_to_voltage(cal_handles[c],raw,&mv);
    xSemaphoreGive(adc_mutex);
    out->raw=raw;
    if(e!=ESP_OK)return e;
    out->v=mv*.001*cal->adc_gain[c]+cal->adc_offset[c];
    out->valid=raw>5&&raw<4090&&isfinite(out->v)&&out->v>=0;
    /* Drain near zero is legitimate; calibrated zero may be below ADC floor. */
    if(c==ADC_DRAIN&&raw<=5&&raw>=0){out->v=0;out->valid=true;}
    return out->valid?ESP_OK:ESP_ERR_INVALID_RESPONSE;
}
esp_err_t pl_read_ina(const pl_cal_t *cal,double temp,pl_electrical_t *out){
    *out=(pl_electrical_t){.voltage=NAN,.amps=NAN,.watts=NAN,.ina_temp=NAN,.shunt_mv=NAN};
    if(!ina)return ESP_ERR_INVALID_STATE;
    esp_err_t e;
    if(!configured){e=setup_ina();if(e!=ESP_OK)return e;}
    /* Triggered VBUS/VSHUNT/TEMP, 1052 us each, 16 averages = ~50.5 ms.
       One-shot prevents register tuple changing during read. */
    const uint16_t adc_cfg=(7u<<12)|(5u<<9)|(5u<<6)|(5u<<3)|2u;
    if((e=wr(1,adc_cfg))!=ESP_OK)goto fail;
    int64_t start=esp_timer_get_time();
    do {
        vTaskDelay(pdMS_TO_TICKS(5));
        if((e=rd(0x0b,&out->diag))!=ESP_OK)goto fail;
        if(out->diag&2)break; /* CNVRF bit 1 */
    }while(esp_timer_get_time()-start<85000);
    if(!(out->diag&2)){e=ESP_ERR_TIMEOUT;goto fail;}
    if((e=rd(0,&out->config))!=ESP_OK||(e=rd(1,&out->adc_config))!=ESP_OK||
       (e=rd(2,&out->shunt_cal))!=ESP_OK||(e=rd(0x3e,&out->manufacturer_id))!=ESP_OK)goto fail;
    if(out->config!=0x0010||out->adc_config!=adc_cfg||out->shunt_cal!=6554||out->manufacturer_id!=0x5449){e=ESP_ERR_INVALID_RESPONSE;goto fail;}
    if((e=rd(4,&out->shunt))!=ESP_OK||(e=rd(5,&out->bus))!=ESP_OK||
       (e=rd(6,&out->die))!=ESP_OK||(e=rd(7,&out->current))!=ESP_OK)goto fail;
    {uint8_t reg=8,x[3];e=i2c_master_transmit_receive(ina,&reg,1,x,3,15);if(e!=ESP_OK)goto fail;
     out->power=(uint32_t)x[0]<<16|(uint32_t)x[1]<<8|x[2];}
    out->us=esp_timer_get_time();
    out->ina_temp=((int16_t)out->die /16)*.125;
    out->shunt_mv=(int16_t)out->shunt*.00125;
    double d=isfinite(temp)?temp-25:0;
    if(!isfinite(temp)&&(cal->alpha_shunt!=0||cal->offset_drift!=0))return ESP_ERR_INVALID_RESPONSE;
    double r=cal->r_shunt*(1+cal->alpha_shunt*d);
    out->voltage=out->bus*.003125*cal->v_gain+cal->v_offset;
    out->amps=(out->shunt_mv*.001-cal->i_offset_v-cal->offset_drift*d)*cal->i_gain/r;
    out->watts=out->voltage*out->amps;
    out->valid=out->shunt!=0x7fff&&out->shunt!=0x8000&&out->voltage>=0&&out->voltage<=85&&
        isfinite(out->watts)&&out->ina_temp>=-40&&out->ina_temp<=125;
    return out->valid?ESP_OK:ESP_ERR_INVALID_RESPONSE;
fail:
    configured=false; i2c_master_bus_reset(bus);return e;
}
