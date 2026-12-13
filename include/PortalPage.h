#pragma once

// Served from flash. SSIDs are never inserted as markup.
constexpr char portalScript[] = R"JS(
const el=id=>document.getElementById(id);
const form=el('edit'), pass=el('password'), mode=el('mode'), result=el('result');
let token='', busy=false, timer;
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
  if(busy)return;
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
        if(busy)return;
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
  if(!busy)send({op:el('ssid').readOnly?'edit':'add',ssid:el('ssid').value,
    hidden:el('hidden').checked?'1':'0',mode:mode.value,password:pass.value});
};
send();
)JS";
