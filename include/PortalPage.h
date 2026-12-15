#pragma once

// Served from flash. SSIDs are never inserted as markup.
constexpr char portalScript[] = R"JS(
const el=id=>document.getElementById(id);
const form=el('edit'), pass=el('password'), mode=el('mode'), result=el('result');
let token='', busy=false, timer, serviceBusy=false, initialized=false, page=0;
let wifiSummary='', savedRepo='';
let melodyTransferring=false, melodyCancelled=false;
const melodyNames=['Originalna melodija','Jutranja rosa','Gozdno jutro','Sončni vzhod','Tihi travnik','Ob potočku','Moja melodija 1','Moja melodija 2','Moja melodija 3'];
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
  busy=data.result===4;
  el('total').textContent=data.items.length+'/10';
  el('connection').textContent=data.connected>=0?'Povezano: '+data.items[data.connected][0]:
    data.before>=0?'Pred nastavitvami: '+data.items[data.before][0]+' · trenutno brez povezave':'Trenutno brez povezave';
  wifiSummary=el('connection').textContent+' · '+data.items.length+'/10';
  const list=el('networks');
  list.textContent='';
  data.items.forEach(([ssid,hidden],i)=>{
    const row=document.createElement('div');
    row.textContent=ssid+(hidden?' · skrito':'')+(i===data.connected?' · povezano':'');
    row.appendChild(document.createElement('br'));
    for(const label of ['Uredi','Odstrani']){
      const b=document.createElement('button');
      b.textContent=label;
      b.disabled=busy;
      b.onclick=()=>{
        if(busy||serviceBusy)return;
        if(label==='Uredi')edit([ssid,hidden]);
        else if(confirm('Odstranim omrežje »'+ssid+'«?'))send({op:'delete',ssid,confirm:'yes'});
      };
      row.appendChild(b);
    }
    list.appendChild(row);
  });
  el('add').disabled=busy||data.items.length===10;
  el('add').textContent=data.items.length===10?messages[3]:'Dodaj Wi-Fi omrežje';
  result.textContent=messages[data.result];
  if(busy)timer=setTimeout(()=>send(),1200);
}
async function send(values){
  if(melodyTransferring)return;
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
  if(melodyTransferring||fetching||busy||(serviceBusy&&values&&values.op!=='cancel'))return;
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
    serviceBusy=d.busy;
    drawMelodies(d);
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
    el('otaMelodies').disabled=!d.otaAllowed||!!d.otaStaged||serviceBusy||!d.sd||!!d.melodyUploading;
    el('saveRepo').disabled=!d.ota||!!d.otaStaged||serviceBusy;
    el('otaCancel').hidden=!d.otaStaged;
    el('otaIntent').textContent=d.otaStaged?
      (d.otaStaged==='melodies'?'Prenos melodij je pripravljen.':d.otaStaged==='install'?'Namestitev je pripravljena.':'Preverjanje je pripravljeno.')+
      ' Pritisni Zapri sejo spodaj.': '';
    if(!serviceBusy&&d.result==='Nastavitve so shranjene.'&&operation==='ota')
      el('repo').value=savedRepo;
    el('photoState').textContent=(d.name||'Ni albuma')+' · Sinhronizacija: '+d.sync;
    const metrics=el('metrics');
    metrics.style.display='block';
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
      const p=document.createElement('p');
      p.textContent=label+': '+value;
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
    if(!serviceBusy&&d.result==='Nastavitve so shranjene.'){
      if(operation==='photos')el('photoKey').value='';
      if(operation==='ntfy'){
        for(const id of ['inbox','ack','bearer','pem'])el(id).value='';
        el('auth').value=el('ca').value='keep';
        el('pemLabel').hidden=el('tokenLabel').hidden=true;
      }
      operation='';
    }
  }catch{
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
el('saveRepo').onclick=()=>{
  const repo=el('repo').value.trim();
  if(repo&&confirm('Zaupam viru posodobitev '+repo+' in ga želim shraniti.'))
    settings({op:'ota',repo,confirm:'yes'});
};
for(const [id,verb] of [['otaCheck','Preverim'],['otaInstall','Namestim najnovejšo razpoložljivo različico'],['otaMelodies','Prenesem manjkajoče melodije']]){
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
function drawMelodies(d){
  const choice=el('melodyChoice'), target=el('melodyTarget');
  const dest=target.value,missing=[];
  choice.replaceChildren();target.replaceChildren();
  melodyNames.forEach((name,id)=>{
    if(d.melodyMask&(1<<id))choice.add(new Option(name,String(id)));
    else if(id&&id<6)missing.push(name);
  });
  for(const id of [6,7,8,1,2,3,4,5]){
    if(!(d.melodyMask&(1<<id)))target.add(new Option(melodyNames[id],String(id)));
  }
  el('melodyMissing').textContent=!d.sd?'Kartica SD ni na voljo.':missing.length?
    'Manjkajo: '+missing.join(', '):'Vseh pet melodij je nameščenih.';
  el('otaMelodies').hidden=!missing.length||!d.sd;
  el('melodyHint').textContent=d.otaStaged==='melodies'?'Prenos je pripravljen. Pritisni Zapri sejo spodaj.':
    !d.sd||!missing.length?'':!d.repo?'Najprej nastavi repozitorij v razdelku za posodobitve.':
    'Prenos se začne po zaprtju seje. Budilka ima prednost.';
  choice.value=String(d.melodyId);
  if(choice.selectedIndex<0)choice.value='0';
  if([...target.options].some(o=>o.value===dest))target.value=dest;
  el('melodyState').textContent='Shranjeno: '+(melodyNames[d.melodyId]||melodyNames[0])+
    ((d.melodyMask&(1<<d.melodyId))?'':' · manjka, uporabljen bo original');
  const blocked=!!d.busy||!!d.otaStaged||!d.sd;
  el('melodySave').disabled=blocked||!!d.melodyUploading||melodyTransferring;
  el('melodyUpload').disabled=blocked||!target.options.length||!!d.melodyUploading||melodyTransferring;
  el('melodyCancel').hidden=!d.melodyUploading&&!melodyTransferring;
}
el('melodyFile').onchange=()=>{
  const file=el('melodyFile').files[0],player=el('melodyPreview');
  player.pause();
  if(player.src)URL.revokeObjectURL(player.src);
  player.removeAttribute('src');
  player.hidden=el('previewLabel').hidden=!file;
  if(file)player.src=URL.createObjectURL(file);
  player.load();
};
el('melodySave').onclick=()=>settings({op:'melodySelect',id:el('melodyChoice').value});
async function melodyRequest(values){
  const r=await fetch('/settings',{method:'POST',cache:'no-store',
    headers:{'X-Session':token,'Content-Type':'application/x-www-form-urlencoded'},
    body:new URLSearchParams(values).toString()});
  if(!r.ok)throw Error('Povezava ni uspela.');
  const d=await r.json();
  // PortalServices renews the session token on every accepted POST.
  if(!d.token||d.token===token)throw Error('Osveži stran in preveri stanje prenosa.');
  token=d.token;
  if(d.result!=='Nastavitve so shranjene.')throw Error(d.result||'Prenos ni uspel.');
  return d;
}
function melodyCrc(data){
  let crc=0xffffffff;
  for(const x of data){
    crc^=x;
    for(let b=0;b<8;b++)crc=(crc>>>1)^((crc&1)?0xedb88320:0);
  }
  return (crc^0xffffffff)>>>0;
}
el('melodyCancel').onclick=async()=>{
  if(melodyTransferring){melodyCancelled=true;return;}
  if(fetching||busy||serviceBusy)return;
  try{await melodyRequest({op:'melodyCancel'});}catch{}
  settings();
};
el('melodyUpload').onclick=async()=>{
  if(melodyTransferring||fetching||busy||serviceBusy)return;
  const file=el('melodyFile').files[0],id=el('melodyTarget').value;
  if(!file||!id||file.size<88244||file.size>1984544){el('melodyProgress').textContent='Izberi WAV dolžine 2–45 s.';return;}
  melodyTransferring=true;melodyCancelled=false;
  el('melodySave').disabled=el('melodyUpload').disabled=true;
  el('melodyCancel').hidden=false;
  clearTimeout(poll);clearTimeout(timer);
  try{
    const data=new Uint8Array(await file.arrayBuffer());
    const started=await melodyRequest({op:'melodyBegin',id,bytes:data.length,crc:melodyCrc(data)});
    if(!started.melodyUploading||started.melodyOffset!==0)throw Error('Prenos se ni začel.');
    for(let offset=0;offset<data.length;){
      if(melodyCancelled)throw Error('Prenos preklican.');
      const chunk=data.subarray(offset,offset+1536);
      let hex='';
      for(const b of chunk)hex+=b.toString(16).padStart(2,'0');
      const d=await melodyRequest({op:'melodyChunk',offset,data:hex});
      offset+=chunk.length;
      if(d.melodyOffset!==offset||!d.melodyUploading)throw Error('Neusklajen prenos.');
      el('melodyProgress').textContent='Nalaganje: '+Math.floor(100*offset/data.length)+' %';
    }
    if(melodyCancelled)throw Error('Prenos preklican.');
    const done=await melodyRequest({op:'melodyFinish'});
    if(done.melodyUploading||!(done.melodyMask&(1<<Number(id))))throw Error('Datoteka ni potrjena.');
    el('melodyProgress').textContent='Melodija je naložena. Izberi jo in shrani.';
  }catch(e){
    try{await melodyRequest({op:'melodyCancel'});}catch{}
    el('melodyProgress').textContent=e.message+' Prejšnje melodije so ohranjene.';
  }finally{
    melodyTransferring=false;
    settings();
  }
};
send();
)JS";
