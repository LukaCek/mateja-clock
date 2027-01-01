#!/usr/bin/env node
// Real Chromium rendering, browser events and DOM. No user browser/profile,
// no real network/clock: all navigations and fetch endpoints intercepted.
import fs from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import {spawn,spawnSync} from 'node:child_process';
import {gunzipSync} from 'node:zlib';
import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';
const root=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'../..');
const sourceRoot=process.env.MATEJA_PORTAL_SOURCE_ROOT||root;
const out=path.resolve(process.argv[2]||'/tmp/mateja-portal-browser');
await fs.mkdir(out,{recursive:true});
const setup=await fs.readFile(path.join(sourceRoot,'src/SetupPortal.cpp'),'utf8');
const scriptSrc=await fs.readFile(path.join(sourceRoot,'include/PortalPage.h'),'utf8');
function literal(src,start,end){const a=src.indexOf(start);assert(a>=0,start);const b=src.indexOf(end,a+start.length);assert(b>=0,end);return src.slice(a+start.length,b);}
const prefix=literal(setup,'constexpr char page[] = R"HTML(',')HTML" MATEJA_CLOCK_VERSION');
const footer=literal(setup,'constexpr char footer[] = R"HTML(',')HTML";');
const html=prefix+'1.1.13</b></div><div>Fotografije na uri<b>12'+footer;
const js=literal(scriptSrc,'R"JS(',')JS"');
// CDP Fetch.fulfillRequest sits after the network's content-decode stage.
const amrAsset=gunzipSync(await fs.readFile(path.join(sourceRoot,'assets/amr_codec.js.gz')));
const csp="default-src 'none'; style-src 'unsafe-inline'; script-src 'self' 'wasm-unsafe-eval'; connect-src 'self'; media-src blob:; img-src blob:; form-action 'self'; frame-ancestors 'none'; base-uri 'none'";
const profile=await fs.mkdtemp(path.join(os.tmpdir(),'mateja-portal-profile-'));
const chrome=spawn(process.env.CHROMIUM||'/usr/bin/chromium',[
 '--headless=new','--remote-debugging-pipe','--no-sandbox','--disable-gpu',
 '--disable-background-networking','--disable-component-update','--disable-sync',
 '--disable-features=OptimizationHints,MediaRouter,AutofillServerCommunication',
 '--no-first-run','--no-default-browser-check','--no-proxy-server',
 '--host-resolver-rules=MAP * ~NOTFOUND','--disable-extensions',
 '--user-data-dir='+profile,'about:blank'
],{stdio:['ignore','ignore','pipe','pipe','pipe']});
let stderr='';chrome.stderr.on('data',v=>stderr+=v.toString());
let id=0,buf='';const calls=new Map(),eventHandlers=[];
function cdp(method,params={},sessionId){
 const request={id:++id,method,params,...(sessionId?{sessionId}:{})};
 return new Promise((resolve,reject)=>{
  const timer=setTimeout(()=>{calls.delete(request.id);reject(Error('CDP timeout '+method));},20000);
  calls.set(request.id,{resolve,reject,timer});
  chrome.stdio[3].write(JSON.stringify(request)+'\0');
 });
}
chrome.stdio[4].on('data',data=>{
 buf+=data.toString();let i;
 while((i=buf.indexOf('\0'))>=0){
  const payload=buf.slice(0,i);buf=buf.slice(i+1);if(!payload)continue;
  const msg=JSON.parse(payload);
  if(msg.id&&calls.has(msg.id)){
   const pending=calls.get(msg.id);calls.delete(msg.id);clearTimeout(pending.timer);
   if(msg.error)pending.reject(Error(JSON.stringify(msg.error)));else pending.resolve(msg.result);
  }else if(msg.method)for(const handler of eventHandlers)handler(msg);
 }
});
const wait=ms=>new Promise(r=>setTimeout(r,ms));
let checks=0,actions=0,errors=[],captures=0,trace=[],outside=0,blockedClicks=0;
function check(v,label,context={}){
 checks++;if(v)return true;
 errors.push({label,...context});console.error('FAIL',label,JSON.stringify(context));return false;
}
class Fixture{
 constructor(){
  this.batteryMv=3800;this.batteryPercent=60;this.token='fixture-session';this.items=[['Testno omrežje (lokalno)',false],['WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW',true]];
  this.result=0;this.connected=0;this.before=0;
  this.savedRepo='fixture/clock';this.date='2024-01-11';this.server='https://ntfy.example.invalid';
  this.url='https://photos.example.invalid';this.album='fixture-album-0';this.photoKey='';
  this.otaStaged='';this.otaAuto=false;this.resultSettings='';this.albums=null;this.busy=false;this.pendingWifi=null;
  this.pendingService=null;this.mediaReady=false;this.mediaKind='';this.rawUploads=0;this.faults=[];this.requests=[];this.cancelled=false;this.remaining=600;this.extended=false;this.mediaAllowed=true;this.mediaResult='';this.mediaTicks=0;this.queue=[];this.queueStage=false;this.localReady=0;this.manualGallery=false;this.originals=0;this.rejectOriginalAt=0;this.localBackground=true;this.localSlot=-1;this.localNeedsFrame=false;this.remoteAllowed=true;this.soundRows=[['default','','Privzeto'],['morning_dew','1.0.0','Jutranja rosa']];this.soundPage=0;this.soundScanning=false;this.soundSlug='';this.selectedId='default';this.selectedVersion='';this.deletedSounds=[];this.soundDeleteDeny=false;this.anniversaryPreviewQueued=false;this.deletedPhotos=[];this.deleteDeny=false;this.deleteFull=false;
 }
 fail(path,mode,method='POST',delay=250){this.faults.push({path,mode,method,delay});}
 wifiPayload(){return {token:this.token,result:this.result,items:this.items,connected:this.connected,before:this.before};}
 progressPayload(){
  let processing=this.mediaTicks>0;
  if(processing&&!--this.mediaTicks){this.busy=false;this.mediaResult=this.mediaKind==='wav'?'Melodija je shranjena.':'Vsi spomini so dodani v album.';this.queue=this.queue.map(r=>[r[0],'V albumu',r[2],1,false]);processing=false;}
  return {batteryMv:this.batteryMv,batteryPercent:this.batteryPercent,token:this.token,remaining:this.remaining,canExtend:this.remaining>0&&this.remaining<1800&&!this.busy,finishing:false,busy:this.mediaReady||processing,
   kind:this.mediaKind,result:this.mediaResult,localSlot:this.localSlot,localNeedsFrame:this.localNeedsFrame,online:true,stage:this.mediaReady?'ready':processing?'upload':'',bytes:64,received:64,sent:processing?32:64};
 }
 settingsPayload(){
  return {batteryMv:this.batteryMv,batteryPercent:this.batteryPercent,token:this.token,busy:this.busy,result:this.resultSettings,version:'1.1.9',
   revision:'fixture-abcdef1234567890',repo:this.savedRepo,ota:'idle',otaAllowed:true,otaAuto:this.otaAuto,otaStaged:this.otaStaged,
   available:'1.1.10',otaError:'',online:true,sd:true,capacity:8000,free:4000,ram:50,resetReason:6,
   time:'Veljaven · RTC',rtc:'Veljaven',name:'Zelo dolg naslov testnega albuma · '+('Spomini leta 2026 '.repeat(5)),
   sync:'Miruje',url:this.url,album:this.album,date:this.date,server:this.server,
   topics:true,bearer:true,custom:false,previous:'OK',notifyError:false,
   queueValid:true,queueCount:this.queue.filter(r=>r[4]).length,queueBytes:this.queue.filter(r=>r[4]).reduce((n,r)=>n+r[2],0),queue:this.queue,localUpload:this.mediaAllowed,localBackground:this.localBackground,localRetryAllowed:!this.localBackground&&this.mediaAllowed&&!this.busy&&!this.otaStaged,localLastDetail:this.localBackground?'':'Zapis prenosa se ne ujema',localReady:this.localReady,localPrepared:this.localReady,localIncomplete:0,localDamaged:0,photoUpload:this.mediaAllowed&&this.remoteAllowed,wavUpload:this.mediaAllowed,mediaBlock:this.mediaAllowed?'':'Prenos ni na voljo 15 minut pred budilko ali med zvonjenjem.',mediaReady:this.mediaReady,alarm:{hour:10,minute:50,days:127,snooze:10,enabled:true,volume:57},brightness:180,
   anniversaryPreview:this.mediaAllowed&&!this.busy&&!this.otaStaged,anniversaryPreviewQueued:this.anniversaryPreviewQueued,soundDelete:this.mediaAllowed&&!this.busy&&!this.otaStaged,selectedId:this.selectedId,selectedVersion:this.selectedVersion,sounds:this.soundRows.slice(this.soundPage*12,this.soundPage*12+12),soundsPage:this.soundPage,soundsMore:this.soundRows.length>(this.soundPage+1)*12,soundsLimited:this.soundScanning,soundsScanning:this.soundScanning,
   ...(this.albums?{albums:this.albums}:{})};
 }
 applyWifi(op,p){
  const name=p.get('ssid');
  if(op==='add'){this.items.push([name,p.get('hidden')==='1']);this.result=7;}
  if(op==='edit'){let i=this.items.findIndex(r=>r[0]===name);if(i>=0)this.items[i][1]=p.get('hidden')==='1';this.result=7;}
  if(op==='delete'){const i=this.items.findIndex(r=>r[0]===name);if(i>=0){this.items.splice(i,1);if(this.connected===i)this.connected=-1;else if(this.connected>i)this.connected--;if(this.before===i)this.before=-1;else if(this.before>i)this.before--;}this.result=8;}
 }
 mutateSettings(op,p){
  this.resultSettings='Nastavitve so shranjene.';
  if(op==='mediaBegin'){this.mediaReady=true;this.mediaKind=p.get('kind');this.soundSlug=p.get('slug')||'';if(this.mediaKind==='localFrame')this.localSlot=Number(p.get('slot'));this.queueStage=p.get('queue')==='yes';this.busy=true;this.resultSettings='Pripravljeno za prenos.';this.mediaResult=this.resultSettings;}
  if(op==='anniversaryPreview'||op==='anniversaryPreviewCancel'){if(op==='anniversaryPreviewCancel'&&p.get('confirm')==='yes'){this.anniversaryPreviewQueued=false;this.resultSettings='Predogled je preklican.';}else if(this.mediaAllowed&&!this.busy&&!this.otaStaged&&p.get('confirm')==='yes'){this.anniversaryPreviewQueued=true;this.resultSettings='Predogled je pripravljen.';}else this.resultSettings='Predogled trenutno ni na voljo.';}
  if(op==='soundsPage')this.soundPage=Number(p.get('page'));
  if(op==='soundSelect'){this.selectedId=p.get('id');this.selectedVersion=p.get('version');}
  if(op==='soundDelete'){const id=p.get('id'),version=p.get('version'),i=this.soundRows.findIndex(r=>r[0]===id&&r[1]===version);if(this.soundDeleteDeny||!this.mediaAllowed||this.busy||this.otaStaged||p.get('confirm')!=='yes'||version!=='1.0.0'||!/^own_[a-z0-9_]{1,18}_[0-9a-f]{8}$/.test(id)||i<0)this.resultSettings='Melodije ni mogoče izbrisati.';else{this.soundRows.splice(i,1);this.deletedSounds.push(id);this.resultSettings='Melodija je izbrisana.';if(id===this.selectedId&&version===this.selectedVersion){this.selectedId='default';this.selectedVersion='';this.soundPage=0;this.resultSettings='Melodija je izbrisana. Budilka uporablja privzeto melodijo.';}else this.soundPage=Math.min(this.soundPage,Math.floor((this.soundRows.length-1)/12));}}
  if(op==='localRetry'&&p.get('confirm')==='yes'&&!this.localBackground&&this.mediaAllowed&&!this.busy&&!this.otaStaged){this.localBackground=true;this.resultSettings='Prenos bo po zaprtju seje ponovno varno preveril album.';}
  if(op==='queueRun'){this.mediaKind='photo';this.mediaTicks=3;this.busy=true;this.mediaResult='Nalagam spomine …';}
  if(op==='queueDrop')this.queue=this.queue.filter(r=>r[0]!==Number(p.get('slot')));
  if(op==='ota')this.savedRepo=p.get('repo');
  if(op==='otaAuto'&&p.get('confirm')==='yes'&&['0','1'].includes(p.get('enabled'))&&!this.otaStaged)this.otaAuto=p.get('enabled')==='1';
  if(op==='otaCheck')this.otaStaged='check';
  if(op==='otaInstall')this.otaStaged='install';
  if(op==='otaCancel')this.otaStaged='';
  if(op==='date')this.date=p.get('date');
  if(op==='albums'){
   const pg=Number(p.get('page'));this.albums={page:pg,more:pg<2,rows:[['fixture-album-'+pg,'Testni album s posebno dolgim naslovom '+('W'.repeat(85)),3],['fixture-second-'+pg,'Čudovito jutro 🌿',-1]]};
   this.resultSettings='Albumi so prebrani.';
  }
  if(op==='probe')this.resultSettings='Povezava je preverjena.';
  if(op==='photos'){this.url=p.get('url');this.album=p.get('album');}
  if(op==='ntfy')this.server=p.get('url');
  if(op==='ntfyTest')this.resultSettings='Branje je preverjeno.';
  if(op==='cancel'){this.busy=false;this.pendingService=null;this.cancelled=true;this.resultSettings='Preklicano.';}
 }
}
let fixture=new Fixture(),session,dialogAccept=true;
const host='http://mateja-fixture.invalid';
const route=async ({params,sessionId})=>{
 const r=params.request;let pathname;
 try{pathname=new URL(r.url).pathname;}catch{pathname='';}
 const origin=r.url.startsWith(host+'/');
 if(!origin){outside++;await cdp('Fetch.failRequest',{requestId:params.requestId,errorReason:'BlockedByClient'},sessionId).catch(()=>{});return;}
 const method=r.method, p=new URLSearchParams(r.postData||'');
 const f=fixture;
 if(pathname==='/wifi'||pathname==='/settings'||pathname==='/media'||pathname==='/close'||pathname==='/progress'||pathname==='/extend'||pathname==='/gallery'||pathname==='/delete-photo'||pathname==='/thumb'||pathname==='/sound-preview')
  f.requests.push({path:pathname,method,op:p.get('op'),params:Object.fromEntries(p),headers:r.headers});
 const faultIndex=f.faults.findIndex(v=>v.path===pathname&&v.method===method);
 const fault=faultIndex>=0?f.faults.splice(faultIndex,1)[0]:null;
 if(fault?.mode==='slow') await wait(fault.delay);
 if(fault?.mode==='hang'){return;}
 if(fault?.mode==='fail'){await cdp('Fetch.failRequest',{requestId:params.requestId,errorReason:'Failed'},sessionId).catch(()=>{});return;}
 let body='',mime='application/json',status=200;
 if(fault?.mode==='http500'){status=500;body='{}';}
 else if(fault?.mode==='malformed'){body='{broken';}
 else if(pathname==='/'){body=html;mime='text/html; charset=utf-8';}
 else if(pathname==='/app.js'){body=js;mime='text/javascript; charset=utf-8';}
 else if(pathname==='/amr-codec.js'){body=amrAsset;mime='text/javascript; charset=utf-8';}
 else if(pathname==='/favicon.ico'){status=204;mime='image/x-icon';}
 else if(pathname==='/wifi'){
  if(method==='POST'){
   const op=p.get('op');
   if(op==='add'&&!p.get('ssid'))f.result=1;
   else if(op==='add'&&f.items.some(r=>r[0]===p.get('ssid')))f.result=2;
   else if(op==='add'&&f.items.length>=10)f.result=3;
   else if(op==='delete')f.applyWifi(op,p);
   else{f.pendingWifi=[op,new URLSearchParams(p)];f.result=4;}
  }else if(f.pendingWifi){const [op,q]=f.pendingWifi;f.pendingWifi=null;f.applyWifi(op,q);}
  body=JSON.stringify(f.wifiPayload());
 }else if(pathname==='/settings'){
  if(method==='POST'){
   const op=p.get('op');
   if(op==='probe'&&f.delayProbe){f.busy=true;f.pendingService=[op,new URLSearchParams(p)];f.delayProbe=false;f.resultSettings='Preverjam povezavo …';}
   else f.mutateSettings(op,p);
   if(fault?.mode==='lost'){await cdp('Fetch.failRequest',{requestId:params.requestId,errorReason:'Failed'},sessionId).catch(()=>{});return;}
  }else if(f.pendingService){const [op,q]=f.pendingService;f.pendingService=null;f.busy=false;f.mutateSettings(op,q);}
  body=JSON.stringify(f.settingsPayload());
 }else if(pathname==='/gallery'){const pg=Number(p.get('page')),section=p.get('section')||'all';let rows=[],more=false;
  if(section==='prepared'){if(f.manualGallery){rows=pg===0?[['L-00-aaaaaaaaaaaaaaaaaaaaaaaa','local','Shranjeno na uri'],['L-01-bbbbbbbbbbbbbbbbbbbbbbbb','local','V albumu']]:[['L-02-cccccccccccccccccccccccc','local','Shranjeno na uri']];more=pg===0;}else rows=Array.from({length:f.localReady},(_,i)=>['L-'+String(i).padStart(2,'0')+'-aaaaaaaaaaaaaaaaaaaaaaaa','local','Shranjeno na uri']);}
  else{rows=pg===0?[['L-03-dddddddddddddddddddddddd','local','Shranjeno na uri'],['11111111-1111-1111-1111-111111111111','immich','V albumu']]:[['22222222-2222-2222-2222-222222222222','immich','V albumu']];more=pg===0;}
  rows=rows.filter(r=>!f.deletedPhotos.includes(r[0]));body=JSON.stringify({page:pg,section,more,rows});}
 else if(pathname==='/sound-preview'){if(f.mediaAllowed&&r.headers['X-Session']===f.token&&f.soundRows.some(row=>row[0]===p.get('id')&&row[1]===p.get('version'))){mime='audio/wav';body=Buffer.alloc(44+22050);body.write('RIFF',0);body.writeUInt32LE(body.length-8,4);body.write('WAVEfmt ',8);body.writeUInt32LE(16,16);body.writeUInt16LE(1,20);body.writeUInt16LE(1,22);body.writeUInt32LE(22050,24);body.writeUInt32LE(44100,28);body.writeUInt16LE(2,32);body.writeUInt16LE(16,34);body.write('data',36);body.writeUInt32LE(body.length-44,40);}else{status=400;body='{}';}}
 else if(pathname==='/delete-photo'){const id=p.get('id');if(method!=='POST'||r.headers['X-Session']!==f.token||p.get('confirm')!=='yes'||f.deleteDeny||f.deleteFull){body=JSON.stringify({ok:false,full:f.deleteFull});}else{f.deletedPhotos.push(id);if(fault?.mode==='lost'){await cdp('Fetch.failRequest',{requestId:params.requestId,errorReason:'Failed'},sessionId).catch(()=>{});return;}body=JSON.stringify({ok:true,pending:id.startsWith('L-01')||!id.startsWith('L-')});}}
 else if(pathname==='/thumb'){mime='image/jpeg';body=Buffer.from('/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAYEBQYFBAYGBQYHBwYIChAKCgkJChQODwwQFxQYGBcUFhYaHSUfGhsjHBYWICwgIyYnKSopGR8tMC0oMCUoKSj/2wBDAQcHBwoIChMKChMoGhYaKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCj/wAARCAAMABADASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwDKooor6s80/9k=','base64');}
 else if(pathname==='/progress'){body=JSON.stringify(f.progressPayload());}
 else if(pathname==='/extend'){
  if(method!=='POST'||r.headers['X-Session']!==f.token){status=400;body='{}';}
  else {if(f.remaining>0&&f.remaining<1800&&!f.busy){f.remaining+=600;f.extended=true;}body=JSON.stringify(f.progressPayload());}
 }else if(pathname==='/media'){
  if(method!=='POST'||!f.mediaReady||r.headers['X-Session']!==f.token){status=400;body='{}';}
  else {f.rawUploads++;if(!f.extended&&f.remaining>0&&f.remaining<=60){f.remaining+=600;f.extended=true;}f.mediaReady=false;f.busy=false;f.resultSettings=f.mediaKind==='wav'?'Melodija je shranjena.':f.queueStage?'Spomin je varno v čakalni vrsti na uri.':'Spomin je dodan v album.';
   if(f.mediaKind==='wav'){const id='own_'+f.soundSlug+'_01234567';let label=f.soundSlug;if(label.startsWith('__u')){label=label.slice(3).replace(/0([0789])|([789])/g,(_,literal,accent)=>literal??{'7':'č','8':'š','9':'ž'}[accent]);}label=label.replaceAll('_',' ');label=label[0].toUpperCase()+label.slice(1);f.soundRows.splice(1,0,[id,'1.0.0',label]);f.soundPage=0;}
   if(f.queueStage)f.queue.push([f.queue.length,'Čaka',64,0,true]);
   if(f.mediaKind==='localOriginal'){if(++f.originals===f.rejectOriginalAt){f.localSlot=-1;f.localNeedsFrame=false;f.resultSettings='Izvirnik ni veljavna slika JPG ali PNG.';}else{f.localSlot=f.localReady;f.localNeedsFrame=true;f.resultSettings='Izvirnik je na uri. Čakam pomanjšano sliko.';}}
   if(f.mediaKind==='localFrame'){f.localNeedsFrame=false;f.localReady++;f.resultSettings='Spomin je shranjen na uri. Internet ni potreben.';}
   if(fault?.mode==='lost'){f.mediaResult=f.resultSettings;await cdp('Fetch.failRequest',{requestId:params.requestId,errorReason:'Failed'},sessionId).catch(()=>{});return;}
   f.mediaResult=f.resultSettings;body=JSON.stringify(f.progressPayload());}
 }else if(pathname==='/close'){body='<meta charset=utf-8><title>Mateja Clock</title>Seja je zaprta.';mime='text/html; charset=utf-8';}
 else{status=404;body='{}';}
 await cdp('Fetch.fulfillRequest',{requestId:params.requestId,responseCode:status,
  responseHeaders:[{name:'Content-Type',value:mime},{name:'Content-Length',value:String(Buffer.byteLength(body))},{name:'Cache-Control',value:'no-store'},{name:'Content-Security-Policy',value:csp},...(pathname==='/amr-codec.js'?[{name:'X-Content-Type-Options',value:'nosniff'}]:[])],
  body:Buffer.from(body).toString('base64')},sessionId).catch(()=>{});
};
eventHandlers.push(msg=>{
 if(msg.method==='Fetch.requestPaused')route(msg).catch(e=>{errors.push({label:'fixture_route',message:e.message});});
 if(msg.method==='Page.javascriptDialogOpening')cdp('Page.handleJavaScriptDialog',{accept:dialogAccept},msg.sessionId).catch(()=>{});
 if(msg.method==='Runtime.exceptionThrown'){
  errors.push({label:'runtime_exception',message:msg.params.exceptionDetails.text,description:msg.params.exceptionDetails.exception?.description});
 }
});
async function evalPage(expression,{awaitPromise=true}={}){
 const r=await cdp('Runtime.evaluate',{expression,returnByValue:true,awaitPromise},session);
 if(r.exceptionDetails)throw Error(r.exceptionDetails.exception?.description||r.exceptionDetails.text);
 return r.result.value;
}
async function until(s,ms=5000){
 const t=Date.now();
 while(Date.now()-t<ms){if(await evalPage(s))return true;await wait(30);}
 return false;
}
async function shot(name){
 const r=await cdp('Page.captureScreenshot',{format:'png',captureBeyondViewport:false},session);
 await fs.writeFile(path.join(out,name+'.png'),Buffer.from(r.data,'base64'));captures++;
}
async function load(width,height,seed=0){
 fixture=new Fixture();dialogAccept=true;
 if(session)await cdp('Target.detachFromTarget',{sessionId:session}).catch(()=>{});
 const target=await cdp('Target.createTarget',{url:'about:blank'});
 session=(await cdp('Target.attachToTarget',{targetId:target.targetId,flatten:true})).sessionId;
 await cdp('Page.enable',{},session);await cdp('Runtime.enable',{},session);
 await cdp('Fetch.enable',{patterns:[{urlPattern:'*'}]},session);
 await cdp('Emulation.setDeviceMetricsOverride',{width,height,deviceScaleFactor:1,mobile:width<600},session);
 await cdp('Page.navigate',{url:host+'/'},session);
 check(await until("document.getElementById('repo')?.value==='fixture/clock'"),'initial_load',{width,seed});await until("galleryRequested&&!galleryLoading&&!!document.getElementById('galleryInfo').textContent");
 return target.targetId;
}
async function openSection(index){
 await evalPage(`(()=>{const ds=[...document.querySelectorAll('main section:not(.memory) details')];ds.forEach((v,i)=>v.open=i===${index+2});ds[${index+2}].parentElement.scrollIntoView({block:'start'});return true})()`);
}
async function setValue(el,value){await evalPage(`(()=>{const e=document.getElementById(${JSON.stringify(el)});e.value=${JSON.stringify(value)};e.dispatchEvent(new Event('input',{bubbles:true}));e.dispatchEvent(new Event('change',{bubbles:true}));return true})()`);}
async function click(selector,label=selector){
 const rect=await evalPage(`(()=>{let e=document.querySelector(${JSON.stringify(selector)});if(!e||e.disabled||!e.getClientRects().length)return null;e.scrollIntoView({block:'center',inline:'nearest'});let r=e.getBoundingClientRect();let x=r.left+r.width/2,y=r.top+r.height/2;let hit=document.elementFromPoint(x,y);return{x,y,hit:!!hit&&(hit===e||e.contains(hit)),blocker:hit?.id||hit?.tagName};})()`);
 if(!rect)return false;
 actions++;trace.push({action:label,x:rect.x,y:rect.y,hit:rect.hit});
 if(!rect.hit){blockedClicks++;return false;}
 await cdp('Input.dispatchMouseEvent',{type:'mousePressed',x:rect.x,y:rect.y,button:'left',clickCount:1},session);
 await cdp('Input.dispatchMouseEvent',{type:'mouseReleased',x:rect.x,y:rect.y,button:'left',clickCount:1},session);
 await wait(35);return true;
}
async function geometry(width,section){
 const g=await evalPage(`(()=>({width:innerWidth,scroll:document.documentElement.scrollWidth,
  offenders:[...document.querySelectorAll('main input,main button,main select,main textarea,main section,main div')].filter(e=>e.getClientRects().length).map(e=>({id:e.id||e.tagName,r:e.getBoundingClientRect()})).filter(x=>x.r.left<-.5||x.r.right>innerWidth+.5).map(x=>x.id)}))()`);
 check(g.scroll<=width&&g.offenders.length===0,'responsive_overflow',{width,section,...g});
}
const visible=id=>evalPage(`(()=>{let e=document.getElementById(${JSON.stringify(id)});return Boolean(e&&e.getClientRects().length&&getComputedStyle(e).display!=='none')})()`);
function lastPost(){return fixture.requests.filter(r=>r.method==='POST').at(-1);}
async function specific(width,height){
 const target=await load(width,height);
 await geometry(width,'initial');await shot(`width-${width}-initial`);
 check(await until("document.getElementById('batteryStatus').textContent.includes('~60 % · 3,800 V')"),'battery_live_initial',{width});
 if(width===390){
  for(const [mv,p,label] of [[3300,0,'~0 % · 3,300 V'],[4200,100,'~100 % · 4,200 V'],[0,-1,'meritev ni na voljo'],[undefined,undefined,'meritev ni na voljo'],[4350,100,'meritev ni na voljo'],[3800,60,'~60 % · 3,800 V']]){
   fixture.batteryMv=mv;fixture.batteryPercent=p;
   await evalPage('progress()');
   check(await until(`document.getElementById('batteryStatus').textContent.includes(${JSON.stringify(label)})`),'battery_progress_validity',{mv,p,label});
  }
  await evalPage('batteryReadAt=Date.now()-21000;sessionDisplay()');
  check(await until("document.getElementById('batteryStatus').textContent.includes('meritev ni na voljo')"),'battery_stale_browser');
  await evalPage('progress()');check(await until("document.getElementById('batteryStatus').textContent.includes('~60 %')"),'battery_progress_recovered');
 }

 if(width===390){
  await evalPage("document.getElementById('alarmEnabled').closest('section').scrollIntoView()");
  await geometry(width,'alarm');await shot('width-390-alarm-settings');
  await evalPage("document.getElementById('melodyName').closest('details').open=true;document.getElementById('melodyName').closest('section').scrollIntoView()");
  await geometry(width,'melody');await shot('width-390-melody-settings');
 }

 check(await evalPage("document.getElementById('networks').textContent.includes('Testno omrežje')"),'wifi_label_visible',{width});
 await openSection(1);await shot(`width-${width}-wifi`);
 await openSection(2);
 check(!await visible('choices'),'hidden_album_initial',{width});
 await geometry(width,'photos');await shot(`width-${width}-photos-initial`);
 await click('#albums');
 check(await until("document.getElementById('choices')?.options.length>=3"),'album_fetch',{width});
 check(await evalPage("document.getElementById('choices').options[1].textContent.includes('Testni album')"),'album_label_visible',{width});
 await geometry(width,'album_results');await shot(`width-${width}-photos-albums`);
 await click('#next');check(await until("!document.getElementById('prev').hidden"),'album_next',{width});
 await click('#prev');check(await until("document.getElementById('prev').hidden"),'album_prev',{width});
 await openSection(3);await geometry(width,'ntfy');await shot(`width-${width}-ntfy`);
 check(!await visible('tokenLabel')&&!await visible('pemLabel'),'hidden_auth_ca_initial',{width});
 await setValue('auth','replace');await setValue('ca','custom');
 check(await visible('tokenLabel')&&await visible('pemLabel'),'auth_ca_visible',{width});
 await geometry(width,'ntfy_custom');await shot(`width-${width}-ntfy-custom`);
 await setValue('bearer','fixture-hidden-secret');await setValue('pem','fake\ncert');await setValue('auth','keep');await setValue('ca','keep');
 await click('#ntfyTest');check(lastPost()?.op==='ntfyTest'&&lastPost().params.token===''&&lastPost().params.pem==='','hidden_credentials_not_sent',{width});
 check(!await evalPage("Boolean(document.getElementById('date')||document.getElementById('saveDate'))"),'anniversary_edit_removed',{width});
 let before=fixture.requests.filter(r=>r.method==='POST').length;
 await openSection(4);await geometry(width,'ota');await shot(`width-${width}-ota`);
 await setValue('repo','fixture/new');before=fixture.requests.filter(r=>r.method==='POST').length;await click('#otaInstall');check(fixture.requests.filter(r=>r.method==='POST').length===before,'unsaved_repo_no_install',{width});
 await click('#saveRepo');check(lastPost()?.op==='ota','ota_repo_save',{width});
 check(await until("document.getElementById('otaAutoStatus').textContent.includes('izklopljene')"),'auto_default_off',{width});
 dialogAccept=false;await click('#otaAutoToggle');check(!fixture.otaAuto,'auto_optin_cancel',{width});dialogAccept=true;
 await click('#otaAutoToggle');check(await until("document.getElementById('otaAutoStatus').textContent.includes('vklopljene')"),'auto_optin_enabled',{width});
 await click('#otaAutoToggle');check(await until("document.getElementById('otaAutoStatus').textContent.includes('izklopljene')"),'auto_optout_enabled',{width});
 await click('#otaInstall');check(await until("!document.getElementById('otaCancel').hidden"),'ota_stage',{width});
 await shot(`width-${width}-ota-staged`);await click('#otaCancel');check(await until("document.getElementById('otaCancel').hidden"),'ota_cancel',{width});
 await openSection(0);check(await evalPage("document.getElementById('metrics').textContent.includes('Razlog zadnjega zagona: 6')"),'numeric_reset_reason_visible',{width});await geometry(width,'status');await shot(`width-${width}-status`);
 await openSection(1);await click('#add');check(await visible('edit'),'wifi_add_visible',{width});
 await setValue('ssid','Fixture Wi-Fi '+width);await setValue('password','fakepassword');
 await geometry(width,'wifi_edit');await shot(`width-${width}-wifi-edit`);
 await click('#edit button:not([type=button])');check(await until("document.getElementById('result').textContent.includes('shranjeno')",4000),'wifi_add_poll',{width});
 check(lastPost()?.op==='add'&&lastPost().params.password==='fakepassword','wifi_add_payload',{width});
 check(await evalPage("document.getElementById('password').value===''"),'wifi_password_cleared',{width});
 check(await until("document.querySelector('#networks div:last-child button:first-of-type')&&!document.querySelector('#networks div:last-child button:first-of-type').disabled"),'wifi_edit_controls_ready',{width});
 check(await click('#networks div:last-child button:first-of-type'),'wifi_edit_clicked',{width});check(await visible('edit'),'wifi_edit_existing',{width});
 check(await evalPage("document.getElementById('ssid').readOnly&&document.getElementById('mode').value==='keep'"),'wifi_edit_keeps_identity',{width});
 await click('#cancel');check(!await visible('edit'),'wifi_cancel_edit',{width});
 await cdp('Target.closeTarget',{targetId:target});session=null;
}
const syntheticWavJS=`function makeTestWav(rate,channels,seconds){const n=Math.round(rate*seconds),ab=new ArrayBuffer(44+n*channels*2),v=new DataView(ab);v.setUint32(0,0x52494646);v.setUint32(4,ab.byteLength-8,true);v.setUint32(8,0x57415645);v.setUint32(12,0x666d7420);v.setUint32(16,16,true);v.setUint16(20,1,true);v.setUint16(22,channels,true);v.setUint32(24,rate,true);v.setUint32(28,rate*channels*2,true);v.setUint16(32,channels*2,true);v.setUint16(34,16,true);v.setUint32(36,0x64617461);v.setUint32(40,n*channels*2,true);for(let i=0;i<n;i++)for(let ch=0;ch<channels;ch++)v.setInt16(44+2*(i*channels+ch),Math.round(32767*Math.sin(2*Math.PI*440*i/rate)*(ch?.1:.2)),true);return new File([ab],'synthetic.wav',{type:'audio/wav'});}`;
async function savedAudioPreviewCase(){const target=await load(390,844,108);
 await until("remaining>0");await evalPage("document.getElementById('alarmSound').closest('details').open=true");
 await evalPage("(()=>{const a=document.getElementById('savedPreview');window.savedPlayCalls=0;const actual=a.play.bind(a);a.play=()=>{savedPlayCalls++;return actual()}})()");
 await setValue('alarmSound','morning_dew|1.0.0');
 check(await until("!document.getElementById('savedPreview').hidden&&document.getElementById('savedPreview').src.startsWith('blob:')&&document.getElementById('savedPreview').readyState>=1",10000),'stored_melody_preview_playable');
 check(await evalPage("savedPlayCalls===1"),'stored_melody_preview_attempts_autoplay');
 check(fixture.requests.some(r=>r.path==='/sound-preview'&&r.params.id==='morning_dew'&&r.params.version==='1.0.0'&&r.headers['X-Session']===fixture.token),'stored_preview_exact_identity');
 check(!fixture.requests.some(r=>r.op==='soundSelect'),'stored_preview_does_not_save');
 await evalPage("(()=>{const a=document.getElementById('savedPreview');a.play=()=>{savedPlayCalls++;return Promise.reject(new DOMException('blocked','NotAllowedError'))}})()");await setValue('alarmSound','default|');
 check(await until("savedPlayCalls===2&&!document.getElementById('savedPreview').hidden&&document.getElementById('savedPreview').controls"),'stored_preview_blocked_autoplay_manual_player');
 await click('#soundSave');check(fixture.requests.some(r=>r.op==='soundSelect'&&r.params.id==='default'&&r.params.version===''),'stored_melody_explicit_save');
 fixture.mediaAllowed=false;await setValue('alarmSound','morning_dew|1.0.0');check(await until("document.getElementById('savedPreview').hidden&&document.getElementById('savedPreviewStatus').textContent.includes('ni na voljo')"),'stored_preview_alarm_block');
 fixture.mediaAllowed=true;fixture.fail('/sound-preview','slow','POST',300);await setValue('alarmSound','default|');await setValue('alarmSound','morning_dew|1.0.0');check(await until("savedPlayCalls===3&&!document.getElementById('savedPreview').hidden"),'stored_preview_latest_selection_wins');await wait(400);check(await evalPage("savedPlayCalls===3&&document.getElementById('alarmSound').value==='morning_dew|1.0.0'"),'stored_preview_stale_request_aborted');
 await evalPage("sessionEnd=Date.now()-1;sessionDisplay()");check(await until("document.getElementById('savedPreview').hidden&&document.getElementById('savedPreview').paused"),'stored_preview_stop_on_expiry');
 await cdp('Target.closeTarget',{targetId:target});session=null;
}
async function audioConversionCase(){const target=await load(390,844,106);await evalPage(syntheticWavJS);
 const result=await evalPage(`(async()=>{const a=makeTestWav(48000,2,.25),b=await convertAlarmWav(a),d=new DataView(await b.arrayBuffer());let peak=0;for(let i=44;i<d.byteLength;i+=2)peak=Math.max(peak,Math.abs(d.getInt16(i,true)));let data='';for(const x of new Uint8Array(d.buffer))data+=String.fromCharCode(x);return {valid:await canonicalAlarmWav(b),rate:d.getUint32(24,true),channels:d.getUint16(22,true),bits:d.getUint16(34,true),frames:(d.byteLength-44)/2,peak,base64:btoa(data)}})()`);
 check(result.valid&&result.rate===22050&&result.channels===1&&result.bits===16&&Math.abs(result.frames-5513)<=1&&result.peak>4000&&result.peak<5200,'actual_browser_stereo_resample_and_no_gain');
 await fs.writeFile(path.join(out,'converted-synthetic.wav'),Buffer.from(result.base64,'base64'));
 check(await evalPage(`(async()=>{const x=makeTestWav(22050,1,.25);return (await convertAlarmWav(x))===x})()`),'canonical_wav_preserved_exactly');
 check(await evalPage(`(async()=>{try{await convertAlarmWav(makeTestWav(8000,1,48));return false}catch(e){return e.message.includes('predolga')}})()`),'audio_duration_limit');
 check(await evalPage(`(async()=>{try{await convertAlarmWav(new Blob([new Uint8Array(8*1024*1024+1)]));return false}catch(e){return e.message.includes('8 MiB')}})()`),'audio_input_size_limit');
 check(await evalPage(`(async()=>{try{await convertAlarmWav(new Blob([new Uint8Array(200)]));return false}catch(e){return !!e.message}})()`),'malformed_audio_rejected');
 // The fixture uses only locally generated isolated test tones (no music).
 const codecOutcomes=[];let amrRaw;
 for(const [ext,codec,mime,rate,channels] of [['mp3','libmp3lame','audio/mpeg',44100,2],['ogg','libvorbis','audio/ogg',44100,2],['m4a','aac','audio/mp4',44100,2],['aac','aac','audio/aac',44100,2],['opus','libopus','audio/ogg',48000,1],['flac','flac','audio/flac',44100,2],['webm','libopus','audio/webm',48000,1],['amr','libopencore_amrnb','audio/amr',8000,1],['3gp','libopencore_amrnb','audio/3gpp',8000,1]]){
  const targetFile=path.join(out,'synthetic-audio.'+ext);const made=spawnSync('ffmpeg',['-hide_banner','-loglevel','error','-y','-f','lavfi','-i','sine=frequency=440:sample_rate='+rate+':duration=0.25','-ac',String(channels),'-c:a',codec,targetFile]);
  if(made.status!==0)throw Error('synthetic codec fixture failed '+ext);
  const bytes=await fs.readFile(targetFile);if(ext==='amr')amrRaw=bytes.toString('base64');
  const raw=bytes.toString('base64');const converted=await evalPage(`(async()=>{const supported=!!document.createElement('audio').canPlayType(${JSON.stringify(mime)});try{const x=new File([Uint8Array.from(atob(${JSON.stringify(raw)}),c=>c.charCodeAt(0))],'tone.${ext}',{type:${JSON.stringify(mime)}}),b=await convertAlarmWav(x),v=new DataView(await b.arrayBuffer());let peak=0;for(let i=44;i<v.byteLength;i+=2)peak=Math.max(peak,Math.abs(v.getInt16(i,true)));return {supported,ok:await canonicalAlarmWav(b),peak,bytes:b.size}}catch(e){return {supported,ok:false,error:e.message}}})()`);
  codecOutcomes.push({ext,...converted});check(converted.ok&&converted.peak>0,'browser_codec_'+ext,converted);
 }
 // AMR-WB encoder is not installed on the fixture host; use deterministic
 // valid mode-0 codec frames (not recordings) and check decoded PCM output.
 const wb=Buffer.concat([Buffer.from('#!AMR-WB\n'),...Array.from({length:20},()=>Buffer.concat([Buffer.from([4]),Buffer.alloc(17)]))]).toString('base64');
 const wbResult=await evalPage(`(async()=>{try{const x=new File([Uint8Array.from(atob(${JSON.stringify(wb)}),c=>c.charCodeAt(0))],'synthetic.awb',{type:'audio/amr-wb'}),b=await convertAlarmWav(x),v=new DataView(await b.arrayBuffer());let peak=0;for(let i=44;i<v.byteLength;i+=2)peak=Math.max(peak,Math.abs(v.getInt16(i,true)));return {ok:await canonicalAlarmWav(b),peak,bytes:b.size}}catch(e){return {ok:false,error:e.message}}})()`);
 codecOutcomes.push({ext:'awb',...wbResult});check(wbResult.ok&&wbResult.peak>0&&wbResult.bytes===17684,'browser_codec_awb_synthetic_frames',wbResult);
 check(await evalPage(`(async()=>{const m=await import('/amr-codec.js');for(const r of [[35,33,65,77,82,10,4],[35,33,65,77,82,10,72],[35,33,65,77,82,10,...Array(2380).fill(124)]]){try{await m.decodeRecorderAmr(new Uint8Array(r).buffer,2377);return false}catch{}}return true})()`),'amr_truncated_reserved_and_excess_duration_rejected');
 await fs.writeFile(path.join(out,'audio-codec-results.json'),JSON.stringify(codecOutcomes,null,2));
 await evalPage(`(()=>{const dt=new DataTransfer();dt.items.add(new File([new Uint8Array(200)],'bad.mp3',{type:'audio/mpeg'}));const e=document.getElementById('melodyFile');e.closest('details').open=true;e.files=dt.files;e.dispatchEvent(new Event('change'));document.getElementById('melodyName').value='Test';return true})()`);
 dialogAccept=true;check(await until("!document.getElementById('melodyName').disabled&&document.getElementById('melodyUpload').disabled&&document.getElementById('melodyResult').textContent!=='Pripravljam zvok na telefonu …'",10000),'invalid_audio_ui_recovered');check(fixture.rawUploads===0&&!fixture.requests.some(r=>r.path==='/settings'&&r.op==='mediaBegin'),'invalid_audio_does_not_start_upload');
 await evalPage("(()=>{const p=document.getElementById('melodyPreview');window.previewPlays=0;const actual=p.play.bind(p);p.play=()=>{previewPlays++;return actual()};})()");
 await evalPage(`(()=>{const dt=new DataTransfer();dt.items.add(new File([Uint8Array.from(atob(${JSON.stringify(amrRaw)}),c=>c.charCodeAt(0))],'voice.amr',{type:'audio/amr'}));const e=document.getElementById('melodyFile');e.files=dt.files;e.dispatchEvent(new Event('change'));return true})()`);
 check(await until("!document.getElementById('melodyUpload').disabled&&document.getElementById('melodyPreview').src.startsWith('blob:')&&document.getElementById('melodyPreview').readyState>=1",20000),'amr_playable_preview_before_save');
 check(fixture.rawUploads===0&&!fixture.requests.some(r=>r.path==='/settings'&&r.op==='mediaBegin'),'amr_preview_does_not_upload');
 check(await evalPage('previewPlays===1'),'preview_autoplay_attempt_once');
 dialogAccept=true;check(await click('#melodyUpload'),'amr_explicit_save_click');
 check(await until("document.getElementById('melodyResult').textContent.includes('Melodija je shranjena')",12000),'amr_explicit_save_success');
 check(fixture.rawUploads===1&&fixture.requests.some(r=>r.path==='/settings'&&r.op==='mediaBegin'&&r.params.ext==='wav'&&Number(r.params.bytes)===11510),'only_converted_amr_wav_uploaded');
 check(await until("Array.from(document.getElementById('alarmSound').options).some(o=>o.value.startsWith('own_'))"),'saved_wav_visible_without_reopen');
 await evalPage("(()=>{const p=document.getElementById('melodyPreview');p.play=()=>{previewPlays++;return Promise.reject(new DOMException('blocked','NotAllowedError'))}})()");
 await evalPage(`(()=>{const dt=new DataTransfer();dt.items.add(makeTestWav(44100,2,.2));const e=document.getElementById('melodyFile');e.closest('details').open=true;e.files=dt.files;e.dispatchEvent(new Event('change'));document.getElementById('melodyName').value='Čas za čaj';return true})()`);
 check(await until("!document.getElementById('melodyUpload').disabled"),'audio_convert_upload_ready');check(await evalPage("previewPlays===2&&!document.getElementById('melodyPreview').hidden&&document.getElementById('melodyPreview').controls"),'blocked_autoplay_retains_manual_player');dialogAccept=true;await click('#melodyUpload');
 check(await until("document.getElementById('melodyResult').textContent.includes('Melodija je shranjena')",12000),'converted_wav_upload_path');
 check(fixture.rawUploads===2&&fixture.requests.some(r=>r.path==='/settings'&&r.op==='mediaBegin'&&r.params.ext==='wav'&&Number(r.params.bytes)===8864),'converted_actual_upload_size_and_format');
 check(fixture.requests.some(r=>r.op==='mediaBegin'&&r.params.slug==='__u7as_za_7aj'),'accented_name_reversible_ascii');check(await until("Array.from(document.getElementById('alarmSound').options).some(o=>o.value.startsWith('own___u7as_za_7aj')&&o.textContent.includes('Čas za čaj'))"),'new_accented_display_correct');check(await evalPage("alarmNameSlug('Ščž 7890')==='__u879_07080900'&&alarmNameSlug('Čas za čaj')==='__u7as_za_7aj'&&alarmNameSlug('č'.repeat(16))===null"),'accent_encoding_and_length_guard');
 await shot('audio-converted-390');await cdp('Target.closeTarget',{targetId:target});session=null;}
const chooseSyntheticPhotos=`(async()=>{const c=document.createElement('canvas');c.width=640;c.height=480;const g=c.getContext('2d');g.fillStyle='#598bca';g.fillRect(0,0,640,480);const blob=await new Promise(r=>c.toBlob(r,'image/jpeg',.9));const dt=new DataTransfer();dt.items.add(new File([blob],'synthetic.jpg',{type:'image/jpeg'}));const e=document.getElementById('memoryFile');e.files=dt.files;e.dispatchEvent(new Event('change'));return true})()`;
async function mediaCases(){
 const target=await load(390,844,99);
 check(await evalPage("!document.getElementById('remoteUpload')&&!document.getElementById('queueRun')&&document.getElementById('localRetry').hidden&&document.getElementById('memoryFile').hidden"),'single_upload_no_manual_remote_controls');
 dialogAccept=false;let before=fixture.rawUploads;await evalPage(chooseSyntheticPhotos);check(fixture.rawUploads===before,'photo_cancel_confirmation');
 dialogAccept=true;await evalPage(chooseSyntheticPhotos);check(await until("document.getElementById('memoryBatchResult').textContent.includes('Shranjeno: 1 / 1')"),'photo_binary_upload_result');
 check(fixture.rawUploads===2&&fixture.requests.filter(r=>r.path==='/settings'&&r.op==='queueRun').length===0,'photo_original_frame_only');
 await until("!galleryLoading&&document.getElementById('galleryRows').textContent.includes('Shranjeno na uri')");await shot('width-390-photo-upload');
 await evalPage(syntheticWavJS);await evalPage(`(()=>{const e=document.getElementById('melodyFile');e.closest('details').open=true;const dt=new DataTransfer();dt.items.add(makeTestWav(22050,1,.2));e.files=dt.files;e.dispatchEvent(new Event('change'));document.getElementById('melodyName').value='Jutranja';return true})()`);
 check(await until("document.getElementById('melodyPreview').src.startsWith('blob:')"),'local_only_wav_preview');
 await evalPage("document.getElementById('melodyName').closest('section').scrollIntoView({block:'start'})");await shot('width-390-melody-preview');
 check(await until("!document.getElementById('melodyUpload').disabled"),'wav_controls_ready');
 check(await click('#melodyUpload'),'wav_click');check(await until("document.getElementById('melodyResult').textContent.includes('Melodija je shranjena')"),'wav_binary_upload_result');
 check(fixture.rawUploads===3,'wav_exactly_one_binary_upload');
 await cdp('Target.closeTarget',{targetId:target});session=null;
}
async function localOfflineCase(){
 const target=await load(390,844,103);fixture.remoteAllowed=false;fixture.localBackground=false;await evalPage("settings()");
 check(await until("!document.getElementById('memoryUpload').disabled"),'local_enabled_immich_down');
 check(await until("document.getElementById('localStatus').textContent.includes('Samodejni prenos začasno ustavljen')"),'background_fuse_quiet_status');
 fixture.fail('/media','lost');dialogAccept=true;await evalPage(chooseSyntheticPhotos);check(await until("document.getElementById('memoryBatchResult').textContent.includes('Shranjeno: 1 / 1')",10000),'offline_original_and_frame_saved_after_lost_ack');
 check(fixture.rawUploads===2&&fixture.localReady===1&&fixture.requests.filter(r=>r.op==='queueRun').length===0,'offline_two_streams_no_remote');
 check(await until("document.getElementById('galleryRows').textContent.includes('Shranjeno na uri')&&!galleryLoading"),'prepared_gallery_refreshes_after_upload');
 await shot('local-offline-390');await cdp('Target.closeTarget',{targetId:target});session=null;
}
async function pausedLocalRecoveryCase(){
 const target=await load(390,844,148);fixture.localBackground=false;fixture.localReady=1;fixture.mediaAllowed=false;await evalPage('settings()');
 check(await until("!document.getElementById('localRetry').hidden&&document.getElementById('localRetry').disabled"),'paused_retry_alarm_disabled');
 check(await evalPage("document.getElementById('localLastDetail').textContent.includes('Zapis prenosa se ne ujema')"),'paused_reason_visible');
 fixture.mediaAllowed=true;await evalPage('settings()');check(await until("!document.getElementById('localRetry').disabled"),'paused_retry_available');
 dialogAccept=false;await click('#localRetry');check(fixture.localBackground===false&&!fixture.requests.some(r=>r.op==='localRetry'),'paused_retry_confirm_required');
 dialogAccept=true;fixture.fail('/settings','lost');const before=fixture.requests.filter(r=>r.op==='localRetry').length;
 await click('#localRetry');check(await until("!serviceUncertain&&document.getElementById('localRetry').hidden",10000),'paused_retry_reconciles_lost_ack');
 check(fixture.localReady===1&&fixture.localBackground&&fixture.requests.filter(r=>r.op==='localRetry').length===before+1,'paused_retry_single_request_original_retained');
 await cdp('Target.closeTarget',{targetId:target});session=null;
}
async function localMixedCase(){const target=await load(390,844,105);fixture.remoteAllowed=false;fixture.rejectOriginalAt=2;await evalPage("settings()");dialogAccept=true;
 await evalPage(`(async()=>{const c=document.createElement('canvas');c.width=640;c.height=480;const g=c.getContext('2d');g.fillStyle='#598bca';g.fillRect(0,0,640,480);const jpg=await new Promise(r=>c.toBlob(r,'image/jpeg',.9)),png=await new Promise(r=>c.toBlob(r,'image/png'));const dt=new DataTransfer();dt.items.add(new File([new Uint8Array(64)],'unsupported.heic',{type:'image/heic'}));dt.items.add(new File([jpg,new Uint8Array([0,0,0,16,102,116,121,112,109,112,52,50,0,0,0,0])],'motion.jpg',{type:''}));dt.items.add(new File([jpg],'rejected.jpg',{type:'image/jpeg'}));dt.items.add(new File([png],'screen.png',{type:'image/png'}));const e=document.getElementById('memoryFile');e.files=dt.files;e.dispatchEvent(new Event('change'));return true})()`);
 check(await until("document.getElementById('memoryBatchResult').textContent.includes('Shranjeno: 2 / 4')",16000),'mixed_batch_continues_after_confirmed_failures');
 check(await evalPage("document.getElementById('memoryBatchResult').textContent.includes('unsupported.heic')&&document.getElementById('memoryBatchResult').textContent.includes('rejected.jpg')"),'mixed_batch_explicit_errors');
 check(fixture.rawUploads===5&&fixture.localReady===2&&fixture.originals===3,'mixed_batch_uploads_only_supported_and_confirmed');
 await shot('local-mixed-390');await cdp('Target.closeTarget',{targetId:target});session=null;}
async function photoCompositionCase(){
 const target=await load(390,844,150);
 const result=await evalPage(`(async()=>{
  function solid(w,h,fill){const c=document.createElement('canvas');c.width=w;c.height=h;const g=c.getContext('2d');g.fillStyle=fill;g.fillRect(0,0,w,h);return c;}
  const sample=(c,x,y)=>[...c.getContext('2d').getImageData(x,y,1,1).data];
  const portrait=solid(180,240,'#e0a060'),p=portrait.getContext('2d');p.fillStyle='#2060e0';p.fillRect(0,80,180,80);
  const a=composeDisplayCanvas(portrait,180,240);
  const wide=solid(480,240,'#e00000'),w=wide.getContext('2d');w.fillStyle='#00e000';w.fillRect(160,0,160,240);w.fillStyle='#0000e0';w.fillRect(320,0,160,240);
  const b=composeDisplayCanvas(wide,480,240);
  const square=solid(240,240,'#e0a060'),q=square.getContext('2d');q.fillStyle='#2060e0';q.fillRect(0,80,240,80);
  const c=composeDisplayCanvas(square,240,240);
  const jpg=await new Promise(r=>portrait.toBlob(r,'image/png'));
  const original=new File([jpg],'synthetic.png',{type:'image/png'}),before=new Uint8Array(await original.arrayBuffer());
  const frame=await displayFrame(original,'png'),after=new Uint8Array(await original.arrayBuffer());
  const decoded=await createImageBitmap(frame);
  const dims=[decoded.width,decoded.height];decoded.close();
  const transparent=solid(180,240,'rgba(0,0,0,0)'),alpha=composeDisplayCanvas(transparent,180,240);
  return {a:a.toDataURL('image/png'),b:b.toDataURL('image/png'),c:c.toDataURL('image/png'),
   dims,frameType:frame.type,size:frame.size,originalUnchanged:before.length===after.length&&before.every((x,i)=>x===after[i]),
   portraitEdge:sample(a,0,0),portraitCenter:sample(a,160,0),portraitBlueEdge:sample(a,0,115),portraitBlueCenter:sample(a,160,115),
   landscapeLeft:sample(b,0,120),landscapeCenter:sample(b,160,120),landscapeRight:sample(b,319,120),
   squareEdge:sample(c,0,120),alphaCenter:sample(alpha,160,120),alphaEdge:sample(alpha,0,120)};
 })()`);
 check(result.dims.join('x')==='320x240'&&result.frameType==='image/jpeg'&&result.size>=46&&result.size<=128*1024,'memory_frame_jpeg_size');
 check(result.originalUnchanged,'memory_frame_original_bytes_unchanged');
 // RGB565 integer dimming and fill on portrait edges; foreground untouched.
 check(result.portraitEdge[0]>82&&result.portraitEdge[0]<96&&result.portraitEdge[1]>53&&result.portraitEdge[1]<70&&result.portraitCenter[0]>215,'portrait_darker_soft_background');
 check(result.portraitBlueEdge[2]>85&&result.portraitBlueEdge[2]<100&&result.portraitBlueCenter[2]>215,'portrait_original_foreground');
 check(result.landscapeLeft[0]>210&&result.landscapeCenter[1]>210&&result.landscapeRight[2]>210,'landscape_center_cover');
 check(result.squareEdge[2]>210&&result.squareEdge[0]<40,'square_cover_no_side_bar');
 check(result.alphaCenter[0]===255&&result.alphaEdge[0]>85&&result.alphaEdge[0]<110,'transparent_png_flattened_safely');
 for(const [name,data] of [['portrait',result.a],['landscape',result.b],['square',result.c]]){
   await fs.writeFile(path.join(out,'composition-'+name+'.png'),Buffer.from(data.split(',')[1],'base64'));captures++;
 }
 await cdp('Target.closeTarget',{targetId:target});session=null;
}
async function galleryCase(){const target=await load(390,844,104);fixture.manualGallery=true;
 await evalPage("readGallery(0,'prepared')");
 check(await until("document.querySelectorAll('#galleryRows img').length===2&&[...document.querySelectorAll('#galleryRows img')].every(i=>i.complete&&i.naturalWidth>0)"),'prepared_gallery_thumbs');
 check(await evalPage("document.getElementById('galleryRows').textContent.includes('Shranjeno na uri')&&document.getElementById('galleryRows').textContent.includes('V albumu')"),'quiet_per_photo_status');
 check(fixture.requests.filter(r=>r.path==='/thumb').length===2,'gallery_lazy_two_requests');await shot('gallery-prepared-390');
 await click('#galleryNext');check(await until("!galleryLoading&&galleryPage===1&&document.getElementById('galleryRows').textContent.includes('Shranjeno na uri')"),'prepared_pagination');
 await click('#galleryActive');check(await until("!galleryLoading&&gallerySection==='active'&&galleryPage===0&&document.querySelectorAll('#galleryRows img').length===2"),'active_separate_gallery');
 await click('#galleryNext');check(await until("!galleryLoading&&gallerySection==='active'&&galleryPage===1"),'active_pagination');
 check(fixture.requests.filter(r=>r.path==='/thumb').length===6,'gallery_lazy_page_reads');await shot('gallery-active-390');await cdp('Target.closeTarget',{targetId:target});session=null;
}
async function sessionExtensionCase(){
 const target=await load(390,844,105);
 check(await until("!document.getElementById('extend').disabled"),'manual_extension_initial_enabled');
 await click('#extend');check(await until("!progressFetching&&remaining>=1199&&remaining<=1200"),'manual_extension_first_full_600');
 await click('#extend');check(await until("!progressFetching&&remaining>=1799&&remaining<=1800"),'manual_extension_second_full_600');
 check(await evalPage("document.getElementById('extend').disabled"),'extension_disabled_30min');
 fixture.remaining=1799;await evalPage('progress()');check(await until("!document.getElementById('extend').disabled"),'extension_reenabled_below_30min');
 await click('#extend');check(await until("!progressFetching&&remaining>=2398&&remaining<=2399"),'extension_bounded_below_40min');
 check(await evalPage("document.getElementById('extend').disabled"),'extension_disabled_above_30min');
 fixture.remaining=0;await evalPage('progress()');check(await until("remaining===0&&document.getElementById('extend').disabled"),'extension_expired_disabled');
 check(fixture.requests.filter(r=>r.path==='/extend'&&r.method==='POST').length===3,'extension_only_explicit_posts');
 await cdp('Target.closeTarget',{targetId:target});session=null;
}
async function galleryViewerCase(){
 const target=await load(320,800,106);fixture.manualGallery=true;
 await evalPage("readGallery(0,'prepared')");
 check(await until("!galleryLoading&&document.querySelectorAll('#galleryRows img').length===2"),'viewer_gallery_ready');
 await click('#galleryRows img');check(await until("document.getElementById('photoViewer').open&&!document.getElementById('viewerPhoto').hidden"),'viewer_tap_opens');
 check(await evalPage("(()=>{const r=document.getElementById('photoViewer').getBoundingClientRect();return r.left>=0&&r.right<=innerWidth&&r.top>=0&&r.bottom<=innerHeight})()"),'viewer_mobile_bounds');await shot('viewer-320');
 await click('#viewerNext');check(await until("viewerIndex===1&&galleryPage===0"),'viewer_next_same_page');
 await click('#viewerNext');check(await until("!viewerMoving&&viewerIndex===0&&galleryPage===1&&gallerySection==='prepared'"),'viewer_next_cross_page');
 await click('#viewerPrev');check(await until("!viewerMoving&&viewerIndex===1&&galleryPage===0"),'viewer_prev_cross_page');
 await evalPage("(()=>{const x=document.getElementById('viewerPhoto');x.ontouchstart({changedTouches:[{clientX:60,clientY:100}]});x.ontouchend({changedTouches:[{clientX:150,clientY:101}]});})()");check(await until("viewerIndex===0&&galleryPage===0"),'viewer_swipe_prev');
 await click('#viewerClose');check(await until("!document.getElementById('photoViewer').open"),'viewer_close');
 fixture.fail('/thumb','fail');await evalPage("readGallery(0,'prepared')");check(await until("!galleryLoading&&document.querySelector('#galleryRows figcaption').textContent.includes('Slika ni na voljo')"),'viewer_missing_thumb');
 await click('#galleryRows img');check(await until("document.getElementById('photoViewer').open&&document.getElementById('viewerPhoto').hidden&&document.getElementById('viewerStatus').textContent.includes('Slika ni na voljo')"),'viewer_missing_safe');
 await click('#viewerNext');check(await until("viewerIndex===1&&!document.getElementById('viewerPhoto').hidden"),'viewer_missing_can_continue');
 await click('#viewerClose');await cdp('Target.closeTarget',{targetId:target});session=null;
}
async function soundDiscoveryCase(){
 const target=await load(390,844,107);fixture.soundScanning=true;await evalPage('settings()');
 check(await until("document.getElementById('soundHint').textContent.includes('Berem melodije')"),'slow_sound_discovery_visible');
 fixture.soundRows.push(...Array.from({length:18},(_,i)=>['tone_'+i,'1.0.0','Tone '+i]),['own_old_tune_1234abcd','1.0.0','Old tune']);fixture.soundScanning=false;
 check(await until("!document.getElementById('soundNext').hidden",8000),'slow_sound_discovery_refresh_and_pagination');
 await evalPage("document.getElementById('alarmSound').closest('details').open=true");
 await click('#soundNext');check(await until("soundPage===1&&Array.from(document.getElementById('alarmSound').options).some(o=>o.value.startsWith('own_old_tune'))"),'legacy_custom_sound_visible_on_second_page');check(await evalPage("Array.from(document.getElementById('alarmSound').options).some(o=>o.value.startsWith('own_old_tune_1234abcd')&&o.textContent.includes('Old tune'))"),'exact_legacy_title_preserved');
 check(await evalPage("document.getElementById('alarmSound').value===''"),'discovery_does_not_change_alarm');
 await click('#soundPrev');check(await until("soundPage===0&&document.getElementById('alarmSound').value==='default|'"),'selected_alarm_preserved');
 await cdp('Target.closeTarget',{targetId:target});session=null;
}
async function anniversaryPreviewCase(){
 const target=await load(390,844,110);
 check(await until("!document.getElementById('anniversaryPreview').disabled"),'anniversary_preview_ready');
 fixture.mediaAllowed=false;await evalPage('settings()');check(await until("document.getElementById('anniversaryPreview').disabled"),'anniversary_preview_alarm_guard');
 fixture.mediaAllowed=true;await evalPage('settings()');check(await until("!document.getElementById('anniversaryPreview').disabled"),'anniversary_preview_guard_release');
 await click('#anniversaryPreview');check(await until("document.getElementById('anniversaryPreview').textContent.includes('Prekliči')&&document.getElementById('anniversaryPreviewResult').textContent.includes('Zapri sejo')"),'anniversary_preview_queued_status');
 check(fixture.requests.some(r=>r.op==='anniversaryPreview'&&r.params.confirm==='yes'&&r.headers['X-Session']===fixture.token),'anniversary_preview_authenticated');await shot('anniversary-preview-queued');
 await click('#anniversaryPreview');check(await until("!anniversaryPreviewQueued&&document.getElementById('anniversaryPreview').textContent.includes('Predogled')"),'anniversary_preview_cancel');
 const before=fixture.requests.filter(r=>r.op==='anniversaryPreview').length;fixture.fail('/settings','lost');await click('#anniversaryPreview');check(await until("document.getElementById('anniversaryPreviewResult').textContent.includes('ni potrjena')"),'anniversary_preview_lost_ack');check(await until("!serviceUncertain&&anniversaryPreviewQueued",10000),'anniversary_preview_reconciles_read_only');check(fixture.requests.filter(r=>r.op==='anniversaryPreview').length===before+1,'anniversary_preview_no_replay');
 check(fixture.date==='2024-01-11'&&fixture.rawUploads===0,'anniversary_preview_preserves_date_and_no_upload');await cdp('Target.closeTarget',{targetId:target});session=null;
}
async function soundDeleteCase(){
 const target=await load(390,844,109);const a='own_test_01234567',b='own_other_89abcdef',c='own_last_11111111';fixture.soundRows.push([a,'1.0.0','Prva lastna'],[b,'1.0.0','Druga lastna'],...Array.from({length:8},(_,i)=>['tone_'+i,'1.0.0','Tone '+i]),[c,'1.0.0','Zadnja lastna']);fixture.selectedId=a;fixture.selectedVersion='1.0.0';
 await evalPage("document.getElementById('melodyFile').closest('details').open=true;settings()");
 check(await until("document.querySelectorAll('#ownSounds button').length===2"),'only_custom_sounds_deletable');check(await evalPage("!document.querySelector('#ownSounds').textContent.includes('Jutranja rosa')&&document.querySelector('#ownSounds').textContent.includes('Izbrana za budilko')"),'builtins_protected_selected_badge');
 await evalPage("document.getElementById('ownSounds').scrollIntoView()");await shot('own-sound-delete-ready');
 dialogAccept=false;await click('#ownSounds button');check(fixture.deletedSounds.length===0,'sound_delete_cancel_untouched');dialogAccept=true;
 // A playback or blocked state must disable deletion, even though no upload is active.
 await evalPage("Object.defineProperty(document.getElementById('savedPreview'),'paused',{configurable:true,get:()=>false});updateControls()");check(await evalPage("[...document.querySelectorAll('#ownSounds button')].every(b=>b.disabled)"),'sound_delete_blocked_during_preview');await evalPage("delete document.getElementById('savedPreview').paused;updateControls()");
 fixture.mediaAllowed=false;await evalPage('settings()');check(await until("document.querySelector('#ownSounds button').disabled"),'sound_delete_alarm_guard');fixture.mediaAllowed=true;await evalPage('settings()');check(await until("!document.querySelector('#ownSounds button').disabled"),'sound_delete_guard_released');
 fixture.soundDeleteDeny=true;await click('#ownSounds button');check(await until("document.getElementById('ownDeleteResult').textContent.includes('ni mogoče')"),'sound_delete_denied_visible');check(fixture.deletedSounds.length===0&&fixture.selectedId===a,'sound_delete_denied_preserves_selection');fixture.soundDeleteDeny=false;
 await click('#ownSounds button');check(await until("!document.querySelector('#ownSounds').textContent.includes('Prva lastna')&&document.querySelector('#ownSounds').textContent.includes('Druga lastna')&&document.getElementById('ownDeleteResult').textContent.includes('privzeto')"),'sound_delete_selected_fallback');check(fixture.deletedSounds.length===1&&fixture.deletedSounds[0]===a&&fixture.selectedId==='default','sound_delete_exact_selected_id');check(fixture.requests.some(r=>r.op==='soundDelete'&&r.params.id===a&&r.params.version==='1.0.0'&&r.params.confirm==='yes'&&r.headers['X-Session']===fixture.token),'sound_delete_authenticated_exact_fields');
 // Last row on page two, deletion clamps back to valid page.
 fixture.soundRows.splice(fixture.soundRows.findIndex(r=>r[0]===c),0,['tone_more','1.0.0','More']);await evalPage('settings()');await click('#ownSoundNext');check(await until("soundPage===1&&document.querySelector('#ownSounds').textContent.includes('Zadnja lastna')"),'sound_delete_paged_custom_visible');
 await click('#ownSounds button');check(await until("!document.querySelector('#ownSounds').textContent.includes('Zadnja lastna')"),'sound_delete_refresh_second_page');check(fixture.deletedSounds.includes(c),'sound_delete_exact_paged_id');
 check(await until("soundPage===0&&document.querySelector('#ownSounds').textContent.includes('Druga lastna')"),'sound_delete_page_clamped');
 const before=fixture.requests.filter(r=>r.op==='soundDelete').length;fixture.fail('/settings','lost');await click('#ownSounds button');check(await until("document.getElementById('ownDeleteResult').textContent.includes('ni mogoče potrditi')"),'sound_delete_lost_ack_uncertain');check(await until("!serviceUncertain&&document.querySelectorAll('#ownSounds button').length===0",10000),'sound_delete_reconciles_read_only');check(fixture.requests.filter(r=>r.op==='soundDelete').length===before+1&&fixture.deletedSounds.includes(b)&&fixture.soundRows.some(r=>r[0]==='morning_dew'),'sound_delete_no_replay_builtins_intact');
 await shot('own-sound-delete-finished');await cdp('Target.closeTarget',{targetId:target});session=null;
}
async function inboxMaintenanceRemovedCase(){
 const target=await load(390,844,141);
 await until("remaining>0&&!fetching&&!wifiFetching&&!galleryLoading&&!progressFetching");
 check(await evalPage("!document.getElementById('inboxMaintenancePanel')&&!document.getElementById('inboxRows')&&typeof deleteInboxMessage==='undefined'"),'temporary_inbox_not_accessible');
 check(await evalPage("Boolean(document.getElementById('inbox'))&&Boolean(document.getElementById('ack'))"),'ntfy_configuration_preserved');
 check(!fixture.requests.some(r=>r.path==='/inbox-maintenance'),'no_legacy_inbox_requests');
 await cdp('Target.closeTarget',{targetId:target});session=null;
}
async function galleryDeleteCase(){
 const target=await load(390,844,108);fixture.manualGallery=true;await evalPage("readGallery(0,'prepared')");
 check(await until("!galleryLoading&&document.querySelectorAll('#galleryRows img').length===2"),'delete_gallery_ready');
 await click('#galleryRows img');check(await until("document.getElementById('photoViewer').open&&!document.getElementById('viewerDelete').disabled"),'delete_viewer_open');
 dialogAccept=false;await click('#viewerDelete');check(fixture.deletedPhotos.length===0,'delete_cancel_untouched');
 await click('#viewerClose');check(fixture.deletedPhotos.length===0,'viewer_close_never_deletes');
 await click('#galleryRows img');dialogAccept=true;fixture.deleteDeny=true;await click('#viewerDelete');check(await until("document.getElementById('viewerStatus').textContent.includes('Odstranitev ni uspela')"),'delete_denial_clear');check(fixture.deletedPhotos.length===0,'delete_denial_preserves');
 fixture.deleteDeny=false;fixture.deleteFull=true;await click('#viewerDelete');check(await until("document.getElementById('viewerStatus').textContent.includes('vrsta odstranjevanja je polna')"),'delete_capacity_explicit');check(fixture.deletedPhotos.length===0,'delete_capacity_preserves');fixture.deleteFull=false;fixture.remoteAllowed=false;await click('#viewerDelete');check(await until("!viewerMoving&&document.querySelectorAll('#galleryRows img').length===1"),'delete_exact_row_and_refresh');
 check(fixture.deletedPhotos.length===1&&fixture.deletedPhotos[0]==='L-00-aaaaaaaaaaaaaaaaaaaaaaaa','only_selected_id_deleted');
 check(await evalPage("document.getElementById('photoViewer').open&&gallerySection==='prepared'&&viewerIndex===0"),'delete_viewer_remains_on_neighbor');
 await click('#viewerDelete');check(await until("!viewerMoving&&document.getElementById('deleteStatus').textContent.includes('Čaka')"),'delete_remote_pending_visible');
 check(fixture.deletedPhotos.length===2&&fixture.deletedPhotos[1]==='L-01-bbbbbbbbbbbbbbbbbbbbbbbb','second_exact_id_only');
 check(await evalPage("!document.getElementById('photoViewer').open"),'empty_page_closes_viewer_safely');
 await evalPage("readGallery(0,'active')");check(await until("!galleryLoading&&document.querySelectorAll('#galleryRows img').length===2"),'remote_gallery_after_delete');
 await click('#galleryRows figure:nth-child(2) img');check(await until("document.getElementById('photoViewer').open&&!document.getElementById('viewerDelete').disabled"),'remote_viewer_ready');
 fixture.fail('/delete-photo','lost');const count=fixture.requests.filter(r=>r.path==='/delete-photo').length;await click('#viewerDelete');check(await until("!viewerMoving&&document.getElementById('deleteStatus').textContent.includes('ni potrjena')"),'delete_lost_ack_reconcile');
 check(fixture.deletedPhotos.length===3&&fixture.deletedPhotos[2]==='11111111-1111-1111-1111-111111111111'&&fixture.requests.filter(r=>r.path==='/delete-photo').length===count+1,'remote_delete_lost_ack_never_replayed');
 await cdp('Target.closeTarget',{targetId:target});session=null;
}
async function portalRecoveryCases(){
 const target=await load(390,844,102);fixture.mediaAllowed=false;await evalPage("document.getElementById('refresh').click()");
 check(await until("document.getElementById('memoryHint').textContent.includes('15 minut')"),'alarm_block_reason');check(await evalPage("document.getElementById('memoryUpload').disabled"),'alarm_guard_disabled');
 fixture.mediaAllowed=true;await evalPage("document.getElementById('refresh').click()");check(await until("!document.getElementById('memoryUpload').disabled"),'alarm_guard_clears');
 fixture.remaining=45;await evalPage("progress()");check(await until("!document.getElementById('sessionNotice').hidden"),'expiry_warning');await shot('expiry-warning-390');
 fixture.fail('/media','lost');dialogAccept=true;await evalPage(chooseSyntheticPhotos);check(await until("document.getElementById('memoryBatchResult').textContent.includes('Shranjeno: 1 / 1')",10000),'lost_response_reconciled_without_replay');
 check(fixture.rawUploads===2&&fixture.requests.filter(r=>r.path==='/media'&&r.method==='POST').length===2,'no_duplicate_raw_after_reconnect');
 check(fixture.extended&&fixture.requests.filter(r=>r.path==='/extend'&&r.method==='POST').length===0,'genuine_upload_extends_without_manual_post');
 await shot('recovered-upload-390');await cdp('Target.closeTarget',{targetId:target});session=null;
}
async function failureCases(){
 const target=await load(320,800,100);
 await openSection(1);
 fixture.fail('/wifi','fail');
 await click('#add');await setValue('ssid','Failed fixture');await setValue('password','fakepassword');await click('#edit button:not([type=button])');
 check(await until("document.getElementById('result').textContent.includes('Preveri povezavo')"),'wifi_failure_feedback');
 const posts=fixture.requests.filter(r=>r.path==='/wifi'&&r.method==='POST').length;
 await shot('failure-wifi-before-recovery');await wait(1900);
 // A safe GET may reconcile an unknown POST result; mutation must never replay.
 check(fixture.requests.filter(r=>r.path==='/wifi'&&r.method==='POST').length===posts,'wifi_no_mutation_replay');
 await openSection(0);const n=fixture.requests.length;await click('#refresh');await wait(150);
 check(fixture.requests.length>n,'wifi_failure_manual_refresh',{before:n,after:fixture.requests.length});
 await shot('failure-wifi-after-refresh');
 await cdp('Target.closeTarget',{targetId:target});session=null;
 const t=await load(390,844,101);await openSection(2);
 fixture.fail('/settings','slow','POST',900);
 await click('#albums');await wait(50);
 check(await evalPage("document.getElementById('albums').disabled&&document.getElementById('photos').disabled"),'service_busy_controls_disabled');
 await shot('slow-service-busy');check(await until("document.getElementById('choices').options.length>=3"),'slow_service_success');
 fixture.fail('/settings','malformed');await click('#probe');
 check(await until("document.getElementById('feedback').textContent.includes('Preveri povezavo')"),'malformed_service_feedback');
 const pcount=fixture.requests.filter(r=>r.method==='POST').length;
 await wait(1900);check(fixture.requests.filter(r=>r.method==='POST').length===pcount,'service_retries_get_only');
 // The service advertises busy only after accepting the ordinary request.
 // Cancellation must remain possible while backend busy (not while HTTP
 // itself is in flight) and never replay the original request.
 fixture.delayProbe=true;await click('#probe');
 check(await until("!document.getElementById('abort').hidden&&!document.getElementById('abort').disabled"),'service_cancel_available');
 await click('#abort');check(await until("document.getElementById('abort').hidden"),'service_cancel_complete');
 check(lastPost()?.op==='cancel'&&fixture.cancelled,'service_cancel_payload');
 // Prolonged no-response on a local link: real browser deadline, then
 // independent GET reconciliation (not a repeated mutation).
 fixture.fail('/settings','hang');
 await click('#probe');const started=Date.now();const hangPosts=fixture.requests.filter(r=>r.method==='POST').length;
 check(await until("document.getElementById('feedback').textContent.includes('Zahteva ne bo ponovljena')",12000),'service_timeout_feedback');
 const elapsed=Date.now()-started;check(elapsed>=9500&&elapsed<=12000,'service_timeout_bound',{elapsed});
 await shot('failure-service-timeout');
 check(await until("document.getElementById('feedback').textContent.includes('Povezava obnovljena')",4000),'service_timeout_reconciles_get');
 check(fixture.requests.filter(r=>r.method==='POST').length===hangPosts,'service_timeout_no_post_replay');
 // Close session using the real form click against the local fixture only.
 await click('form[action="/close"] button');
 check(await until("document.body.innerText.includes('Seja je zaprta.')"),'close_session_navigation');
 await cdp('Target.closeTarget',{targetId:t});session=null;
}
function rng(seed){let s=seed+1;return n=>{s=(Math.imul(s,1664525)+1013904223)>>>0;return s%n;};}
async function randomized(seed,width,height){
 const target=await load(width,height,seed);const pick=rng(seed);
 for(let step=0;step<24;step++){
  let op=pick(8);const before=fixture.requests.filter(r=>r.method==='POST').length;
  trace.push({seed,step,op,width});
  if(op===0){await openSection(2);await click('#albums');await until("document.getElementById('choices').options.length>=3");}
  if(op===1){await openSection(3);const m=pick(2)?'replace':'keep';await setValue('auth',m);await setValue('bearer','fixture-secret');await click('#ntfyTest');
    const p=lastPost();if(p?.op==='ntfyTest')check(p.params.token===(m==='replace'?'fixture-secret':''),'random_auth_payload',{seed,step});}
  if(op===2){await openSection(4);dialogAccept=!!pick(2);await click('#otaCheck');if(!dialogAccept)check(fixture.requests.filter(r=>r.method==='POST').length===before,'random_ota_cancel_dialog',{seed,step});dialogAccept=true;if(await visible('otaCancel'))await click('#otaCancel');}
  if(op===3){await openSection(1);if(await click('#add')){await setValue('ssid','Random '+seed+' '+step);await setValue('password','fakepassword');await click('#cancel');check(!await visible('edit'),'random_wifi_cancel',{seed,step});}}
  if(op===4){check(!await evalPage("Boolean(document.getElementById('date'))"),'random_date_absent',{seed,step});}

  if(op===5){await openSection(0);await click('#refresh');}
  if(op===6){await openSection(2);if(await visible('next'))await click('#next');else await click('#albums');}
  if(op===7){await openSection(4);await setValue('repo','fixture/unsaved-'+seed);await click('#otaInstall');check(fixture.requests.filter(r=>r.method==='POST').length===before,'random_unsaved_repo_no_install',{seed,step});await setValue('repo',fixture.savedRepo);}
  await geometry(width,'random-'+seed+'-'+step);
 }
 await shot('random-seed-'+seed+'-width-'+width);await cdp('Target.closeTarget',{targetId:target});session=null;
}
try{
 await cdp('Browser.getVersion');
 const widths=[320,360,390,430,1280];
 if(process.env.MATEJA_PHOTO_COMPOSITION_ONLY){await photoCompositionCase();}
 else if(process.env.MATEJA_INBOX_ONLY){await inboxMaintenanceRemovedCase();}
 else if(process.env.MATEJA_DELETE_ONLY){await galleryDeleteCase();}
 else if(process.env.MATEJA_AUDIO_ONLY){await savedAudioPreviewCase();await audioConversionCase();}
 else if(process.env.MATEJA_LOCAL_ONLY){await localOfflineCase();await pausedLocalRecoveryCase();await localMixedCase();await galleryCase();}
 else{
 for(const w of widths)await specific(w,w<600?844:900);
 await mediaCases();
 await savedAudioPreviewCase();
 await audioConversionCase();
 await localOfflineCase();
 await pausedLocalRecoveryCase();
 await localMixedCase();
 await galleryCase();
 await photoCompositionCase();
 await galleryViewerCase();
 await galleryDeleteCase();
 await inboxMaintenanceRemovedCase();
 await soundDiscoveryCase();
 await soundDeleteCase();
 await anniversaryPreviewCase();
 await portalRecoveryCases();
 await sessionExtensionCase();
 await failureCases();
 const count=Number(process.env.MATEJA_PORTAL_SEEDS||8);
 for(let i=0;i<count;i++)await randomized(i,widths[i%widths.length],844);}
 check(outside===0,'no_outside_network_requests',{outside});
} catch(e){errors.push({label:'harness_exception',message:e.stack});console.error(e);}
finally{
 await fs.writeFile(path.join(out,'results.json'),JSON.stringify({checks,actions,captures,blockedClicks,outside,errors,trace},null,2));
 await fs.writeFile(path.join(out,'chromium-stderr.log'),stderr);
 console.log(JSON.stringify({checks,actions,captures,blockedClicks,outside,failures:errors.length,errors},null,2));
 await cdp('Browser.close').catch(()=>{});chrome.kill('SIGTERM');
 await fs.rm(profile,{recursive:true,force:true}).catch(()=>{});
 if(errors.length)process.exitCode=1;
}
