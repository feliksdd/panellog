// PanelLog v0.2.x; standalone converter for Zigbee2MQTT 2.x.
import exposes from 'zigbee-herdsman-converters/lib/exposes';
import {deviceAddCustomCluster} from 'zigbee-herdsman-converters/lib/modernExtend';
import {Zcl} from 'zigbee-herdsman';
import {logger} from 'zigbee-herdsman-converters/lib/logger';
import {randomBytes} from 'node:crypto';
const e=exposes.presets, ea=exposes.access;
const fields = ["schema_version", "boot_id", "window_seq", "sample_end_ms", "uptime_s", "reset_reason", "calibration_revision", "model_revision", "counter_epoch", "voltage", "current", "power", "shunt_voltage", "ina_temperature", "module_temperature", "pcb_temperature", "pt1000_resistance", "pcb_ntc_resistance", "supply_voltage", "drain_voltage", "irradiance", "irradiance_raw", "reference_cell_temperature", "reference_ntc_resistance", "reference_current", "reference_voltage", "poa_supply_voltage", "poa_age_s", "module_temperature_age_s", "power_expected", "power_normalized_25c", "temperature_factor", "power_deviation", "performance_ratio", "measurement_valid", "model_valid", "pgood", "poa_present", "calibrated", "poa_calibrated", "temperature_curves_provisional", "storage_fault", "counter_discontinuity", "energy", "energy_reverse", "charge", "charge_reverse", "irradiation", "energy_expected", "energy_curtailed_estimated", "valid_seconds.energy", "valid_seconds.charge", "valid_seconds.irradiation", "valid_seconds.expected", "valid_seconds.curtailed", "gap_seconds.energy", "gap_seconds.charge", "gap_seconds.irradiation", "gap_seconds.expected", "gap_seconds.curtailed", "state", "shutdown_feedback", "shutdown_fault", "armed", "last_command_id", "lease_remaining_s", "quality_flags", "fault_flags", "raw.adc.0.counts", "raw.adc.0.mv", "raw.adc.1.counts", "raw.adc.1.mv", "raw.adc.2.counts", "raw.adc.2.mv", "raw.adc.3.counts", "raw.adc.3.mv", "raw.ina_vshunt", "raw.ina_vbus", "raw.ina_dietemp", "raw.ina_config", "raw.ina_adc_config", "raw.ina_shunt_cal", "raw.ina_manufacturer_id", "raw.ina_current", "raw.ina_power", "raw.ina_diag_alrt", "raw.poa_n01", "raw.poa_n2", "raw.poa_n3", "raw.ina_errors", "raw.poa_errors", "raw.poa_recoveries", "raw.free_heap", "raw.min_free_heap", "firmware_version"];
const FRAME=56, CHUNK=40, MAXCFG=2048, CL='panelLog';
const NS='zhc:panellog';
const CLUSTER={name:CL,ID:0xfc10,attributes:{
 snapshot:{name:'snapshot',ID:0,type:Zcl.DataType.OCTET_STR,read:true},
 request:{name:'request',ID:1,type:Zcl.DataType.OCTET_STR,read:true,write:true},
 response:{name:'response',ID:2,type:Zcl.DataType.OCTET_STR,read:true}
},commands:{},commandsResponse:{}};
// External definitions can be reloaded after the device's start event.
// Refresh stale device-side metadata, not just the converter definition.
function ensureCluster(device){
 const previous=device.customClusters?.[CL];
 if(previous===CLUSTER)return;
 device.addCustomCluster(CL,CLUSTER);
 logger.info(`PanelLog cluster v3 registered for ${device.ieeeAddr}; previous request=${JSON.stringify(previous?.attributes?.request??null)}`,NS);
}
const booleanKeys=new Set(['measurement_valid','model_valid','pgood','poa_present','calibrated','poa_calibrated','temperature_curves_provisional','storage_fault','counter_discontinuity','shutdown_fault','armed']);
const feedback=['unknown','on_plausible','off_plausible','transition','mismatch'];
const units={
 voltage:'V',current:'A',power:'W',shunt_voltage:'mV',ina_temperature:'°C',module_temperature:'°C',pcb_temperature:'°C',
 pt1000_resistance:'Ω',pcb_ntc_resistance:'Ω',supply_voltage:'V',drain_voltage:'V',irradiance:'W/m²',irradiance_raw:'W/m²',
 reference_cell_temperature:'°C',reference_ntc_resistance:'Ω',reference_current:'mA',reference_voltage:'mV',poa_supply_voltage:'V',
 power_expected:'W',power_normalized_25c:'W',power_deviation:'W',energy:'kWh',energy_reverse:'kWh',charge:'Ah',charge_reverse:'Ah',
 irradiation:'kWh/m²',energy_expected:'kWh',energy_curtailed_estimated:'kWh',poa_age_s:'s',module_temperature_age_s:'s',lease_remaining_s:'s',uptime_s:'s',
 sample_end_ms:'ms'
};
const names=fields.map(k=>k.replaceAll('.','_'));
const telemetry=new Map(), pending=new Map(), busy=new Set();
const crc32=b=>{let c=0xffffffff;for(const x of b){c^=x;for(let i=0;i<8;i++)c=(c>>>1)^((c&1)?0xedb88320:0);}return (c^0xffffffff)>>>0;};
function raw(v){
 if(v?.type==='Buffer'&&Array.isArray(v.data))v=v.data;
 if(!Buffer.isBuffer(v)&&!Array.isArray(v)&&!(v instanceof Uint8Array))return null;
 const b=Buffer.from(v);return b.length===FRAME&&b[0]===1?b:null;
}
export function decodeSnapshot(key,b,now=Date.now()){
 if(!b||b.length!==FRAME||b[0]!==1||b[1]!==0)return;
 const idx=b[2],cnt=b[3],boot=b.readUInt32LE(4),seq=b.readUInt32LE(8);
 if(cnt!==Math.ceil(fields.length/5)||idx>=cnt)return;
 let state=telemetry.get(key);
 if(!state||state.boot!==boot){
   if(state?.retired?.includes(boot))return;
   const retired=state?[...(state.retired??[]),state.boot].slice(-8):[];
   state={boot,seq,parts:new Map(),start:now,complete:false,retired};telemetry.set(key,state);
 }
 else if(state.seq!==seq){
   if(((seq-state.seq)>>>0)>=0x80000000)return;
   state={boot,seq,parts:new Map(),start:now,complete:false,retired:state.retired};telemetry.set(key,state);
 }
 if(state.complete||now-state.start>10000||state.parts.has(idx))return;
 state.parts.set(idx,b);
 if(state.parts.size!==cnt)return;
 const out={zigbee_frame_seq:seq};
 for(let i=0;i<fields.length;i++){
   const k=fields[i],v=state.parts.get(Math.floor(i/5)).readDoubleLE(12+8*(i%5));
   out[names[i]]=Number.isFinite(v)?(booleanKeys.has(k)?Boolean(v):k==='firmware_version'?[(v>>>24)&255,(v>>>16)&255,(v>>>8)&255].join('.'):k==='state'?(v?'ON':'OFF'):k==='shutdown_feedback'?(feedback[v]??'unknown'):v):null;
 }
 if(out.boot_id!==boot||out.schema_version!==1)return;
 state.complete=true;state.parts.clear();return out;
}
function receiveResponse(key,b){
 const txn=b.readUInt32LE(4),p=pending.get(key);
 if(!p||p.txn!==txn||p.op!==b[1])return;
 const idx=b[2],count=b[3],len=b.readUInt16LE(12),crc=b.readUInt32LE(8);
 if(!count||idx>=count||len>MAXCFG||count!==Math.max(1,Math.ceil(len/CHUNK)))return;
 if(p.count===undefined){p.count=count;p.len=len;p.crc=crc;}
 if(p.count!==count||p.len!==len||p.crc!==crc)return;
 p.parts.set(idx,b.subarray(16,16+CHUNK));
 if(p.parts.size!==count)return;
 const data=Buffer.concat(Array.from({length:count},(_,i)=>p.parts.get(i))).subarray(0,len);
 if(crc32(data)!==crc){p.reject(new Error('PanelLog response CRC mismatch'));return;}
 try{p.resolve(JSON.parse(data.toString('utf8')));}catch(err){p.reject(err);}
}
export function encodeRequest(op,txn,text=''){
 const data=Buffer.from(text,'utf8');
 if(data.length>MAXCFG)throw new Error('PanelLog configuration too long');
 const count=Math.max(1,Math.ceil(data.length/CHUNK)),hash=crc32(data);
 return Array.from({length:count},(_,i)=>{
   const b=Buffer.alloc(FRAME);b[0]=1;b[1]=op;b[2]=i;b[3]=count;b.writeUInt32LE(txn,4);b.writeUInt32LE(hash,8);b.writeUInt16LE(data.length,12);
   data.copy(b,16,i*CHUNK,(i+1)*CHUNK);return b;
 });
}
async function request(entity,meta,op,text=''){
 const key=meta.device.ieeeAddr;if(busy.has(key))throw new Error('PanelLog transaction already running');
 busy.add(key);
 const txn=randomBytes(4).readUInt32LE();let timer;
 try{
   ensureCluster(entity.getDevice());
   logger.debug(`Request op=${op} txn=${txn} to ${key}`,NS);
   const promise=new Promise((resolve,reject)=>{
     pending.set(key,{txn,op,resolve,reject,parts:new Map()});
     timer=setTimeout(()=>reject(new Error('PanelLog response timeout; verify revision before retry')),25000);
   });
   // Prevent rejection becoming unhandled while APS writes are still in flight.
   promise.catch(()=>{});
   for(const b of encodeRequest(op,txn,text))await entity.write(CL,{request:b});
   const result=await promise;
   if(result.result&&result.result!=='ESP_OK')throw new Error('PanelLog '+result.result);
   return result;
 }finally{clearTimeout(timer);pending.delete(key);busy.delete(key);}
}
const fz={cluster:CL,type:['attributeReport','readResponse'],convert:(model,msg)=>{
 const key=msg.device.ieeeAddr;
 ensureCluster(msg.device);
 // Herdsman versions may expose numeric keys or an unnamed custom attribute.
 const unnamed=raw(msg.data.undefined);
 const response=raw(msg.data.response??msg.data[2])??(unnamed&&unnamed[1]!==0?unnamed:null);
 const snapshot=raw(msg.data.snapshot??msg.data[0])??(unnamed&&unnamed[1]===0?unnamed:null);
 if(response)receiveResponse(key,response);
 if(msg.type==='attributeReport'&&snapshot){
   const out=decodeSnapshot(key,snapshot);
   logger.debug(`Snapshot seq=${snapshot.readUInt32LE(8)} frame=${snapshot[2]+1}/${snapshot[3]} received=${out?snapshot[3]:telemetry.get(key)?.parts.size??0}`,NS);
   if(out)logger.debug(`Complete snapshot seq=${out.zigbee_frame_seq} voltage=${out.voltage}`,NS);
   return out;
 }
}};
const tz={
 key:[...names,'zigbee_frame_seq','calibration_config','model_config','off_lease_s','disarm','ack_fault'],
 convertGet:async(entity,key,meta)=>{
   if(key==='calibration_config'||key==='model_config'){
     const v=await request(entity,meta,key==='calibration_config'?1:2);
     meta.publish({[key]:JSON.stringify(v)});
   }else await request(entity,meta,6);
 },
 convertSet:async(entity,key,value,meta)=>{
   if(key==='calibration_config'||key==='model_config'){
     const v=typeof value==='string'?JSON.parse(value):value;
     await request(entity,meta,key==='calibration_config'?3:4,JSON.stringify(v));
     const actual=await request(entity,meta,key==='calibration_config'?1:2);
     return {state:{[key]:JSON.stringify(actual)}};
   }
   let cmd;
   if(key==='state'){const st=String(value).toUpperCase();if(st!=='ON'&&st!=='OFF')throw new Error('Only ON/OFF supported');cmd=st==='ON'?'on':'off 120';}
   else if(key==='off_lease_s'){const n=Number(value);if(!Number.isInteger(n)||n<30||n>600)throw new Error('Lease 30–600 s');cmd='off '+n;}
   else if(key==='disarm'&&value==='DISARM')cmd='disarm';
   else if(key==='ack_fault'&&value==='ACK')cmd='ack_fault';
   else throw new Error('Unsupported or read-only property');
   await request(entity,meta,5,cmd);
   // No optimistic state: firmware feedback arrives in complete new snapshot.
   await request(entity,meta,6);
 }
};
const telemetryExposes=fields.map((k,i)=>{
 const name=names[i];
 if(k==='firmware_version')return e.text(k,ea.STATE).withCategory('diagnostic');
 if(k==='state')return e.switch().withDescription('ON=passive module enabled; OFF requires local UART ARM; 120 s lease');
 if(k==='shutdown_feedback')return e.enum(name,ea.STATE_GET,feedback);
 if(booleanKeys.has(k))return e.binary(name,ea.STATE_GET,true,false);
 const x=e.numeric(name,ea.STATE_GET);
 if(units[k])x.withUnit(units[k]);
 if(k.startsWith('raw.')||k.startsWith('valid_seconds.')||k.startsWith('gap_seconds.'))x.withCategory('diagnostic');
 return x;
});
export default {
 zigbeeModel:['PanelLog'],model:'PanelLog',vendor:'PanelLog',description:'PV module DC telemetry and leased disconnect',
 extend:[deviceAddCustomCluster(CL,CLUSTER)],
 onEvent:async(event)=>{if(event.data?.device)ensureCluster(event.data.device);},
 fromZigbee:[fz,{...fz,cluster:String(CLUSTER.ID)}],toZigbee:[tz],ota:true,
 exposes:[...telemetryExposes,
   e.numeric('zigbee_frame_seq',ea.STATE).withCategory('diagnostic'),
   e.text('calibration_config',ea.ALL).withCategory('config'),e.text('model_config',ea.ALL).withCategory('config'),
   e.numeric('off_lease_s',ea.SET).withUnit('s').withValueMin(30).withValueMax(600),
   e.enum('disarm',ea.SET,['DISARM']),e.enum('ack_fault',ea.SET,['ACK'])],
};
