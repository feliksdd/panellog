#include "runtime.h"
#include "esp_zigbee_core.h"
#include "esp_zigbee_cluster.h"
#include "ha/esp_zigbee_ha_standard.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <stdatomic.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#define TAG "pl_zb"
#define EP 1
#define CL 0xfc10
#define SNAP 0
#define REQ 1
#define RESP 2
#define PL_MANUF 0xfff1
#define PL_IMAGE 1
#define FRAME 56
#define CHUNK 40
#define MAXCFG 2048
#define JOIN_S 180
#define NOW_S ((int32_t)(esp_timer_get_time()/1000000))
static atomic_bool ready, joined, ota_busy, factory_new;
static atomic_int channel, short_addr, stable_since;
static atomic_int pair_until;
static QueueHandle_t jobs;
static uint8_t attrs[3][FRAME+1]={{FRAME},{FRAME},{FRAME}};
static uint32_t report_seq;
static esp_ota_handle_t ota_handle;
static const esp_partition_t *ota_part;
static uint32_t ota_written, ota_size, ota_total, ota_version;
static uint8_t ota_header[6], ota_header_n;
static bool ota_open, ota_checked;
static int64_t ota_last;
typedef struct {uint8_t type; uint8_t data[FRAME];} job_t;
#define F(k) #k,
static const char *fields[]={
#include "wire_fields.h"
};
#undef F
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static uint16_t get16(const uint8_t *p){return (uint16_t)p[0]|((uint16_t)p[1]<<8);}
static void put32(uint8_t *p,uint32_t v){for(int i=0;i<4;i++)p[i]=v>>(8*i);}
static void put16(uint8_t *p,uint16_t v){p[0]=v;p[1]=v>>8;}
bool pl_ota_active(void){return atomic_load(&ota_busy);}
static bool send_frame(uint16_t attr,const uint8_t *data){
    if(!atomic_load(&joined)||!esp_zb_lock_acquire(pdMS_TO_TICKS(500)))return false;
    uint8_t v[FRAME+1]={FRAME};memcpy(v+1,data,FRAME);
    esp_zb_zcl_status_t r=esp_zb_zcl_set_attribute_val(EP,CL,ESP_ZB_ZCL_CLUSTER_SERVER_ROLE,attr,v,false);
    esp_zb_zcl_report_attr_cmd_t cmd={.address_mode=ESP_ZB_APS_ADDR_MODE_16_ENDP_PRESENT,.clusterID=CL,
        .direction=ESP_ZB_ZCL_CMD_DIRECTION_TO_CLI,.attributeID=attr,.dis_default_resp=1};
    cmd.zcl_basic_cmd.dst_addr_u.addr_short=0;cmd.zcl_basic_cmd.dst_endpoint=1;cmd.zcl_basic_cmd.src_endpoint=EP;
    esp_err_t e=r==ESP_ZB_ZCL_STATUS_SUCCESS?esp_zb_zcl_report_attr_cmd_req(&cmd):ESP_FAIL;
    esp_zb_lock_release();return e==ESP_OK;
}
static double field(cJSON *root,const char *name){
    char path[80];snprintf(path,sizeof path,"%s",name);char *save=NULL;
    cJSON *v=root;
    for(char *p=strtok_r(path,".",&save);p&&v;p=strtok_r(NULL,".",&save))
        v=cJSON_IsArray(v)?cJSON_GetArrayItem(v,atoi(p)):cJSON_GetObjectItemCaseSensitive(v,p);
    if(cJSON_IsNumber(v))return v->valuedouble;
    if(cJSON_IsBool(v))return cJSON_IsTrue(v);
    if(cJSON_IsString(v)){
        if(!strcmp(name,"firmware_version"))return PL_FILE_VERSION;
        if(!strcmp(name,"state"))return !strcmp(v->valuestring,"ON");
        if(!strcmp(name,"shutdown_feedback")){
            const char *f[]={"unknown","on_plausible","off_plausible","transition","mismatch"};
            for(unsigned i=0;i<5;i++)if(!strcmp(v->valuestring,f[i]))return i;
        }
    }
    return NAN;
}
static void snapshot(void){
    cJSON *o=pl_status_json(true);if(!o)return;
    const unsigned n=sizeof(fields)/sizeof(fields[0]), count=(n+4)/5;
    uint32_t seq=++report_seq,boot=field(o,"boot_id");
    for(unsigned i=0;i<count&&!pl_ota_active();i++){
        uint8_t f[FRAME]={1,0,i,count};put32(f+4,boot);put32(f+8,seq);
        for(unsigned j=0;j<5;j++){unsigned k=i*5+j;double x=k<n?field(o,fields[k]):NAN;memcpy(f+12+j*8,&x,8);}
        if(!send_frame(SNAP,f))break;
        vTaskDelay(pdMS_TO_TICKS(65));
    }
    cJSON_Delete(o);
}
static void response(uint32_t txn,uint8_t op,const char *s){
    size_t n=strlen(s);if(n>MAXCFG)return;
    uint32_t crc=pl_crc32(s,n);unsigned count=(n+CHUNK-1)/CHUNK;if(!count)count=1;
    for(unsigned i=0;i<count;i++){
        uint8_t f[FRAME]={1,op,i,count};put32(f+4,txn);put32(f+8,crc);put16(f+12,n);
        size_t left=n-i*CHUNK;if(left>CHUNK)left=CHUNK;memcpy(f+16,s+i*CHUNK,left);
        if(!send_frame(RESP,f))break;
        vTaskDelay(pdMS_TO_TICKS(65));
    }
}
static void error_response(uint32_t txn,uint8_t op,esp_err_t e){
    pl_shared_t s;pl_copy(&s);
    char out[160];snprintf(out,sizeof out,"{\"result\":\"%s\",\"calibration_revision\":%lu,\"model_revision\":%lu}",esp_err_to_name(e),(unsigned long)s.cal.revision,(unsigned long)s.model.revision);
    response(txn,op,out);
}
static void request(const uint8_t *p){
    static char buf[MAXCFG+1];
    static uint32_t last_id,last_hash;static uint8_t last_op;static bool have_last;static esp_err_t last_error;
    static uint32_t txn, crc;static unsigned next,total,nbytes;static uint8_t op;static int64_t expiry;
    unsigned idx=p[2],cnt=p[3],len=get16(p+12);uint32_t id=get32(p+4),hash=get32(p+8);
    if(p[0]!=1||!cnt||idx>=cnt||len>MAXCFG||cnt!=(len?((len+CHUNK-1)/CHUNK):1)){error_response(id,p[1],ESP_ERR_INVALID_ARG);return;}
    if(idx==0){txn=id;crc=hash;next=0;total=cnt;nbytes=len;op=p[1];expiry=esp_timer_get_time()+10000000;}
    if(id!=txn||hash!=crc||cnt!=total||len!=nbytes||p[1]!=op||idx!=next||esp_timer_get_time()>expiry){next=0;error_response(id,p[1],ESP_ERR_INVALID_STATE);return;}
    unsigned off=idx*CHUNK,rem=len-off;if(rem>CHUNK)rem=CHUNK;memcpy(buf+off,p+16,rem);next++;
    if(next!=total)return;
    next=0;buf[len]=0;
    if(pl_crc32(buf,len)!=crc||strlen(buf)!=len){error_response(id,op,ESP_ERR_INVALID_CRC);return;}
    if(op==1||op==2){cJSON *o=pl_config_json(op==2);char *s=cJSON_PrintUnformatted(o);if(s){response(id,op,s);cJSON_free(s);}cJSON_Delete(o);return;}
    if(have_last&&txn==last_id&&op==last_op){
        error_response(id,op,hash==last_hash?last_error:ESP_ERR_INVALID_ARG);return;
    }
    esp_err_t e=ESP_ERR_INVALID_ARG;
    if(op==3||op==4){
        pl_shared_t s;pl_copy(&s);
        if(pl_ota_active()||!s.armed||s.act.off||esp_timer_get_time()>=s.armed_until_us)e=ESP_ERR_INVALID_STATE;else e=pl_config_set(buf,op==4);
    }else if(op==5)e=pl_act_command(buf,false);
    else if(op==6){snapshot();e=ESP_OK;}
    if(op>=3&&op<=5){have_last=true;last_id=id;last_op=op;last_hash=hash;last_error=e;}
    error_response(id,op,e);
}
static void steering(uint8_t unused){
    (void)unused;
    if(!atomic_load(&joined)&&NOW_S<atomic_load(&pair_until))
        esp_zb_bdb_start_top_level_commissioning(ESP_ZB_BDB_MODE_NETWORK_STEERING);
}
static void init_retry(uint8_t unused){(void)unused;esp_zb_bdb_start_top_level_commissioning(ESP_ZB_BDB_MODE_INITIALIZATION);}
static unsigned backoff=1000;
static void record_join(void){
    atomic_store(&joined,true);atomic_store(&factory_new,false);atomic_store(&pair_until,0);backoff=1000;
    atomic_store(&channel,esp_zb_get_current_channel());atomic_store(&short_addr,esp_zb_get_short_address());
    ESP_LOGI(TAG,"Joined/rejoined channel %d address %04x",atomic_load(&channel),atomic_load(&short_addr));
}
void esp_zb_app_signal_handler(esp_zb_app_signal_t *signal){
    esp_zb_app_signal_type_t sig=*signal->p_app_signal;esp_err_t e=signal->esp_err_status;
    switch(sig){
    case ESP_ZB_ZDO_SIGNAL_SKIP_STARTUP: init_retry(0);break;
    case ESP_ZB_BDB_SIGNAL_DEVICE_FIRST_START:
    case ESP_ZB_BDB_SIGNAL_DEVICE_REBOOT:
        if(e!=ESP_OK){esp_zb_scheduler_alarm(init_retry,0,5000);break;}
        atomic_store(&ready,true);
        atomic_store(&factory_new,esp_zb_bdb_is_factory_new());
        if(atomic_load(&factory_new)){atomic_store(&pair_until,NOW_S+JOIN_S);steering(0);}
        else if(esp_zb_bdb_dev_joined())record_join();
        break;
    case ESP_ZB_BDB_SIGNAL_STEERING:
        if(e==ESP_OK)record_join();
        else if(NOW_S<atomic_load(&pair_until)){
            esp_zb_scheduler_alarm(steering,0,backoff);if(backoff<30000)backoff*=2;
        }
        break;
    case ESP_ZB_NWK_SIGNAL_NO_ACTIVE_LINKS_LEFT:
    case ESP_ZB_ZDO_SIGNAL_LEAVE:
        atomic_store(&joined,false);break;
    case ESP_ZB_BDB_SIGNAL_TC_REJOIN_DONE:
        if(e==ESP_OK&&esp_zb_bdb_dev_joined())record_join();
        break;
    default:break;
    }
}
static bool supply_good(void){
    pl_shared_t s;pl_copy(&s);return s.analog.pgood&&s.analog.rail>=3.0&&s.analog.rail<=3.6&&
        s.electrical.valid&&esp_timer_get_time()-s.electrical.us<300000&&s.electrical.voltage>=18&&!s.act.off&&!s.armed&&!s.storage_fault;
}
static bool ota_supply(void){int t=atomic_load(&stable_since);return t>0&&NOW_S-t>=30&&supply_good();}
static esp_err_t ota_abort(esp_err_t e){
    if(ota_open)esp_ota_abort(ota_handle);
    ota_open=false;ota_checked=false;atomic_store(&ota_busy,false);
    ESP_LOGW(TAG,"OTA stopped: %s",esp_err_to_name(e));return e;
}
static esp_err_t ota_value(const esp_zb_zcl_ota_upgrade_value_message_t *m){
    if(m->info.status!=ESP_ZB_ZCL_STATUS_SUCCESS)return ota_abort(ESP_FAIL);
    switch(m->upgrade_status){
    case ESP_ZB_ZCL_OTA_UPGRADE_STATUS_START:
        atomic_store(&ota_busy,true);if(!ota_supply())return ota_abort(ESP_ERR_INVALID_STATE);
        ota_part=esp_ota_get_next_update_partition(NULL);if(!ota_part)return ota_abort(ESP_ERR_NOT_FOUND);
        ota_header_n=0;ota_written=ota_size=ota_total=0;ota_checked=false;
        if(esp_ota_begin(ota_part,OTA_WITH_SEQUENTIAL_WRITES,&ota_handle)!=ESP_OK)return ota_abort(ESP_FAIL);
        ota_open=true;ota_last=esp_timer_get_time();return ESP_OK;
    case ESP_ZB_ZCL_OTA_UPGRADE_STATUS_RECEIVE:{
        if(!ota_open||!ota_supply()||!m->payload||m->ota_header.manufacturer_code!=PL_MANUF||
           m->ota_header.image_type!=PL_IMAGE||m->ota_header.file_version<=PL_FILE_VERSION)return ota_abort(ESP_ERR_INVALID_STATE);
        ota_last=esp_timer_get_time();
        if(ota_total&&(ota_total!=m->ota_header.image_size||ota_version!=m->ota_header.file_version))return ota_abort(ESP_ERR_INVALID_ARG);
        ota_total=m->ota_header.image_size;ota_version=m->ota_header.file_version;
        const uint8_t *p=m->payload;unsigned n=m->payload_size;
        while(ota_header_n<6&&n){ota_header[ota_header_n++]=*p++;n--;}
        if(ota_header_n==6&&!ota_size){
            ota_size=get32(ota_header+2);
            if(get16(ota_header)||!ota_size||ota_size>ota_part->size||ota_size+6!=ota_total)return ota_abort(ESP_ERR_INVALID_SIZE);
        }
        if(n){if(n>ota_size-ota_written)return ota_abort(ESP_ERR_INVALID_SIZE);
            esp_err_t e=esp_ota_write(ota_handle,p,n);if(e!=ESP_OK)return ota_abort(e);ota_written+=n;}
        return ESP_OK;}
    case ESP_ZB_ZCL_OTA_UPGRADE_STATUS_CHECK:{
        if(!ota_open||!ota_supply()||!ota_size||ota_written!=ota_size)return ota_abort(ESP_ERR_INVALID_SIZE);
        esp_err_t e=esp_ota_end(ota_handle);ota_open=false;
        if(e!=ESP_OK)return ota_abort(e);
        esp_app_desc_t desc;
        if(esp_ota_get_partition_description(ota_part,&desc)!=ESP_OK||strcmp(desc.project_name,"panellog"))return ota_abort(ESP_ERR_INVALID_VERSION);
        unsigned major,minor,patch; char extra;
        if(sscanf(desc.version,"%u.%u.%u%c",&major,&minor,&patch,&extra)!=3||major>255||minor>255||patch>255||
           ((major<<24)|(minor<<16)|(patch<<8))!=ota_version)return ota_abort(ESP_ERR_INVALID_VERSION);
        ota_checked=true;return ESP_OK;}
    case ESP_ZB_ZCL_OTA_UPGRADE_STATUS_FINISH:{
        if(!ota_checked||!ota_supply())return ota_abort(ESP_ERR_INVALID_STATE);
        pl_shared_t s;pl_copy(&s);if(pl_save_counters(&s)!=ESP_OK)return ota_abort(ESP_FAIL);
        esp_err_t e=esp_ota_set_boot_partition(ota_part);if(e!=ESP_OK)return ota_abort(e);
        esp_restart();return ESP_OK;}
    case ESP_ZB_ZCL_OTA_UPGRADE_STATUS_APPLY:return ota_supply()?ESP_OK:ota_abort(ESP_ERR_INVALID_STATE);
    case ESP_ZB_ZCL_OTA_UPGRADE_STATUS_ABORT:
    case ESP_ZB_ZCL_OTA_UPGRADE_STATUS_ERROR:return ota_abort(ESP_FAIL);
    default:return ESP_OK;
    }
}
static esp_err_t action(esp_zb_core_action_callback_id_t id,const void *message){
    if(!message)return ESP_ERR_INVALID_ARG;
    if(id==ESP_ZB_CORE_SET_ATTR_VALUE_CB_ID){
        const esp_zb_zcl_set_attr_value_message_t *m=message;
        if(m->info.cluster==CL&&m->attribute.id==REQ&&m->info.status==ESP_ZB_ZCL_STATUS_SUCCESS){
            const uint8_t *v=m->attribute.data.value;
            if(!v||m->attribute.data.size<FRAME||v[0]!=FRAME||m->attribute.data.type!=ESP_ZB_ZCL_ATTR_TYPE_OCTET_STRING)return ESP_ERR_INVALID_ARG;
            job_t j={.type=1};memcpy(j.data,v+1,FRAME);
            return xQueueSend(jobs,&j,0)==pdTRUE?ESP_OK:ESP_ERR_NO_MEM;
        }
    }else if(id==ESP_ZB_CORE_OTA_UPGRADE_VALUE_CB_ID)return ota_value(message);
    else if(id==ESP_ZB_CORE_OTA_UPGRADE_QUERY_IMAGE_RESP_CB_ID){
        const esp_zb_zcl_ota_upgrade_query_image_resp_message_t *m=message;
        if(m->info.status==ESP_ZB_ZCL_STATUS_SUCCESS&&m->query_status==ESP_ZB_ZCL_STATUS_SUCCESS)
            return ota_supply()&&m->manufacturer_code==PL_MANUF&&m->image_type==PL_IMAGE&&m->file_version>PL_FILE_VERSION?ESP_OK:ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}
static void zb_task(void *arg){
    (void)arg;esp_zb_cfg_t cfg={.esp_zb_role=ESP_ZB_DEVICE_TYPE_ED,.install_code_policy=false,
       .nwk_cfg.zed_cfg={.ed_timeout=ESP_ZB_ED_AGING_TIMEOUT_256MIN,.keep_alive=30000}};
    esp_zb_init(&cfg);esp_zb_set_rx_on_when_idle(true);
    esp_zb_attribute_list_t *basic=esp_zb_basic_cluster_create(NULL);
    ESP_ERROR_CHECK(esp_zb_basic_cluster_add_attr(basic,ESP_ZB_ZCL_ATTR_BASIC_MANUFACTURER_NAME_ID,"\x08""PanelLog"));
    ESP_ERROR_CHECK(esp_zb_basic_cluster_add_attr(basic,ESP_ZB_ZCL_ATTR_BASIC_MODEL_IDENTIFIER_ID,"\x08""PanelLog"));
    char version[34]={sizeof(PL_VERSION)-1};memcpy(version+1,PL_VERSION,sizeof(PL_VERSION)-1);
    ESP_ERROR_CHECK(esp_zb_basic_cluster_add_attr(basic,ESP_ZB_ZCL_ATTR_BASIC_SW_BUILD_ID,version));
    esp_zb_attribute_list_t *custom=esp_zb_zcl_attr_list_create(CL);
    for(unsigned i=0;i<3;i++)ESP_ERROR_CHECK(esp_zb_custom_cluster_add_custom_attr(custom,i,ESP_ZB_ZCL_ATTR_TYPE_OCTET_STRING,
        i==REQ?ESP_ZB_ZCL_ATTR_ACCESS_READ_WRITE:ESP_ZB_ZCL_ATTR_ACCESS_READ_ONLY|ESP_ZB_ZCL_ATTR_ACCESS_REPORTING,attrs[i]));
    esp_zb_ota_cluster_cfg_t oc={.ota_upgrade_file_version=PL_FILE_VERSION,.ota_upgrade_downloaded_file_ver=PL_FILE_VERSION,
       .ota_upgrade_manufacturer=PL_MANUF,.ota_upgrade_image_type=PL_IMAGE};
    esp_zb_attribute_list_t *ota=esp_zb_ota_cluster_create(&oc);
    esp_zb_zcl_ota_upgrade_client_variable_t ov={.timer_query=ESP_ZB_ZCL_OTA_UPGRADE_QUERY_TIMER_COUNT_DEF,.hw_version=1,.max_data_size=48};
    uint16_t server=0xffff;uint8_t sep=0xff;
    ESP_ERROR_CHECK(esp_zb_ota_cluster_add_attr(ota,ESP_ZB_ZCL_ATTR_OTA_UPGRADE_CLIENT_DATA_ID,&ov));
    ESP_ERROR_CHECK(esp_zb_ota_cluster_add_attr(ota,ESP_ZB_ZCL_ATTR_OTA_UPGRADE_SERVER_ADDR_ID,&server));
    ESP_ERROR_CHECK(esp_zb_ota_cluster_add_attr(ota,ESP_ZB_ZCL_ATTR_OTA_UPGRADE_SERVER_ENDPOINT_ID,&sep));
    esp_zb_cluster_list_t *cl=esp_zb_zcl_cluster_list_create();
    ESP_ERROR_CHECK(esp_zb_cluster_list_add_basic_cluster(cl,basic,ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));
    ESP_ERROR_CHECK(esp_zb_cluster_list_add_identify_cluster(cl,esp_zb_identify_cluster_create(NULL),ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));
    ESP_ERROR_CHECK(esp_zb_cluster_list_add_custom_cluster(cl,custom,ESP_ZB_ZCL_CLUSTER_SERVER_ROLE));
    ESP_ERROR_CHECK(esp_zb_cluster_list_add_ota_cluster(cl,ota,ESP_ZB_ZCL_CLUSTER_CLIENT_ROLE));
    esp_zb_ep_list_t *ep=esp_zb_ep_list_create();
    esp_zb_endpoint_config_t ec={.endpoint=EP,.app_profile_id=ESP_ZB_AF_HA_PROFILE_ID,.app_device_id=ESP_ZB_HA_TEST_DEVICE_ID};
    ESP_ERROR_CHECK(esp_zb_ep_list_add_ep(ep,cl,ec));ESP_ERROR_CHECK(esp_zb_device_register(ep));
    esp_zb_core_action_handler_register(action);esp_zb_set_primary_network_channel_set(ESP_ZB_TRANSCEIVER_ALL_CHANNELS_MASK);
    ESP_ERROR_CHECK(esp_zb_start(false));esp_zb_stack_main_loop();
}
static void worker(void *arg){
    (void)arg;int64_t last=0;
    for(;;){
        job_t j;if(xQueueReceive(jobs,&j,pdMS_TO_TICKS(200))==pdTRUE){
            if(j.type==1)request(j.data);
            else if(esp_zb_lock_acquire(pdMS_TO_TICKS(500))){
                if(j.type==2&&!esp_zb_bdb_dev_joined()){atomic_store(&pair_until,NOW_S+JOIN_S);steering(0);}
                else if(j.type==3){esp_restart();}
                else if(j.type==4){esp_zb_factory_reset();}
                esp_zb_lock_release();
            }
        }
        int64_t now=esp_timer_get_time();
        if(!supply_good())atomic_store(&stable_since,0);else if(!atomic_load(&stable_since)&&NOW_S>0)atomic_store(&stable_since,NOW_S);
        if(atomic_load(&ready)&&esp_zb_lock_acquire(pdMS_TO_TICKS(100))){
            bool is_joined=esp_zb_bdb_dev_joined();
            if(is_joined&&!atomic_load(&joined))record_join();
            if(!is_joined)atomic_store(&joined,false);
            if(atomic_load(&pair_until)&&NOW_S>=atomic_load(&pair_until)){atomic_store(&pair_until,0);esp_zb_bdb_cancel_steering();}
            if(pl_ota_active()&&(!supply_good()||now-ota_last>180000000))ota_abort(ESP_ERR_TIMEOUT);
            esp_zb_lock_release();
        }
        if(atomic_load(&joined)&&!pl_ota_active()&&now-last>=15000000){last=now;snapshot();}
    }
}
cJSON *pl_zigbee_status(void){
    cJSON *o=cJSON_CreateObject();cJSON_AddBoolToObject(o,"ready",atomic_load(&ready));cJSON_AddBoolToObject(o,"joined",atomic_load(&joined));
    cJSON_AddNumberToObject(o,"channel",atomic_load(&channel));cJSON_AddNumberToObject(o,"short_address",atomic_load(&short_addr));
    cJSON_AddNumberToObject(o,"pair_remaining_s",fmax(0,atomic_load(&pair_until)-NOW_S));
    cJSON_AddBoolToObject(o,"ota_active",pl_ota_active());
    cJSON_AddBoolToObject(o,"factory_new",atomic_load(&factory_new));return o;
}
esp_err_t pl_zigbee_command(const char *cmd){
    if(!atomic_load(&ready)||pl_ota_active())return ESP_ERR_INVALID_STATE;
    job_t j={0};
    if(!strcmp(cmd,"zigbee_pair")){if(atomic_load(&joined)||!atomic_load(&factory_new))return ESP_ERR_INVALID_STATE;j.type=2;}
    else if(!strcmp(cmd,"zigbee_rejoin"))j.type=3;
    else if(!strcmp(cmd,"zigbee_reset"))j.type=4;
    else return ESP_ERR_INVALID_ARG;
    pl_shared_t s;pl_copy(&s);if(s.act.off||s.armed)return ESP_ERR_INVALID_STATE;
    return xQueueSend(jobs,&j,0)==pdTRUE?ESP_OK:ESP_ERR_NO_MEM;
}
void pl_zigbee_start(void){
    jobs=xQueueCreate(32,sizeof(job_t));configASSERT(jobs);
    esp_zb_platform_config_t cfg={.radio_config={.radio_mode=ZB_RADIO_MODE_NATIVE},.host_config={.host_connection_mode=ZB_HOST_CONNECTION_MODE_NONE}};
    ESP_ERROR_CHECK(esp_zb_platform_config(&cfg));
    configASSERT(xTaskCreate(zb_task,"zigbee",8192,NULL,5,NULL)==pdPASS);
    configASSERT(xTaskCreate(worker,"zb_service",8192,NULL,3,NULL)==pdPASS);
}
