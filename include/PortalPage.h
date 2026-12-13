#pragma once

// Served from flash. SSIDs are never inserted as markup.
constexpr char portalScript[] = R"JS(
const el=id=>document.getElementById(id);
const form=el('edit'), pass=el('password'), mode=el('mode'), result=el('result');
let token='', busy=false, timer, serviceBusy=false, initialized=false, page=0;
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
    if(!busy&&!initialized)settings();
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
let poll,fetching=false;
async function settings(values){
  if(fetching||busy||(serviceBusy&&values&&values.op!=='cancel'))return;
  clearTimeout(poll);
  fetching=serviceBusy=true;
  const opts={cache:'no-store'};
  if(values){
    el('feedback').textContent='Pošiljam …';
    Object.assign(opts,{method:'POST',headers:{'X-Session':token,'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(values).toString()});
  }
  try{
    const r=await fetch('/settings',opts);
    if(!r.ok)throw Error();
    const d=await r.json();
    if(!d.token)throw Error();
    token=d.token;
    serviceBusy=d.busy;
    el('feedback').textContent=d.result;
    el('abort').hidden=!serviceBusy;
    el('build').textContent='Nameščena različica: '+d.version+' · revizija: '+(d.revision||'ni podatka');
    const ota={idle:'Miruje',checking:'Preverjanje',downloading:'Prenos',ready_to_reboot:'Pripravljeno za ponovni zagon',reboot_deferred:'Odložen ponovni zagon',cancelled:'Preklicano',failed:'Napaka'};
    el('update').textContent=(ota[d.ota]||'Ni na voljo')+(d.available?' · Na voljo: '+d.available:'');
    el('photoState').textContent=(d.name||'Ni albuma')+' · Sinhronizacija: '+d.sync;
    el('security').textContent=(d.bearer?'Žeton je nastavljen':'Brez žetona')+' · '+(d.custom?'Lastno potrdilo':'Privzeto potrdilo');
    if(!initialized){
      el('photoUrl').value=d.url;
      el('album').value=d.album;
      el('repo').value=d.repo||'';
      el('saveRepo').disabled=!d.ota;
      el('date').value=d.date||'';
      el('saveDate').disabled=!d.date;
      for(const field of ['server','inbox','ack'])el(field).value=d[field]||'';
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
      el('photoKey').value=el('bearer').value=el('pem').value='';
      el('auth').value=el('ca').value='keep';
      el('pemLabel').hidden=el('tokenLabel').hidden=true;
    }
  }catch{
    el('feedback').textContent='Preveri povezavo in osveži stran.';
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
el('saveRepo').onclick=()=>{
  const repo=el('repo').value.trim();
  if(repo&&confirm('Zaupam viru posodobitev '+repo+' in ga želim shraniti.'))
    settings({op:'ota',repo,confirm:'yes'});
};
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
