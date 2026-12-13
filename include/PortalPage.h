#pragma once

// Served from flash. SSIDs are never inserted as markup.
constexpr char portalScript[] = R"JS(
const el=id=>document.getElementById(id);
const form=el('edit'), pass=el('password'), mode=el('mode'), result=el('result');
let token='', busy=false, timer, serviceBusy=false, initialized=false, page=0;
let wifiSummary='', savedRepo='';
const messages=['','Preveri ime in geslo (8–63 znakov ali 64 šestnajstiških števk).',
 'To omrežje že obstaja. Izberi Uredi.','Seznam je poln. Najprej odstrani omrežje.',
 'Preizkušam povezavo …','Povezava ni uspela. Preveri omrežje in geslo. Nastavitve niso spremenjene.',
 'Shranjevanje ni uspelo.','Povezava preverjena. Omrežje je shranjeno.','Omrežje je odstranjeno.'];
function passwordMode(){
  const replace=mode.value==='replace';
  el('entry').hidden=!replace;
  pass.required=replace;
  if(!replace) pass.value='';
}
function edit(item){
  if(busy||serviceBusy)return;
  form.reset();
  el('ssid').readOnly=!!item;
  el('ssid').value=item?item[0]:'';
  el('hidden').checked=!!(item&&item[1]);
  mode.options[1].disabled=!item;
  mode.value=item?'keep':'replace';
  pass.type='password';
  passwordMode();
  form.hidden=false;
  result.textContent='Spremembe še niso shranjene.';
  form.scrollIntoView({block:'nearest'});
}
function draw(data){
  token=data.token;
  el('sessionState').dataset.ready='yes';
  el('sessionState').textContent='Lokalna povezava z uro';
  busy=data.result===4;
  el('total').textContent=data.items.length+'/10';
  el('connection').textContent=data.connected>=0?'Povezano: '+data.items[data.connected][0]:
    data.before>=0?'Pred nastavitvami: '+data.items[data.before][0]+' · trenutno brez povezave':'Trenutno brez povezave';
  wifiSummary=el('connection').textContent+' · '+data.items.length+'/10';
  const list=el('networks');
  list.textContent='';
  data.items.forEach(([ssid,hidden],i)=>{
    const row=document.createElement('div');
    row.className='network-row';
    const name=document.createElement('span');
    name.className='network-name';
    name.textContent=ssid+(hidden?' · skrito':'')+(i===data.connected?' · povezano':'');
    row.appendChild(name);
    const actions=document.createElement('span');
    actions.className='network-actions';
    row.appendChild(actions);
    for(const label of ['Uredi','Odstrani']){
      const b=document.createElement('button');
      b.textContent=label;
      b.disabled=busy;
      b.onclick=()=>{
        if(busy||serviceBusy)return;
        if(label==='Uredi')edit([ssid,hidden]);
        else if(confirm('Odstranim omrežje »'+ssid+'«?'))send({op:'delete',ssid,confirm:'yes'});
      };
      actions.appendChild(b);
    }
    list.appendChild(row);
  });
  el('add').disabled=busy||data.items.length===10;
  el('add').textContent=data.items.length===10?messages[3]:'Dodaj Wi-Fi omrežje';
  result.textContent=messages[data.result];
  if(busy)timer=setTimeout(()=>send(),1200);
}
async function send(values){
  clearTimeout(timer);
  busy=true;
  let opts={cache:'no-store'};
  if(values){
    form.hidden=true;
    pass.value='';
    result.textContent='Pošiljam …';
    opts={...opts,method:'POST',headers:{'X-Session':token,'Content-Type':'application/x-www-form-urlencoded'},
          body:new URLSearchParams(values).toString()};
  }
  try{
    const r=await fetch('/wifi',opts);
    if(!r.ok)throw Error();
    draw(await r.json());
    if(!busy)settings();
  }catch{
    el('sessionState').dataset.ready='no';
    el('sessionState').textContent='Povezava ni potrjena';
    result.textContent='Preveri povezavo z uro in osveži stran. Seja je morda zaključena.';
  }
}
el('add').onclick=()=>edit(null);
el('cancel').onclick=()=>{pass.value='';form.hidden=true;result.textContent='Spremembe so zavržene.'};
el('visible').onchange=e=>pass.type=e.target.checked?'text':'password';
mode.onchange=passwordMode;
form.onsubmit=e=>{
  e.preventDefault();
  if(!busy&&!serviceBusy)send({op:el('ssid').readOnly?'edit':'add',ssid:el('ssid').value,
    hidden:el('hidden').checked?'1':'0',mode:mode.value,password:pass.value});
};
let poll,fetching=false,operation='',retries=0;
async function settings(values){
  if(fetching||busy||(serviceBusy&&values&&values.op!=='cancel'))return;
  clearTimeout(poll);
  fetching=serviceBusy=true;
  const opts={cache:'no-store'};
  if(values){
    operation=values.op;
    el('feedback').textContent='Pošiljam …';
    Object.assign(opts,{method:'POST',headers:{'X-Session':token,'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(values).toString()});
  }
  try{
    const r=await fetch('/settings',opts);
    if(!r.ok)throw Error();
    const d=await r.json();
    if(!d.token)throw Error();
    retries=0;
    token=d.token;
    el('sessionState').dataset.ready='yes';
    el('sessionState').textContent='Lokalna povezava z uro';
    serviceBusy=d.busy;
    el('feedback').textContent=d.result;
    el('abort').hidden=!serviceBusy;
    el('build').textContent='Nameščena različica: '+d.version+' · revizija: '+(d.revision||'ni podatka');
    const ota={waiting_wifi:'Čakam na Wi-Fi in veljavno uro',idle:'Miruje',checking:'Preverjanje',downloading:'Prenos',ready_to_reboot:'Pripravljeno za ponovni zagon',reboot_deferred:'Odložen ponovni zagon',cancelled:'Preklicano',failed:'Napaka'};
    savedRepo=d.repo||'';
    const otaError={
      'Wi-Fi/time unavailable after setup':'Po zaprtju seje ni bilo povezave ali veljavne ure.',
      'setup reopened':'Zahteva preklicana zaradi ponovnega odprtja nastavitev.',
      'alarm safety window active':'Posodobitev preprečuje varnostno okno budilke.',
      'alarm started':'Posodobitev preklicana zaradi budilke.',
      'SHA-256 mismatch':'Preverjanje datoteke ni uspelo.',
      'HTTPS status failed':'Strežnik ni vrnil veljavnega odgovora.'
    };
    el('update').textContent=(ota[d.ota]||'Ni na voljo')+
      (d.available?' · Preverjena različica: '+d.available:'')+
      (d.otaError?' · '+(otaError[d.otaError]||d.otaError):'');
    el('otaCheck').disabled=el('otaInstall').disabled=!d.otaAllowed||!!d.otaStaged||serviceBusy;
    el('saveRepo').disabled=!d.ota||!!d.otaStaged||serviceBusy;
    el('otaCancel').hidden=!d.otaStaged;
    el('otaIntent').textContent=d.otaStaged?
      (d.otaStaged==='install'?'Namestitev je pripravljena.':'Preverjanje je pripravljeno.')+
      ' Pritisni Zapri sejo spodaj.': '';
    if(!serviceBusy&&d.result==='Nastavitve so shranjene.'&&operation==='ota')
      el('repo').value=savedRepo;
    el('toneCurrent').textContent='Izbrano: '+(d.toneName||'Prvotna melodija');
    const local=el('toneLocal'),remote=el('toneRemote'),oldLocal=local.value,oldRemote=remote.value;
    local.replaceChildren(new Option('Prvotna melodija','default'));
    for(const [hash,name] of d.toneLocal||[])local.add(new Option(name,hash));
    local.value=Array.from(local.options).some(o=>o.value===oldLocal)&&operation!=='toneSelect'&&operation!=='toneDownload'
      ?oldLocal:(d.toneCurrent||'default');
    remote.replaceChildren();
    for(const [hash,name,cached] of d.toneRemote||[])remote.add(new Option(name+(cached?' · na uri':''),hash));
    if(Array.from(remote.options).some(o=>o.value===oldRemote))remote.value=oldRemote;
    el('toneRemoteLabel').hidden=el('toneDownload').hidden=!remote.options.length;
    el('toneSelect').disabled=serviceBusy||!d.toneSd;
    el('toneCatalog').disabled=serviceBusy||!d.toneSd;
    el('toneDownload').disabled=serviceBusy||!d.toneSd||!remote.options.length;
    el('photoState').textContent=(d.name||'Ni albuma')+' · Sinhronizacija: '+d.sync;
    const metrics=el('metrics');
    metrics.replaceChildren();
    for(const [label,value] of [
      ['Revizija',d.revision||'Ni podatka'],['Wi-Fi zdaj',d.online?'Povezano':'Ni povezave'],
      ['Wi-Fi ob zadnji osvežitvi seznama',wifiSummary],['Čas',d.time],['RTC',d.rtc],
      ['Kartica SD ob zagonu',!d.sd?'Ni na voljo':d.capacity?d.free+' / '+d.capacity+' MiB prostih':'Na voljo'],
      ['Prosti RAM',d.ram+' KiB'],['Immich',d.sync+' · med nastavitvami zaustavljen'],
      ['Zadnja sinhronizacija od zagona',d.ago==null?'Ni podatka':'Pred '+d.ago+' s'],
      ['NTFY pred nastavitvami',d.previous],['NTFY zdaj','Začasno ustavljen'],
      ['Zadnje napake',[d.syncError&&d.syncError!=='none'?'Immich: '+d.syncError:'',
        d.notifyError?'NTFY: napaka povezave':'',d.ota==='failed'?'OTA: napaka posodobitve':''].filter(Boolean).join(' · ')||'Ni zabeleženih napak']
    ]){
      const p=document.createElement('div');
      p.className='metric';
      const key=document.createElement('span'), val=document.createElement('b');
      key.textContent=label;
      val.textContent=value;
      p.append(key,val);
      metrics.appendChild(p);
    }
    el('security').textContent=(d.topics?'Temi sta nastavljeni':'Temi nista nastavljeni')+' · '+(d.bearer?'Žeton je nastavljen':'Brez žetona')+' · '+(d.custom?'Lastno potrdilo':'Privzeto potrdilo');
    if(!initialized){
      el('photoUrl').value=d.url;
      el('album').value=d.album;
      el('repo').value=d.repo||'';
      el('date').value=d.date||'';
      el('saveDate').disabled=!d.date;
      el('server').value=d.server||'';
      initialized=true;
    }
    if(d.albums){
      page=d.albums.page;
      const box=el('choices');
      box.replaceChildren(new Option('Izberi album',''));
      for(const [id,name,count] of d.albums.rows)box.add(new Option(name+(count>=0?' · '+count:''),id));
      box.hidden=false;
      el('prev').hidden=!page;
      el('next').hidden=!d.albums.more;
    }
    if(serviceBusy)poll=setTimeout(()=>settings(),1000);
    if(!serviceBusy&&(d.result==='Nastavitve so shranjene.'||d.result==='Melodija je prenesena in izbrana.')){
      if(operation==='photos')el('photoKey').value='';
      if(operation==='ntfy'){
        for(const id of ['inbox','ack','bearer','pem'])el(id).value='';
        el('auth').value=el('ca').value='keep';
        el('pemLabel').hidden=el('tokenLabel').hidden=true;
      }
      operation='';
    }
  }catch{
    el('sessionState').dataset.ready='no';
    el('sessionState').textContent='Povezava ni potrjena';
    el('feedback').textContent='Preveri povezavo in osveži stran.';
    if(++retries<=6)poll=setTimeout(()=>settings(),1800);
  }finally{fetching=false}
}
function photos(op,index=0){
  settings({op,page:index,url:el('photoUrl').value.trim(),key:el('photoKey').value,album:el('album').value.trim()});
}
for(const id of ['albums','probe','photos'])el(id).onclick=()=>photos(id);
el('next').onclick=()=>photos('albums',page+1);
el('prev').onclick=()=>photos('albums',page-1);
el('choices').onchange=e=>el('album').value=e.target.value;
el('abort').onclick=()=>settings({op:'cancel'});
el('refresh').onclick=()=>{if(!busy&&!serviceBusy)send()};
el('toneCatalog').onclick=()=>settings({op:'toneCatalog'});
el('toneSelect').onclick=()=>settings({op:'toneSelect',hash:el('toneLocal').value});
el('toneDownload').onclick=()=>{
  const list=el('toneRemote');
  if(list.value&&confirm('Prenesem in izberem melodijo '+list.options[list.selectedIndex].textContent+'?'))
    settings({op:'toneDownload',hash:list.value});
};
el('saveRepo').onclick=()=>{
  const repo=el('repo').value.trim();
  if(repo&&confirm('Zaupam viru posodobitev '+repo+' in ga želim shraniti.'))
    settings({op:'ota',repo,confirm:'yes'});
};
for(const [id,verb] of [['otaCheck','Preverim'],['otaInstall','Namestim najnovejšo razpoložljivo različico']]){
  el(id).onclick=()=>{
    if(!savedRepo||el('repo').value.trim()!==savedRepo){
      el('feedback').textContent='Najprej shrani repozitorij.';
      return;
    }
    if(confirm(verb+' iz '+savedRepo+' po zaprtju seje?'+
       (id==='otaInstall'?' Ura se lahko samodejno ponovno zažene.':'')))
      settings({op:id,repo:savedRepo,confirm:'yes'});
  };
}
el('otaCancel').onclick=()=>settings({op:'otaCancel'});
el('saveDate').onclick=()=>{
  const date=el('date').value;
  if(date&&confirm('Spremenim začetek zveze na '+date+'? Spomini ostanejo.'))
    settings({op:'date',date,confirm:'yes'});
};
el('auth').onchange=()=>el('tokenLabel').hidden=el('auth').value!=='replace';
el('ca').onchange=()=>el('pemLabel').hidden=el('ca').value!=='custom';
for(const op of ['ntfy','ntfyTest'])el(op).onclick=()=>settings({
  op,url:el('server').value.trim(),inbox:el('inbox').value.trim(),ack:el('ack').value.trim(),
  auth:el('auth').value,token:el('auth').value==='replace'?el('bearer').value:'',
  ca:el('ca').value,pem:el('ca').value==='custom'?el('pem').value.replace(/\r?\n/g,'|'):''
});
send();
)JS";
