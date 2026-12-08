import assert from 'node:assert/strict';
import fs from 'node:fs';
import {decodeSnapshot,encodeRequest} from '../zigbee2mqtt/panellog.mjs';
const schema=fs.readFileSync(new URL('../main/wire_fields.h',import.meta.url),'utf8');
const fields=[...schema.matchAll(/F\(([^)]+)\)/g)].map(x=>x[1]);
const count=Math.ceil(fields.length/5);
function frames(boot,seq){
 return Array.from({length:count},(_,i)=>{
  const b=Buffer.alloc(56);b[0]=1;b[2]=i;b[3]=count;b.writeUInt32LE(boot,4);b.writeUInt32LE(seq,8);
  for(let j=0;j<5;j++){
   const k=fields[i*5+j];
   const v=k==='schema_version'?1:k==='boot_id'?boot:k==='voltage'?23.34375:k==='module_temperature'?NaN:k==='firmware_version'?0x00020000:k==='state'?1:0;
   b.writeDoubleLE(v,12+j*8);
  }return b;
 });
}
let f=frames(42,1);
for(const b of f.slice(0,-1))assert.equal(decodeSnapshot('x',b,0),undefined);
let decoded=decodeSnapshot('x',f.at(-1),100);
assert.equal(decoded.voltage,23.34375);assert.equal(decoded.state,'ON');assert.equal(decoded.module_temperature,null);assert.equal(decoded.firmware_version,'0.2.0');
assert.equal(decodeSnapshot('x',f[0],110),undefined);
f=frames(42,2);for(const b of f.slice(0,-1))assert.equal(decodeSnapshot('x',b,200),undefined);
f=frames(42,3);for(const b of f.slice(1).reverse())assert.equal(decodeSnapshot('x',b,300),undefined);
assert.equal(decodeSnapshot('x',f[0],310).zigbee_frame_seq,3);assert.equal(decodeSnapshot('x',frames(42,2)[0],320),undefined);
const tx=encodeRequest(3,0x12345678,'123456789');
assert.equal(tx.length,1);assert.equal(tx[0].readUInt32LE(8),0xcbf43926);assert.equal(tx[0].readUInt32LE(4),0x12345678);
const chunks=encodeRequest(4,1,'X'.repeat(81));assert.equal(chunks.length,3);assert.equal(chunks[2][16],88);
assert.throws(()=>encodeRequest(3,1,'a'.repeat(2049)));
console.log('Zigbee converter: snapshot assembly, duplicates, gaps, reordering, NaN and request CRC OK');

// Regression: Zigbee-Herdsman >=10 does not infer a custom attribute name
// from the map key. Also accept legacy numeric and unnamed reports.
const {default: definition}=await import('../zigbee2mqtt/panellog.mjs');
const {Zcl}=await import('zigbee-herdsman');
const clusters={};
for(const add of definition.extend[0].configure)await add({addCustomCluster:(name,cluster)=>{clusters[name]=cluster;}});
const cl=Zcl.Utils.getCluster(0xfc10,undefined,clusters);
for(const [id,name] of ['snapshot','request','response'].entries())
 assert.equal(Zcl.Utils.getClusterAttribute(cl,id).name,name);
assert.equal(Zcl.Utils.getClusterAttribute(cl,1).write,true, 'Herdsman 10.4.0 write permission for request');
assert.notEqual(Zcl.Utils.getClusterAttribute(cl,0).write,true);
assert.notEqual(Zcl.Utils.getClusterAttribute(cl,2).write,true);
const convert=definition.fromZigbee[0].convert;
for(const attr of ['snapshot','0','undefined']){
 const dev={ieeeAddr:'test-'+attr,customClusters:{},addCustomCluster(name,cluster){this.customClusters[name]=cluster;}};
 let out;
 for(const b of frames(99,6))out=convert(null,{device:dev,type:'attributeReport',data:{[attr]:{type:'Buffer',data:[...b]}}});
 assert.equal(out.voltage,23.34375);
 assert.equal(out.zigbee_frame_seq,6);
}
console.log('Herdsman attribute names and actual converter reports: named, numeric, undefined OK');

// A device can retain a generated/old cluster after converter hot reload.
// Exercise the actual convertGet with Herdsman's real write validator.
const stale={name:'panelLog',ID:0xfc10,attributes:{request:{ID:1,type:Zcl.DataType.OCTET_STR}},commands:{},commandsResponse:{}};
const dev={ieeeAddr:'stale-device',customClusters:{panelLog:stale},addCustomCluster(name,cluster){this.customClusters[name]=cluster;}};
assert.throws(()=>Zcl.Utils.processAttributeWrite(stale.attributes.request,Buffer.alloc(56)),/NOT_AUTHORIZED.*undefined \(1\) is not writable/);
const endpoint={getDevice:()=>dev,write:async(name,attrs)=>{
 const cluster=Zcl.Utils.getCluster(name,undefined,dev.customClusters);
 const attr=Zcl.Utils.getClusterAttribute(cluster,'request');
 assert.equal(attr.name,'request');
 assert.equal(attr.write,true);
 const b=Zcl.Utils.processAttributeWrite(attr,attrs.request);
 assert.equal(b[1],6);
 const reply=encodeRequest(6,b.readUInt32LE(4),JSON.stringify({result:'ESP_OK'}))[0];
 convert(null,{device:dev,type:'attributeReport',data:{response:reply}});
}};
await definition.toZigbee[0].convertGet(endpoint,'voltage',{device:dev});
assert.notEqual(dev.customClusters.panelLog,stale);
const {addExternalDefinition,findByDevice}=await import('zigbee-herdsman-converters');
addExternalDefinition({...definition,externalConverterName:'panellog.mjs'});
const announced={...dev,ieeeAddr:'announced',type:'Router',modelID:'PanelLog',customClusters:{panelLog:stale}};
const resolved=await findByDevice(announced);
await resolved.onEvent({type:'deviceAnnounce',data:{device:announced}});
assert.equal(announced.customClusters.panelLog.attributes.request.write,true);
const numeric=resolved.fromZigbee.find(c=>c.cluster==='64528');
assert.ok(numeric);
let out;
for(const b of frames(99,7))out=numeric.convert(null,{device:announced,type:'attributeReport',data:{0:b}});
assert.equal(out.voltage,23.34375);
console.log('Stale cluster replacement and read request/response via real Herdsman write validation OK');
