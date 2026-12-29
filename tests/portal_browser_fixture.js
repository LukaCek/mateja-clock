const assert=require("node:assert/strict"),vm=require("node:vm"),fs=require("node:fs");
const source=fs.readFileSync(process.argv[2],"utf8").split('R"JS(')[1].split(')JS"')[0];
class Element {
 constructor(){this.value="";this.textContent="";this.children=[];this.options=[{},{}];this.style={};this.paused=true;}
 appendChild(c){this.children.push(c);}
 addEventListener(){}
 setAttribute(){}
 append(...c){this.children.push(...c);}
 replaceChildren(...c){this.children=c;}
 add(c){this.children.push(c);}
 reset(){}
 scrollIntoView(){}
 pause(){}
 load(){}
 removeAttribute(){}
 set innerHTML(_){throw Error("unexpected markup insertion");}
}
const elements=new Map(), get=id=>{if(!elements.has(id))elements.set(id,new Element);return elements.get(id)};
const document={getElementById:get,createElement:()=>new Element};
const pending=[],calls=[],timers=new Map();let tid=0,confirmYes=true,failNext=false,serviceBusy=false,nextWifiResult=0;
let savedRepo="owner/project",result="",staged="",albumPage=0;
const wifi={token:"wifi-token",result:0,items:[["<script>no</script>",false]],connected:0,before:0};
function settingsPayload(){return {token:"service-token",busy:serviceBusy,result,version:"1.1.8",
 revision:"abc",repo:savedRepo,ota:"idle",otaAllowed:true,otaStaged:staged,available:"",otaError:"",
 online:true,sd:true,capacity:8000,free:4000,ram:50,time:"Veljaven · RTC",rtc:"Veljaven",
 name:"Album",sync:"Miruje",url:"https://photo.example",album:"album",date:"2026-04-11",server:"https://ntfy.example",
 topics:true,bearer:true,custom:false,previous:"OK",notifyError:false,
 albums:{page:albumPage,rows:[["album","<img>",3]],more:albumPage<2}}}
async function fetch(url,opts){
 const params=new URLSearchParams(opts.body||"");
 calls.push({url,method:opts.method||"GET",headers:opts.headers||{},params});
 if(failNext){failNext=false;throw Error("simulated failure")}
 if(url==="/wifi"){
  if(opts.method==="POST"){wifi.result=nextWifiResult;nextWifiResult=0;}
  else if(wifi.result===4)wifi.result=7;
  return {ok:true,json:async()=>structuredClone(wifi)};
 }
 if(url==="/settings"){
  if(opts.method==="POST"){
   const op=params.get("op");
   result="Nastavitve so shranjene.";
   if(op==="ota")savedRepo=params.get("repo");
   if(op==="otaCheck")staged="check";
   if(op==="otaInstall")staged="install";
   if(op==="otaCancel")staged="";
   if(op==="albums")albumPage=+params.get("page");
   if(op==="cancel")serviceBusy=false;
  }
  return {ok:true,json:async()=>settingsPayload()};
 }
 throw Error("unknown endpoint");
}
const ctx=vm.createContext({window:{addEventListener(){}},document,fetch,URLSearchParams,AbortController,Option:class{constructor(t,v){this.textContent=t;this.value=v;}},
 confirm:()=>confirmYes,setInterval:()=>0,setTimeout:f=>{timers.set(++tid,f);return tid;},clearTimeout:id=>timers.delete(id)});
vm.runInContext(source,ctx);
const flush=()=>new Promise(r=>setImmediate(r));
async function tap(id){get(id).onclick();await flush();await flush();}
async function timer(){const [id,f]=[...timers][0];timers.delete(id);f();await flush();await flush();}
const lastPost=()=>calls.filter(x=>x.method==="POST").at(-1);
async function main(){
 await flush();await flush();
 assert.equal(calls[0].url,"/wifi");assert.equal(calls[1].url,"/settings");
 assert.equal(get("networks").children[0].textContent,"<script>no</script> · povezano");
 assert.equal(get("repo").value,"owner/project");
 // Add and edit Wi-Fi: exact form content and session token, async busy poll.
 await tap("add");assert.equal(get("edit").hidden,false);
 get("ssid").value="Network";get("password").value="12345678";get("hidden").checked=true;
 nextWifiResult=4;get("edit").onsubmit({preventDefault(){}});await flush();
 assert.equal(lastPost().url,"/wifi");assert.equal(lastPost().headers["X-Session"],"service-token");
 assert.equal(lastPost().params.get("op"),"add");assert.equal(lastPost().params.get("hidden"),"1");
 assert.equal(lastPost().params.get("password"),"12345678");assert.equal(get("password").value,"");
 assert(timers.size);await timer();assert.equal(get("result").textContent,"Povezava preverjena. Omrežje je shranjeno.");
 let row=get("networks").children.at(-1),remove=row.children.at(-1);
 const n=calls.length;confirmYes=false;remove.onclick();await flush();assert.equal(calls.length,n);
 confirmYes=true;remove.onclick();await flush();await flush();
 assert.equal(lastPost().params.get("op"),"delete");assert.equal(lastPost().params.get("confirm"),"yes");
 // Photo pagination, album selection, probe and save.
 get("photoUrl").value=" https://photo.example ";get("photoKey").value="fake";
 await tap("albums");assert.equal(lastPost().params.get("page"),"0");
 await tap("next");assert.equal(lastPost().params.get("page"),"1");
 await tap("prev");assert.equal(lastPost().params.get("page"),"0");
 get("choices").onchange({target:{value:"album-uuid"}});assert.equal(get("album").value,"album-uuid");
 await tap("probe");assert.equal(lastPost().params.get("op"),"probe");
 await tap("photos");assert.equal(lastPost().params.get("album"),"album-uuid");assert.equal(get("photoKey").value,"");
 // Authentication/CA form modes never send hidden credentials.
 get("auth").value="keep";get("ca").value="keep";get("bearer").value="hidden-token";get("pem").value="hidden-pem";
 await tap("ntfyTest");assert.equal(lastPost().params.get("token"),"");assert.equal(lastPost().params.get("pem"),"");
 get("auth").value="replace";get("ca").value="custom";get("bearer").value="new-token";get("pem").value="one\ntwo";
 await tap("ntfy");assert.equal(lastPost().params.get("token"),"new-token");assert.equal(lastPost().params.get("pem"),"one|two");
 assert.equal(get("bearer").value,"");assert.equal(get("pem").value,"");
 // OTA repo mismatch, confirmation cancel, staging and explicit cancel.
 get("repo").value="owner/new";let count=calls.length;await tap("otaInstall");
 assert.equal(calls.length,count);assert.match(get("feedback").textContent,/Najprej shrani/);
 confirmYes=false;await tap("saveRepo");assert.equal(calls.length,count);
 confirmYes=true;await tap("saveRepo");assert.equal(lastPost().params.get("repo"),"owner/new");
 await tap("otaInstall");assert.equal(lastPost().params.get("op"),"otaInstall");assert.equal(get("otaCancel").hidden,false);
 await tap("otaCancel");assert.equal(lastPost().params.get("op"),"otaCancel");assert.equal(get("otaCancel").hidden,true);
 assert.equal(get("saveDate").onclick,undefined);
 // Broken request is surfaced and retried as GET, never resubmitting a mutation.
 failNext=true;await tap("probe");assert.match(get("feedback").textContent,/Preveri povezavo/);
 assert(timers.size);await timer();assert.equal(calls.at(-1).method,"GET");
}
main().catch(e=>{console.error(e);process.exit(1)});
