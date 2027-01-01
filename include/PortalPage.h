#pragma once

// Served from flash. SSIDs are never inserted as markup.
constexpr char portalScript[] = R"JS(
const el=id=>document.getElementById(id);
const form=el('edit'), pass=el('password'), mode=el('mode'), result=el('result');
let token='', busy=false, timer, serviceBusy=false, initialized=false, page=0;
let wifiSummary='', savedRepo='';
let wifiFetching=false,wifiReady=false,wifiUncertain=false,wifiRetries=0,wifiCount=0;
let poll,fetching=false,operation='',retries=0,serviceUncertain=false,serverServiceBusy=false;
let otaAllowed=false,otaStaged='',otaPresent=false;
let networkButtons=[];
let soundPage=0,soundScanning=false,soundScanPoll=0,ownSoundAllowed=false,ownSoundButtons=[];
const isOwnSound=(id,version)=>version==='1.0.0'&&/^own_[a-z0-9_]{1,18}_[0-9a-f]{8}$/.test(id);
let savedPreviewController=null,savedPreviewUrl="",savedPreviewLoading=false;
let mediaFile=null,mediaKind='',photoAllowed=false,wavAllowed=false,alarmAllowed=false,soundAllowed=false,brightnessAllowed=false,previewUrl='',audioConverting=false,preparedAlarm=null;
let mediaTracking=false,mediaBlock='',photoBlock='',progressFetching=false,extensionInFlight=false,stateEpoch=0;
let localRetryAllowed=false,otaAuto=false;
let localAllowed=false,anniversaryPreviewAllowed=false,anniversaryPreviewQueued=false;
let remaining=0,sessionEnd=0,canExtend=false,lastProgress=0,sessionFinishing=false;
let batteryReadAt=0;
function displayBattery(d){
  const mv=d?.batteryMv,p=d?.batteryPercent;
  const valid=Number.isInteger(mv)&&mv>=2500&&mv<=4300&&Number.isInteger(p)&&p>=0&&p<=100;
  batteryReadAt=valid?Date.now():0;
  const status=valid?'Baterija: ~'+p+' % · '+(mv/1000).toFixed(3).replace('.',',')+' V (meritev C3)':'Baterija: meritev ni na voljo';
  if(el('batteryStatus').textContent!==status)el('batteryStatus').textContent=status;
}
const serviceButtons=['albums','prev','next','probe','photos','ntfy','ntfyTest'];
function updateControls(){
  const expired=sessionEnd&&!remaining&&!sessionFinishing;
  const locked=expired||audioConverting||savedPreviewLoading||galleryLoading||busy||serviceBusy||mediaTracking||extensionInFlight||wifiFetching||fetching||wifiUncertain||serviceUncertain;
  el('add').disabled=locked||!wifiReady||wifiCount===10;
  el('saveWifi').disabled=locked;
  for(const b of networkButtons)b.disabled=locked;
  for(const id of serviceButtons)el(id).disabled=locked||!initialized;
  el('otaCheck').disabled=el('otaInstall').disabled=locked||!otaAllowed||!!otaStaged;
  el('saveRepo').disabled=locked||!otaPresent||!!otaStaged;
  el('otaCancel').disabled=locked||!otaStaged;
  el('otaAutoToggle').disabled=locked||!otaAllowed||!!otaStaged;
  el('anniversaryPreview').disabled=locked||!initialized||(!anniversaryPreviewAllowed&&!anniversaryPreviewQueued);
  el('anniversaryPreview').textContent=anniversaryPreviewQueued?'Prekliči predogled':'Predogled mesečnice';
  el('localRetry').disabled=locked||!localRetryAllowed;
  el('memoryUpload').disabled=locked||!localAllowed;el('galleryPrepared').disabled=el('galleryActive').disabled=locked;
  el('melodyUpload').disabled=locked||!wavAllowed||!preparedAlarm;el('melodyFile').disabled=locked||!initialized;el('melodyName').disabled=audioConverting;
  el('memoryHint').textContent=mediaBlock||(!localAllowed&&initialized?'Shranjevanje na uro trenutno ni na voljo.':'Izvirnik in pomanjšana slika ostaneta na uri. Internet ni potreben.');
  el('melodyHint').textContent=mediaBlock||(!wavAllowed&&initialized?'Nalaganje trenutno ni na voljo.':'');
  el('closeSession').disabled=expired||audioConverting||mediaTracking||fetching&&operation==='mediaBegin';
  if(el('photoViewer').open){el('viewerDelete').disabled=locked||viewerMoving||!remaining||!token||!el('galleryRows').children[viewerIndex];el('viewerRetry').disabled=el('viewerDelete').disabled;}
  el('extend').disabled=el('extendNotice').disabled=!canExtend||!remaining||remaining>=1800||locked||progressFetching;
  el('alarmSave').disabled=locked||!alarmAllowed;
  el('soundSave').disabled=locked||!soundAllowed||!el('alarmSound').value;
  el('soundPrev').disabled=el('soundNext').disabled=locked;
  el('ownSoundPrev').disabled=el('ownSoundNext').disabled=locked;
  const previewPlaying=!el('savedPreview').paused||!el('melodyPreview').paused;
  for(const b of ownSoundButtons)b.disabled=locked||!ownSoundAllowed||previewPlaying;
  el('brightnessSave').disabled=locked||!brightnessAllowed;
  // This is a read-only reconciliation control, including when a previous
  // request failed with unknown outcome. Never replay a POST.
  el('refresh').disabled=wifiFetching||fetching||extensionInFlight;
  el('abort').hidden=!serverServiceBusy;
  el('abort').disabled=wifiFetching||fetching||extensionInFlight||busy||wifiUncertain||serviceUncertain;
}
el('localRetry').onclick=()=>{if(localRetryAllowed&&!el('localRetry').disabled&&confirm('Nadaljujem varno preverjanje čakajočih spominov? Izvirniki ostanejo na uri.'))settings({op:'localRetry',confirm:'yes'});};
let viewerIndex=0,viewerMoving=false,viewerTouch=null;
let galleryPage=0,galleryMore=false,galleryLoading=false,galleryUrls=[],gallerySection="prepared",galleryRequested=false;
function clearGallery(){el('viewerPhoto').removeAttribute('src');for(const url of galleryUrls)URL.revokeObjectURL(url);galleryUrls=[];el('galleryRows').replaceChildren();}
async function readGallery(page,section=gallerySection){
  if(!token||galleryLoading||fetching||mediaTracking||serviceBusy||savedPreviewLoading)return;gallerySection=section;galleryRequested=true;el('galleryPrepared').setAttribute('aria-pressed',String(section==='prepared'));el('galleryActive').setAttribute('aria-pressed',String(section==='active'));galleryLoading=true;updateControls();clearGallery();el('galleryInfo').textContent='Berem spomine z ure …';el('galleryPrev').disabled=el('galleryNext').disabled=true;
  try{const headers={'X-Session':token,'Content-Type':'application/x-www-form-urlencoded'},d=await fetchJSON('/gallery',{method:'POST',headers,body:new URLSearchParams({page,section})});if(d.section!==section||!Array.isArray(d.rows)||d.rows.length>6)throw Error();galleryPage=d.page;galleryMore=!!d.more;
    for(const [index,[id,source,status]] of d.rows.entries()){if(!el('galleryPanel').open)break;const item=document.createElement('figure'),img=document.createElement('img'),caption=document.createElement('figcaption');caption.textContent=status;item.dataset.assetId=id;item.dataset.reviewRetry=source==='local'&&status==='Potreben je pregled'?'yes':'no';img.alt='Spomin';img.tabIndex=0;img.setAttribute('role','button');img.setAttribute('aria-label','Odpri spomin');img.onclick=()=>openViewer(index);img.onkeydown=e=>{if(e.key==='Enter'||e.key===' '){e.preventDefault();openViewer(index);}};item.appendChild(img);item.appendChild(caption);el('galleryRows').appendChild(item);
      try{const controller=new AbortController(),timer=setTimeout(()=>controller.abort(),10000);try{const r=await fetch('/thumb',{method:'POST',headers,body:new URLSearchParams({id}),signal:controller.signal});if(!r.ok||!r.headers.get('content-type')?.includes('image/jpeg'))throw Error();const b=await r.blob();if(b.size>256*1024)throw Error();const url=URL.createObjectURL(b);if(el('galleryPanel').open){galleryUrls.push(url);img.src=url;img.alt='Spomin';}else URL.revokeObjectURL(url);}finally{clearTimeout(timer);}}catch{caption.textContent+=' · Slika ni na voljo';}}
    el('galleryInfo').textContent=d.rows.length?'Stran '+(galleryPage+1):section==='prepared'?'Za naslednjo mesečnico še ni fotografij.':'Na uri še ni fotografij.';
  }catch{el('galleryInfo').textContent='Spominov ni mogoče prebrati. Poskusi pozneje.';}
  finally{galleryLoading=false;el('galleryPrev').disabled=!galleryPage;el('galleryNext').disabled=!galleryMore;updateControls();}
}
function paintViewer(){
 const figs=el('galleryRows').querySelectorAll('figure'),fig=figs[viewerIndex],img=fig?.querySelector('img');
 const shown=el('viewerPhoto');shown.hidden=!img?.getAttribute('src');
 if(!shown.hidden)shown.src=img.src;else shown.removeAttribute('src');
 el('viewerStatus').textContent=fig?(fig.querySelector('figcaption').textContent):'Slika ni na voljo.';
 el('viewerDelete').disabled=viewerMoving||!fig||!remaining||!token;
 el('viewerRetry').hidden=fig?.dataset.reviewRetry!=='yes';el('viewerRetry').disabled=el('viewerDelete').disabled;
 el('viewerPrev').disabled=viewerMoving||(!viewerIndex&&!galleryPage);
 el('viewerNext').disabled=viewerMoving||(viewerIndex>=figs.length-1&&!galleryMore);
}
function openViewer(index){if(galleryLoading||!el('galleryRows').children[index])return;viewerIndex=index;paintViewer();el('photoViewer').showModal();}
async function moveViewer(delta){
 if(!el('photoViewer').open||viewerMoving||galleryLoading)return;
 const count=el('galleryRows').children.length,next=viewerIndex+delta;
 if(next>=0&&next<count){viewerIndex=next;paintViewer();return;}
 if(delta<0&&!galleryPage||delta>0&&!galleryMore)return;
 viewerMoving=true;paintViewer();const oldPage=galleryPage;
 try{await readGallery(galleryPage+delta, gallerySection);if(galleryPage!==oldPage)viewerIndex=delta>0?0:Math.max(0,el('galleryRows').children.length-1);}
 finally{viewerMoving=false;if(el('photoViewer').open)paintViewer();}
}
async function deleteViewerPhoto(){
 if(el('viewerDelete').disabled||viewerMoving||galleryLoading||!remaining||!token)return;
 const id=el('galleryRows').children[viewerIndex]?.dataset.assetId;if(!id)return;
 if(!confirm('Odstrani to fotografijo z ure in iz vajinega albuma Immich? Fotografija zunaj albuma v Immichu ostane.'))return;
 viewerMoving=true;paintViewer();const index=viewerIndex,page=galleryPage;
 try{const d=await fetchJSON('/delete-photo',{method:'POST',headers:{'X-Session':token,'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams({id,confirm:'yes'})});
   if(!d.ok){el('viewerStatus').textContent=d.full?'Odstranitev ni uspela. Čakalna vrsta odstranjevanja je polna.':'Odstranitev ni uspela. Poskusi pozneje.';return;}
   el('deleteStatus').textContent=d.pending?'Skrito na uri. Čaka na odstranitev iz albuma.':'Fotografija je odstranjena z ure.';
   await readGallery(page,gallerySection);if(!el('galleryRows').children.length&&page)await readGallery(page-1,gallerySection);
   if(!el('galleryRows').children.length)el('photoViewer').close();else viewerIndex=Math.min(index,el('galleryRows').children.length-1);
 }catch{el('deleteStatus').textContent='Odstranitev ni potrjena. Osveži galerijo; zahteve ne ponavljam.';await readGallery(page,gallerySection);if(!el('galleryRows').children.length)el('photoViewer').close();else viewerIndex=Math.min(index,el('galleryRows').children.length-1);}
 finally{viewerMoving=false;if(el('photoViewer').open){const status=el('viewerStatus').textContent;paintViewer();if(status.startsWith('Odstranitev ni uspela'))el('viewerStatus').textContent=status;}}
}
el('viewerRetry').onclick=async()=>{
 if(el('viewerRetry').disabled||el('viewerRetry').hidden||viewerMoving||galleryLoading||!remaining||!token)return;
 const fig=el('galleryRows').children[viewerIndex],id=fig?.dataset.assetId;
 if(!id||fig.dataset.reviewRetry!=='yes'||!confirm('Ponovno preverim samo ta spomin za isti album Immich? Izvirnik ostane na uri.'))return;
 el('photoViewer').close();
 await settings({op:'reviewPhotoRetry',id,confirm:'yes'});
 el('deleteStatus').textContent=el('feedback').textContent;
 await readGallery(galleryPage,gallerySection);
};
el('viewerDelete').onclick=deleteViewerPhoto;
el('viewerClose').onclick=()=>el('photoViewer').close();
el('photoViewer').onclose=()=>{el('viewerPhoto').removeAttribute('src');viewerTouch=null;};
el('viewerPrev').onclick=()=>moveViewer(-1);el('viewerNext').onclick=()=>moveViewer(1);
el('photoViewer').onkeydown=e=>{if(e.key==='ArrowLeft'||e.key==='ArrowRight'){e.preventDefault();moveViewer(e.key==='ArrowLeft'?-1:1);}};
el('viewerPhoto').ontouchstart=e=>{const t=e.changedTouches[0];viewerTouch=[t.clientX,t.clientY];};
el('viewerPhoto').ontouchend=e=>{if(!viewerTouch)return;const t=e.changedTouches[0],x=t.clientX-viewerTouch[0],y=t.clientY-viewerTouch[1];viewerTouch=null;if(Math.abs(x)>45&&Math.abs(x)>Math.abs(y)*1.5)moveViewer(x>0?-1:1);};
el('viewerPhoto').ontouchcancel=()=>{viewerTouch=null;};
el('galleryPanel').ontoggle=()=>{if(el('galleryPanel').open)readGallery(0);else {el('photoViewer').close();clearGallery();}};el('galleryPrepared').onclick=()=>readGallery(0,'prepared');el('galleryActive').onclick=()=>readGallery(0,'active');el('galleryPrev').onclick=()=>readGallery(galleryPage-1);el('galleryNext').onclick=()=>readGallery(galleryPage+1);
async function fetchJSON(url,opts){
  const controller=new AbortController();
  const deadline=setTimeout(()=>controller.abort(),10000);
  try{
    const r=await fetch(url,{...opts,signal:controller.signal});
    if(!r.ok)throw Error();
    return await r.json();
  }finally{clearTimeout(deadline);}
}
function validWifi(data){
  return data&&typeof data.token==='string'&&data.token&&
    Number.isInteger(data.result)&&data.result>=0&&data.result<messages.length&&
    Array.isArray(data.items)&&data.items.length<=10&&
    data.items.every(item=>Array.isArray(item)&&typeof item[0]==='string'&&
      (item[1]===0||item[1]===1||typeof item[1]==='boolean'))&&
    [data.connected,data.before].every(i=>Number.isInteger(i)&&i>=-1&&i<data.items.length);
}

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
  if(!validWifi(data))throw Error();
  const recovering=wifiUncertain;
  token=data.token;
  wifiReady=true;wifiUncertain=false;wifiRetries=0;wifiCount=data.items.length;
  busy=data.result===4;
  el('total').textContent=data.items.length+'/10';
  el('connection').textContent=data.connected>=0?'Povezano: '+data.items[data.connected][0]:
    data.before>=0?'Pred nastavitvami: '+data.items[data.before][0]+' · trenutno brez povezave':'Trenutno brez povezave';
  wifiSummary=el('connection').textContent+' · '+data.items.length+'/10';
  const list=el('networks');
  list.textContent='';
  networkButtons=[];
  data.items.forEach(([ssid,hidden],i)=>{
    const row=document.createElement('div');
    row.textContent=ssid+(hidden?' · skrito':'')+(i===data.connected?' · povezano':'');
    row.appendChild(document.createElement('br'));
    for(const label of ['Uredi','Odstrani']){
      const b=document.createElement('button');
      b.textContent=label;
      networkButtons.push(b);
      b.onclick=()=>{
        if(busy||serviceBusy)return;
        if(label==='Uredi')edit([ssid,hidden]);
        else if(confirm('Odstranim omrežje »'+ssid+'«?'))send({op:'delete',ssid,confirm:'yes'});
      };
      row.appendChild(b);
    }
    list.appendChild(row);
  });
  el('add').textContent=data.items.length===10?messages[3]:'Dodaj Wi-Fi omrežje';
  result.textContent=recovering&&data.result===0?'Povezava obnovljena. Preveri stanje; zahteva ni bila ponovljena.':messages[data.result];
  updateControls();
  if(busy)timer=setTimeout(()=>send(),1200);
}
async function send(values){
  if(savedPreviewLoading||wifiFetching||fetching||(values&&(busy||serviceBusy||wifiUncertain||serviceUncertain)))return;
  clearTimeout(timer);
  ++stateEpoch;wifiFetching=busy=true;
  updateControls();
  let opts={cache:'no-store'};
  if(values){
    form.hidden=true;
    pass.value='';
    result.textContent='Pošiljam …';
    opts={...opts,method:'POST',headers:{'X-Session':token,'Content-Type':'application/x-www-form-urlencoded'},
          body:new URLSearchParams(values).toString()};
  }
  try{
    draw(await fetchJSON('/wifi',opts));
    if(!busy)settings();
  }catch{
    wifiUncertain=true;
    result.textContent='Preveri povezavo z uro. Osveži stanje; zahteva ne bo ponovljena.';
    if(++wifiRetries<=6)timer=setTimeout(()=>send(),1800);
  }finally{wifiFetching=false;updateControls();}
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
async function settings(values){
  if(savedPreviewLoading||galleryLoading||fetching||busy||wifiUncertain||(values&&(serviceUncertain||(serviceBusy&&values.op!=='cancel'))))return;
  clearTimeout(poll);
  ++stateEpoch;fetching=serviceBusy=true;
  updateControls();
  const opts={cache:'no-store'};
  if(values){
    operation=values.op;
    el('feedback').textContent='Pošiljam …';
    Object.assign(opts,{method:'POST',headers:{'X-Session':token,'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(values).toString()});
  }
  try{
    const d=await fetchJSON('/settings',opts);
    if(!d||typeof d.token!=='string'||!d.token||typeof d.busy!=='boolean'||typeof d.result!=='string')throw Error();
    displayBattery(d);
    const recovering=serviceUncertain;
    retries=0;
    token=d.token;
    serviceUncertain=false;
    serviceBusy=serverServiceBusy=d.busy;
    if(d.deletePending||d.deleteBlocked)el('deleteStatus').textContent=(d.deletePending||0)+' čaka odstranitev iz albuma'+(d.deleteBlocked?' · '+d.deleteBlocked+' ni bilo mogoče odstraniti iz albuma.':'');
    anniversaryPreviewAllowed=!!d.anniversaryPreview;anniversaryPreviewQueued=!!d.anniversaryPreviewQueued;
    el('anniversaryPreviewResult').textContent=anniversaryPreviewQueued?'Predogled je pripravljen. Zapri sejo v brskalniku; najprej se končajo redni prenosi.':(operation==='anniversaryPreview'||operation==='anniversaryPreviewCancel')?d.result:'';
    localAllowed=!!d.localUpload;el('localStatus').textContent=(d.localPrepared||0)+' za naslednjo mesečnico'+(d.localBlocked?' · '+d.localBlocked+' potrebuje pregled Immich':'')+(d.localIncomplete?' · '+d.localIncomplete+' čaka pomanjšano sliko':'')+(d.localDamaged?' · '+d.localDamaged+' potrebuje pregled':'')+(d.localBackground===false?' · Samodejni prenos začasno ustavljen':'');
    localRetryAllowed=!!d.localRetryAllowed;el('localRetry').hidden=d.localBackground!==false;el('localLastDetail').textContent=d.localLastDetail||'';
    photoAllowed=!!d.photoUpload;wavAllowed=!!d.wavUpload;mediaBlock=d.mediaBlock||'';photoBlock=d.photoBlock||'';alarmAllowed=!!d.alarm;brightnessAllowed=d.brightness!=null;
    if(d.alarm&&(!initialized||operation==='alarm'&&!d.busy)){
      el('alarmEnabled').checked=d.alarm.enabled;
      el('alarmTime').value=String(d.alarm.hour).padStart(2,'0')+':'+String(d.alarm.minute).padStart(2,'0');
      for(let i=0;i<7;i++)el('d'+i).checked=!!(d.alarm.days&(1<<i));
      el('snooze').value=d.alarm.snooze;
    }
    if(!initialized||operation==='brightness'&&!d.busy)el('brightness').value=d.brightness??0;
    el('physicalVolume').textContent='Glasnost: '+(d.alarm?.volume??'—')+' % · nastavlja se s fizičnim gumbom.';
    ownSoundAllowed=!!d.soundDelete;
    if(d.sounds){
      const box=el('alarmSound'),draft=box.value;box.replaceChildren(new Option('Izberi melodijo',''));
      for(const [id,v,name] of d.sounds)box.add(new Option(name,id+'|'+v));
      const selected=(d.selectedId||'')+'|'+(d.selectedVersion||'');
      box.value=draft&&operation!=='soundSelect'&&operation!=='soundDelete'&&[...box.options].some(o=>o.value===draft)?draft:selected;
      soundPage=d.soundsPage||0;el('soundPrev').hidden=!soundPage;el('soundNext').hidden=!d.soundsMore;
      soundAllowed=!!d.sounds.length;
      soundScanning=!!d.soundsScanning;el('soundHint').textContent=soundScanning?'Berem melodije s kartice …':d.soundsLimited?'Prikazanih je največ 64 melodij.':'';
      renderOwnSounds(d.sounds,d.selectedId,d.selectedVersion,!!d.soundsMore);
    }
    if(d.mediaReady&&values?.op==='mediaBegin'&&mediaFile){
      const file=mediaFile;mediaFile=null;
      el(mediaKind==='photo'?'memoryResult':'melodyResult').textContent='Pošiljam datoteko na uro …';
      applyProgress(await sendMedia(file));
      return;
    }
    if((operation==='mediaBegin'||operation==='queueRun')&&mediaKind){
      el(mediaKind==='photo'?'memoryResult':'melodyResult').textContent=d.result;
      if(!d.busy){mediaFile=null;operation='';mediaTracking=false;mediaKind='';}
    }

    if(operation==='soundDelete'&&!d.busy)el('ownDeleteResult').textContent=recovering?'Povezava obnovljena. Preveri seznam; brisanje ni bilo ponovljeno.':d.result;
    el('feedback').textContent=recovering&&!serviceBusy?
      'Povezava obnovljena. Preveri stanje; zahteva ni bila ponovljena.':d.result;
    if((recovering||operation==='soundDelete'||operation==='anniversaryPreview'||operation==='anniversaryPreviewCancel')&&!serviceBusy)operation='';
    el('build').textContent='Nameščena različica: '+d.version+' · revizija: '+(d.revision||'ni podatka');
    const ota={waiting_wifi:'Čakam na Wi-Fi in veljavno uro',idle:'Miruje',checking:'Preverjanje',downloading:'Prenos',ready_to_reboot:'Pripravljeno za ponovni zagon',reboot_deferred:'Odložen ponovni zagon',cancelled:'Preklicano',failed:'Napaka'};
    savedRepo=d.repo||'';
    const otaError={
      'Wi-Fi/time unavailable after setup':'Po zaprtju seje ni bilo povezave ali veljavne ure.',
      'setup reopened':'Zahteva preklicana zaradi ponovnega odprtja nastavitev.',
      'alarm safety window active':'Posodobitev preprečuje varnostno okno budilke.',
      'alarm started':'Posodobitev preklicana zaradi budilke.',
      'SHA-256 mismatch':'Preverjanje datoteke ni uspelo.',
      'HTTPS status failed':'Strežnik ni vrnil veljavnega odgovora.',
      'connector memory unavailable':'Premalo prostega pomnilnika. Poskusi pozneje.',
      'TLS memory unavailable':'Premalo prostega pomnilnika za varno povezavo. Poskusi pozneje.'
    };
    el('update').textContent=(ota[d.ota]||'Ni na voljo')+
      (d.available?' · Preverjena različica: '+d.available:'')+
      (d.otaError?' · '+(otaError[d.otaError]||d.otaError):'');
    otaAllowed=!!d.otaAllowed;otaStaged=d.otaStaged||'';otaPresent=!!d.ota;
    otaAuto=!!d.otaAuto;el('otaAutoStatus').textContent='Samodejne posodobitve: '+(otaAuto?'vklopljene':'izklopljene');
    el('otaAutoToggle').textContent=otaAuto?'Izklopi samodejne posodobitve':'Vklopi samodejne posodobitve';
    el('otaCancel').hidden=!otaStaged;
    el('otaIntent').textContent=d.otaStaged?
      (d.otaStaged==='install'?'Namestitev je pripravljena.':'Preverjanje je pripravljeno.')+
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
      ['Prosti RAM',d.ram+' KiB'],['Razlog zadnjega zagona',d.resetReason==null?'Ni podatka':String(d.resetReason)],['Immich',d.sync+' · med nastavitvami zaustavljen'],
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
    if(serviceBusy&&!mediaTracking)poll=setTimeout(()=>settings(),1000);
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
    displayBattery(null);
    mediaFile=null;
    serviceUncertain=true;
    el('feedback').textContent='Preveri povezavo in osveži stanje. Zahteva ne bo ponovljena.';
    if(operation==='anniversaryPreview'||operation==='anniversaryPreviewCancel')el('anniversaryPreviewResult').textContent='Zahteva ni potrjena. Osveži stanje; ne bo ponovljena.';
    if(operation==='soundDelete')el('ownDeleteResult').textContent='Izbrisa ni mogoče potrditi. Osveži seznam; zahteva ne bo ponovljena.';
    if(mediaTracking){el(mediaKind==='photo'?'memoryResult':'melodyResult').textContent='Povezava prekinjena. Preverjam stanje prenosa …';}
    else if(++retries<=6)poll=setTimeout(()=>settings(),1800);
  }finally{fetching=false;updateControls();if(initialized&&el('galleryPanel').open&&!galleryRequested&&!mediaTracking){galleryRequested=true;setTimeout(()=>readGallery(0),200);}}
}
el('anniversaryPreview').onclick=()=>settings({op:anniversaryPreviewQueued?'anniversaryPreviewCancel':'anniversaryPreview',confirm:'yes'});
el('memoryFile').onchange=()=>{if(el('memoryFile').files?.length)saveLocalBatch();};
el('melodyFile').onchange=()=>prepareAlarmSelection();
// A Blob/File is streamed by the phone, not expanded into JS or ESP RAM.
function sendMedia(file){
  return new Promise((resolve,reject)=>{
    const x=new XMLHttpRequest();
    x.open('POST','/media');
    x.timeout=125000;x.responseType='json';
    x.setRequestHeader('X-Session',token);
    x.setRequestHeader('Content-Type','application/octet-stream');
    x.upload.onprogress=e=>{
      if(e.lengthComputable){const p=Math.min(100,Math.floor(100*e.loaded/e.total));
        el(mediaKind==='photo'?'memoryResult':'melodyResult').textContent=p===100?'Datoteka poslana. Čakam potrditev ure …':'Telefon → ura · '+p+' %';
      }
    };
    x.onload=()=>x.status===200&&x.response?.token?resolve(x.response):reject(Error());
    x.onerror=x.ontimeout=x.onabort=()=>reject(Error());
    x.send(file);
  });
}
// Audio conversion happens exclusively on the phone. The clock still accepts
// only its existing canonical PCM WAV and never decodes compressed audio.
const alarmRate=22050,alarmBytes=2*1024*1024,alarmFrames=(alarmBytes-44)/2,alarmInputBytes=8*1024*1024;
async function canonicalAlarmWav(file){
  if(file.size<46||file.size>alarmBytes||file.size%2)return false;
  const h=new DataView(await file.slice(0,44).arrayBuffer());
  if(h.byteLength!==44)return false;
  return h.getUint32(0)===0x52494646&&h.getUint32(4,true)===file.size-8&&h.getUint32(8)===0x57415645&&h.getUint32(12)===0x666d7420&&h.getUint32(16,true)===16&&h.getUint32(20,true)===0x00010001&&h.getUint32(24,true)===alarmRate&&h.getUint32(28,true)===2*alarmRate&&h.getUint32(32,true)===0x00100002&&h.getUint32(36)===0x64617461&&h.getUint32(40,true)===file.size-44;
}
async function audioDuration(file){
  const url=URL.createObjectURL(file),a=document.createElement('audio');a.preload='metadata';
  try{return await new Promise((resolve,reject)=>{let timer=setTimeout(()=>reject(Error('Brskalnik ne more prebrati trajanja zvoka.')),7000);const clear=()=>clearTimeout(timer);a.onloadedmetadata=()=>{clear();resolve(a.duration);};a.onerror=()=>{clear();reject(Error('Ta oblika zvoka ni podprta v tem brskalniku.'));};a.src=url;});}
  finally{a.onloadedmetadata=a.onerror=null;a.removeAttribute('src');a.load();URL.revokeObjectURL(url);}
}
// Loaded only for AMR or when a native ISO BMFF audio decode fails.
// Same-origin immutable versioned asset, no CDN, worker or external service.
let amrModulePromise;
function amrModule(){
  if(!amrModulePromise){
    let timer;amrModulePromise=Promise.race([import('/amr-codec.js'),new Promise((_,reject)=>{timer=setTimeout(()=>reject(Error('Dekoderja AMR ni mogoče prebrati z ure.')),20000);})]).finally(()=>clearTimeout(timer)).catch(e=>{amrModulePromise=null;throw e;});
  }
  return amrModulePromise;
}
async function recorderAudio(file,Context){
  const mod=await amrModule();
  const maxFrames=Math.floor(alarmFrames/alarmRate*50);
  const decoded=await mod.decodeRecorderAmr(await file.arrayBuffer(),maxFrames);
  // One bounded mono buffer from 20ms frames, resampled by the phone.
  const length=Math.round(decoded.samples.length*alarmRate/decoded.sampleRate);
  if(length<1||length>alarmFrames)throw Error('Melodija je predolga.');
  const context=new Context(1,length,alarmRate),source=context.createBufferSource();
  const input=context.createBuffer(1,decoded.samples.length,decoded.sampleRate);
  input.copyToChannel(decoded.samples,0);source.buffer=input;source.connect(context.destination);source.start();
  return await context.startRendering();
}
async function convertAlarmWav(file){
  if(!file||file.size<1||file.size>alarmInputBytes)throw Error('Izberi zvočno datoteko do 8 MiB.');
  if(await canonicalAlarmWav(file))return file;
  const Context=window.OfflineAudioContext||window.webkitOfflineAudioContext;if(!Context)throw Error('Odpri stran v običajnem brskalniku, ki podpira pretvorbo zvoka.');
  const sig=new Uint8Array(await file.slice(0,12).arrayBuffer());
  const rawAMR=sig[0]===35&&sig[1]===33&&sig[2]===65&&sig[3]===77&&sig[4]===82;
  const isBMFF=sig.length>=12&&sig[4]===102&&sig[5]===116&&sig[6]===121&&sig[7]===112;
  let b;
  if(rawAMR){b=await recorderAudio(file,Context);}
  else{
    let duration;
    try{duration=await audioDuration(file);}catch(e){if(!isBMFF)throw e;}
    if(Number.isFinite(duration)&&duration>alarmFrames/alarmRate)throw Error('Melodija je predolga. Izberi oziroma skrajšaj zvok na največ 47 sekund.');
    if(Number.isFinite(duration)&&duration>0){
      // Native browser decode resamples to the exact target rate. Metadata
      // bounds memory before native decoding.
      const context=new Context(1,1,alarmRate);
      try{b=await context.decodeAudioData(await file.arrayBuffer());}catch{}
    }
    if(!b){if(isBMFF)b=await recorderAudio(file,Context);else throw Error('Datoteke ni mogoče dekodirati. Poskusi WAV, MP3, M4A, AAC, OGG, OPUS, FLAC, WebM, AMR ali 3GP.');}
  }
  if(!b||b.sampleRate!==alarmRate||b.length<1||b.length>alarmFrames||b.numberOfChannels<1||b.numberOfChannels>2)throw Error('Zvok ni mono/stereo ali presega največ 47 sekund.');
  const out=new ArrayBuffer(44+2*b.length),v=new DataView(out);v.setUint32(0,0x52494646);v.setUint32(4,out.byteLength-8,true);v.setUint32(8,0x57415645);v.setUint32(12,0x666d7420);v.setUint32(16,16,true);v.setUint16(20,1,true);v.setUint16(22,1,true);v.setUint32(24,alarmRate,true);v.setUint32(28,2*alarmRate,true);v.setUint16(32,2,true);v.setUint16(34,16,true);v.setUint32(36,0x64617461);v.setUint32(40,2*b.length,true);
  const left=b.getChannelData(0),right=b.numberOfChannels===2?b.getChannelData(1):null;
  for(let i=0;i<b.length;i++){let x=right?(left[i]+right[i])*.5:left[i];x=Number.isFinite(x)?Math.max(-1,Math.min(1,x)):0;v.setInt16(44+2*i,Math.round(x*(x<0?32768:32767)),true);}
  return new Blob([out],{type:'audio/wav'});
}
// Selection is conversion/preview only. No raw file or settings mutation
// reaches the clock until the user expressly saves the prepared WAV.
async function prepareAlarmSelection(){
  if(audioConverting||mediaTracking)return;
  stopSavedPreview();preparedAlarm=null;
  const player=el('melodyPreview');player.pause();player.removeAttribute('src');player.load();player.hidden=true;
  if(previewUrl)URL.revokeObjectURL(previewUrl);previewUrl='';
  const f=el('melodyFile').files?.[0];el('melodyResult').textContent='';
  if(!f){updateControls();return;}
  audioConverting=true;updateControls();el('melodyResult').textContent='Pripravljam zvok na telefonu …';
  try{
    const converted=await convertAlarmWav(f);if(!await canonicalAlarmWav(converted))throw Error('Pretvorba ni uspela.');
    if(el('melodyFile').files?.[0]!==f||sessionEnd&&Date.now()>=sessionEnd)throw Error('Seja je potekla. Odpri novo povezavo na uri.');
    previewUrl=URL.createObjectURL(converted);player.src=previewUrl;player.hidden=false;preparedAlarm=converted;
    el('melodyResult').textContent='Poslušaj predogled. Melodija še ni shranjena.';
    // Mobile browsers may refuse playback after asynchronous conversion. A
    // refusal leaves the native player available; it never triggers a save.
    try{player.play()?.catch(()=>{});}catch{}
  }catch(e){el('melodyResult').textContent=e?.message||'Zvoka ni mogoče pretvoriti.';}
  finally{audioConverting=false;updateControls();}
}
function alarmNameSlug(input){
  const title=input.trim().toLowerCase().normalize('NFC');
  if(!title)return '';
  const ordinary=title.normalize('NFD').replace(/[\u0300-\u036f]/g,'').replace(/[^a-z0-9_]+/g,'_');
  if(!/[čšž]/.test(title)&&!ordinary.startsWith('__u'))return ordinary.slice(0,16);
  let encoded='__u';
  for(const c of title){if(c==='č')encoded+='7';else if(c==='š')encoded+='8';else if(c==='ž')encoded+='9';else if(/[0789]/.test(c))encoded+='0'+c;else if(/[a-z1-6_]/.test(c))encoded+=c;else if(!encoded.endsWith('_'))encoded+='_';}
  return encoded.length<=18?encoded:null;
}
async function uploadMedia(kind){
  if(kind!=='wav'||audioConverting||!preparedAlarm||mediaTracking||!wavAllowed)return;
  const slug=alarmNameSlug(el('melodyName').value);
  if(slug===null){el('melodyResult').textContent='Ime je predolgo. Skrajšaj ga, da ohraniva šumnike.';return;}
  if(!slug){el('melodyResult').textContent='Vpiši ime melodije.';return;}
  if(sessionEnd&&Date.now()>=sessionEnd){el('melodyResult').textContent='Seja je potekla. Odpri novo povezavo na uri.';return;}
  if(!confirm('Shrani pripravljeno melodijo na uro?'))return;
  mediaFile=preparedAlarm;mediaKind=kind;mediaTracking=true;
  settings({op:'mediaBegin',kind,ext:'wav',slug,bytes:preparedAlarm.size,confirm:'yes'});
}
// Inspect dimensions before decoding: bound browser memory even for a
// small compressed image with a huge declared canvas.
// Use the original magic, not the Android MIME label (which may be empty).
async function originalFormat(file){
  const a=new Uint8Array(await file.slice(0,8).arrayBuffer());
  if(a[0]===255&&a[1]===216&&a[2]===255)return 'jpg';
  if(a.length===8&&a.every((v,i)=>v===[137,80,78,71,13,10,26,10][i]))return 'png';
  throw Error('Podprti sta sliki JPG in PNG. HEIC, WebP in druge oblike najprej izvozi kot JPG ali PNG.');
}
async function imageDimensions(file,ext){
  if(ext==='png'){const a=await file.slice(0,24).arrayBuffer();if(a.byteLength!==24)throw Error('PNG');const v=new DataView(a);return [v.getUint32(16),v.getUint32(20)];}
  // Jump over JPEG metadata, reading at most a 64 KiB window at a time.
  // APP segments (e.g. original EXIF/Ultra HDR) can span >256 KiB.
  let off=-1,a;async function bytes(p,n){if(p<0||p+n>file.size)throw Error('JPEG');if(off<0||p<off||p+n>off+a.length){off=p;a=new Uint8Array(await file.slice(p,Math.min(file.size,p+65536)).arrayBuffer());}return a.subarray(p-off,p-off+n);}
  let p=2,segments=0;while(p+4<=file.size&&segments++<4096){if((await bytes(p++,1))[0]!==255)throw Error('JPEG');let marker=(await bytes(p++,1))[0];while(marker===255&&segments++<4096)marker=(await bytes(p++,1))[0];if(marker===216||marker===217||marker===218||!marker)break;
    const len=await bytes(p,2),n=len[0]*256+len[1];if(n<2||p+n>file.size)break;
    if([192,193,194].includes(marker)){if(n<11)break;const x=await bytes(p,7);return [x[5]*256+x[6],x[3]*256+x[4]];}p+=n;}
  throw Error('Velikosti slike JPG ni mogoče prebrati.');
}
// The production Immich renderer uses PhotoResample.h and
// PhotoProcessingWorker.cpp, not the older desktop prepare_photos helper.
// Mirror its oriented-raster geometry, Q16 kernel, Q8 weights and RGB565
// rounding in the phone browser. No extra storage/heap work on the clock.
// A local original and Immich's edited JPEG preview may decode differently;
// only the compositing policy and resampler are identical.
function photoRound(value,num,den){return Math.floor((value*num+Math.floor(den/2))/den);}
function photoDecodeScale(width,height){
  for(let scale=8;scale>1;scale>>=1){
    const w=Math.ceil(width/scale),h=Math.ceil(height/scale);
    if(height>width?h>=240:w>=320&&h>=240)return scale;
  }return 1;
}
function photoFit(sw,sh){
  const portrait=sh>sw;let w=320,h=240,sx=0,sy=0,ex=sw,ey=sh;
  if(portrait)w=Math.min(320,photoRound(sw,240,sh));
  else if(sw*240>=sh*320)ex=Math.min(sw,photoRound(sh,320,240));
  else ey=Math.min(sh,photoRound(sw,240,320));
  if(!portrait){sx=Math.floor((sw-ex)/2);sy=Math.floor((sh-ey)/2);}
  return {portrait,w,h,x:Math.floor((320-w)/2),y:Math.floor((240-h)/2),sx,sy,ex,ey};
}
function photoAxisMap(size,start,extent,out){
  const map=[],one=65536,scale=photoRound(extent,one,out),support=Math.max(one,Math.min(2*one,scale));
  for(let output=0;output<out;output++){
    const center=Math.floor((2*output+1)*scale/2),last=Math.floor((center+support)/one);
    let base=Math.floor((center-support)/one);if(base+3<last)base=last-3;base=Math.max(0,base);
    const raw=[];let total=0;
    for(let i=0;i<4;i++){const distance=Math.abs((base+i)*one+32768-center),v=distance>=support?0:Math.floor((support-distance)*one/support);raw.push(v);total+=v;}
    const fallback=Math.min(size-1,start+Math.floor(output*extent/out));
    let taps=[],assigned=0;
    if(total)for(let i=0;i<4&&base+i<extent;i++){
      let weight=photoRound(raw[i],256,total);if(!weight)continue;weight=Math.min(weight,256-assigned);
      taps.push(Math.min(size-1,start+base+i),weight);assigned+=weight;
    }
    if(!taps.length)taps=[fallback,256];else taps[taps.length-1]+=256-assigned;
    map.push(taps);
  }return map;
}
function photoPack(r,g,b){return (r<<11)|(g<<5)|b;}
function photoBlend(src,base,stride,taps){
  let r=0,g=0,b=0;
  for(let i=0;i<taps.length;i+=2){const color=src[base+taps[i]*stride],weight=taps[i+1];r+=(color>>11)*weight;g+=((color>>5)&63)*weight;b+=(color&31)*weight;}
  return photoPack((r+128)>>8,(g+128)>>8,(b+128)>>8);
}
function photoResize565(src,sw,sh,sx,sy,ex,ey,w,h,xFirst){
  const xmap=photoAxisMap(sw,sx,ex,w),ymap=photoAxisMap(sh,sy,ey,h),out=new Uint16Array(w*h);
  if(xFirst){
    const rows=new Uint16Array(w*sh);
    for(let y=0;y<sh;y++)for(let x=0;x<w;x++)rows[y*w+x]=photoBlend(src,y*sw,1,xmap[x]);
    for(let y=0;y<h;y++)for(let x=0;x<w;x++)out[y*w+x]=photoBlend(rows,x,w,ymap[y]);
  }else{
    const rows=new Uint16Array(sw*h);
    for(let y=0;y<h;y++)for(let x=0;x<sw;x++)rows[y*sw+x]=photoBlend(src,x,sw,ymap[y]);
    for(let y=0;y<h;y++)for(let x=0;x<w;x++)out[y*w+x]=photoBlend(rows,y*sw,1,xmap[x]);
  }return out;
}
function composePhoto565(src,sw,sh){
  const fit=photoFit(sw,sh);let out;
  if(fit.portrait){
    // Identical 40x30 full-source point sampling and integer dim565.
    // The soft, low-resolution background is intentionally stretched,
    // just as the firmware; it fills all uncovered display pixels.
    const soft=new Uint16Array(40*30);
    for(let y=0;y<30;y++)for(let x=0;x<40;x++){
      const v=src[Math.floor(y*sh/30)*sw+Math.floor(x*sw/40)];
      soft[y*40+x]=photoPack(Math.floor((v>>11)*2/5),Math.floor(((v>>5)&63)*2/5),Math.floor((v&31)*2/5));
    }
    out=photoResize565(soft,40,30,0,0,40,30,320,240,false);
    if(fit.w){const front=photoResize565(src,sw,sh,fit.sx,fit.sy,fit.ex,fit.ey,fit.w,fit.h,true);
      for(let y=0;y<fit.h;y++)out.set(front.subarray(y*fit.w,(y+1)*fit.w),(fit.y+y)*320+fit.x);}
  }else out=photoResize565(src,sw,sh,fit.sx,fit.sy,fit.ex,fit.ey,320,240,true);
  return out;
}
function composeDisplayCanvas(img,width,height){
  // Match JPEGDEC's selected raster dimensions; the browser's image decoder
  // is different, so downsample the source locally without altering its File.
  const scale=photoDecodeScale(width,height),sw=Math.ceil(width/scale),sh=Math.ceil(height/scale);
  const raster=document.createElement('canvas');raster.width=sw;raster.height=sh;
  const g=raster.getContext('2d',{willReadFrequently:true});if(!g)throw Error('Pomanjšane slike ni mogoče pripraviti.');
  g.fillStyle='#fff';g.fillRect(0,0,sw,sh);g.imageSmoothingEnabled=true;g.imageSmoothingQuality='high';g.drawImage(img,0,0,sw,sh);
  const bytes=g.getImageData(0,0,sw,sh).data,src=new Uint16Array(sw*sh);
  for(let i=0,j=0;i<src.length;i++,j+=4)src[i]=photoPack(bytes[j]>>3,bytes[j+1]>>2,bytes[j+2]>>3);
  raster.width=raster.height=1;
  const pixels=composePhoto565(src,sw,sh),canvas=document.createElement('canvas');canvas.width=320;canvas.height=240;
  const out=canvas.getContext('2d');if(!out)throw Error('Pomanjšane slike ni mogoče pripraviti.');
  const result=out.createImageData(320,240);
  for(let i=0,j=0;i<pixels.length;i++,j+=4){const v=pixels[i],r=v>>11,g=(v>>5)&63,b=v&31;
    result.data[j]=(r<<3)|(r>>2);result.data[j+1]=(g<<2)|(g>>4);result.data[j+2]=(b<<3)|(b>>2);result.data[j+3]=255;}
  out.putImageData(result,0,0);return canvas;
}
async function displayFrame(file,ext){
  const [w,h]=await imageDimensions(file,ext);if(w<1||h<1||w>8192||h>8192||w*h>32000000)throw Error('Slika presega največ 8192 × 8192 oziroma 32 milijonov pik.');
  let img,url='';try{try{img=await createImageBitmap(file);}catch{url=URL.createObjectURL(file);img=await new Promise((resolve,reject)=>{const a=new Image();a.onload=()=>resolve(a);a.onerror=reject;a.src=url;});}
    const width=img.width||img.naturalWidth,height=img.height||img.naturalHeight;if(!width||!height||width*height>32000000)throw Error('Slika je prevelika.');
    const c=composeDisplayCanvas(img,width,height);
    let blob=await new Promise(resolve=>c.toBlob(resolve,'image/jpeg',.95));if(!blob||blob.size>128*1024)blob=await new Promise(resolve=>c.toBlob(resolve,'image/jpeg',.86));if(!blob||blob.size>128*1024)blob=await new Promise(resolve=>c.toBlob(resolve,'image/jpeg',.65));if(!blob||blob.size<46||blob.size>128*1024)throw Error('Pomanjšane slike ni mogoče pripraviti.');return blob;
  }finally{if(img?.close)img.close();if(url)URL.revokeObjectURL(url);}
}
function updateUploadSession(d){if(d?.token)token=d.token;if(Number.isFinite(d?.remaining)){sessionEnd=Date.now()+d.remaining*1000;canExtend=!!d.canExtend;sessionFinishing=!!d.finishing;sessionDisplay();}}
function mediaRejected(message){const e=Error(message);e.confirmed=true;return e;}
function knownImageRejection(ack){return ack&&!ack.busy&&typeof ack.result==='string'&&(/Izvirnik ni veljavna|Pomanjšana slika ni veljaven/.test(ack.result));}
async function prepareLocal(kind,file,ext,slot){
  const params=new URLSearchParams({op:'mediaBegin',kind,ext,bytes:file.size,confirm:'yes',...(slot===undefined?{}:{slot})});
  const d=await fetchJSON('/settings',{method:'POST',headers:{'X-Session':token,'Content-Type':'application/x-www-form-urlencoded'},body:params});
  if(typeof d.token!=='string')throw Error('prepare');token=d.token;
  if(!d.mediaReady){if(!d.busy&&typeof d.result==='string')throw mediaRejected(d.result);throw Error('prepare');}
  let ack;try{ack=await sendMedia(file);}catch{
    // Reconcile rather than repeat a raw request whose result may be lost.
    for(let i=0;i<3;i++){try{const p=await fetchJSON('/progress',{cache:'no-store'});if(!p.busy&&(knownImageRejection(p)||Number.isInteger(p.localSlot)&&p.localSlot>=0)){ack=p;break;}if(!p.busy)break;}catch{}await new Promise(r=>setTimeout(r,500));}
  }
  if(knownImageRejection(ack)){updateUploadSession(ack);throw mediaRejected(ack.result);}
  if(!ack||ack.busy||!ack.token||!Number.isInteger(ack.localSlot)||ack.localSlot<0||(slot!==undefined&&ack.localSlot!==slot))throw Error('ack');updateUploadSession(ack);return ack;
}
async function saveLocalBatch(){
  const files=Array.from(el('memoryFile').files||[]);if(!files.length)return;
  if(!localAllowed||fetching||mediaTracking||galleryLoading||serviceBusy){el('memoryFile').value='';return;}
  if(files.length>5){el('memoryResult').textContent='Izberi največ 5 slik naenkrat.';el('memoryFile').value='';return;}
  if(!confirm('Shrani '+files.length+' izvirnikov in zaslonske slike na uro?')){el('memoryFile').value='';return;}
  fetching=true;mediaTracking=true;mediaKind='photo';updateControls();let saved=0,stopped=false;const details=[];el('memoryBatchResult').textContent='';
  try{for(let i=0;i<files.length;i++){const file=files[i];let frame,ext;const label='Slika '+(i+1)+' · '+file.name;
    el('memoryResult').textContent='Pripravljam sliko '+(i+1)+' / '+files.length+' …';
    try{if(file.size<46||file.size>12*1024*1024)throw Error('Slika mora biti manjša od 12 MiB.');ext=await originalFormat(file);frame=await displayFrame(file,ext);}catch(e){details.push(label+': '+(e?.message||'Slike ni mogoče odpreti.'));continue;}
    let original;try{original=await prepareLocal('localOriginal',file,ext);if(original.localNeedsFrame)await prepareLocal('localFrame',frame,'jpg',original.localSlot);++saved;}
    catch(e){if(e?.confirmed){details.push(label+': '+(original?'Izvirnik ostaja na uri, pomanjšana slika ni shranjena. ': '')+e.message);continue;}details.push(label+': '+(original?'Izvirnik ostaja na uri. ':'')+'Potrditev prenosa manjka. Preveri stanje pred ponovnim poskusom.');if(i+1<files.length)details.push('Preostale slike ('+(files.length-i-1)+') niso bile poslane.');stopped=true;break;}
  }
  }finally{const summary='Shranjeno: '+saved+' / '+files.length+' spominov. '+(stopped?'':'Internet ni potreben.');el('memoryBatchResult').textContent=[summary,...details].join('\n');el('memoryResult').textContent=summary;fetching=false;mediaTracking=false;mediaKind='';el('memoryFile').value='';galleryRequested=true;await settings();el('galleryPanel').open=true;await readGallery(0,'prepared');}
}
el('memoryUpload').onclick=()=>el('memoryFile').click();
el('melodyUpload').onclick=()=>uploadMedia('wav');
el('alarmSave').onclick=()=>{
  const [hour,minute]=el('alarmTime').value.split(':').map(Number);
  let days=0;for(let i=0;i<7;i++)if(el('d'+i).checked)days|=1<<i;
  if(!days||!Number.isInteger(hour)||!Number.isInteger(minute))return;
  settings({op:'alarm',hour,minute,days,snooze:el('snooze').value,enabled:el('alarmEnabled').checked?1:0,confirm:'yes'});
};
function stopSavedPreview(){
  const pending=savedPreviewController;savedPreviewController=null;if(pending)pending.abort();savedPreviewLoading=false;
  const player=el('savedPreview');player.pause();player.removeAttribute('src');player.load();player.hidden=true;
  if(savedPreviewUrl)URL.revokeObjectURL(savedPreviewUrl);savedPreviewUrl='';
  el('savedPreviewStatus').textContent='';
}
async function previewSavedSound(){
  stopSavedPreview();const value=el('alarmSound').value;
  if(!value||audioConverting||mediaTracking||!token||sessionEnd&&Date.now()>=sessionEnd){updateControls();return;}
  el('melodyPreview').pause();const player=el('savedPreview');const [id,version]=value.split('|');
  const controller=new AbortController();savedPreviewController=controller;savedPreviewLoading=true;updateControls();
  const status=el('savedPreviewStatus');status.textContent='Pripravljam predogled …';
  const timer=setTimeout(()=>controller.abort(),60000);
  try{
    const reply=await fetch('/sound-preview',{method:'POST',headers:{'X-Session':token,'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams({id,version}),signal:controller.signal,cache:'no-store'});
    const size=Number(reply.headers.get('Content-Length'));if(!reply.ok||!/^audio\/wav(?:$|;)/i.test(reply.headers.get('Content-Type')||'')||!Number.isInteger(size)||size<46||size>2*1024*1024)throw Error();
    const blob=await reply.blob();if(blob.size!==size)throw Error();
    if(savedPreviewController!==controller||el('alarmSound').value!==value||sessionEnd&&Date.now()>=sessionEnd)return;
    savedPreviewUrl=URL.createObjectURL(blob);player.src=savedPreviewUrl;player.hidden=false;status.textContent='Predogled · izbira še ni shranjena.';
    try{player.play()?.catch(()=>{});}catch{}
  }catch{if(savedPreviewController===controller)status.textContent='Predogled ni na voljo. Izbira melodije ni spremenjena.';}
  finally{clearTimeout(timer);if(savedPreviewController===controller){savedPreviewController=null;savedPreviewLoading=false;updateControls();}}
}
function renderOwnSounds(rows,selectedId,selectedVersion,more){
  const list=el('ownSounds');list.replaceChildren();ownSoundButtons=[];
  for(const [id,version,name] of rows){
    if(!isOwnSound(id,version))continue;
    const row=document.createElement('div');row.className='ownSound';const title=document.createElement('strong');title.textContent=name;
    const text=document.createElement('span');text.className='ownSoundText';text.append(title);
    const selected=id===selectedId&&version===selectedVersion;if(selected){const badge=document.createElement('span');badge.textContent='Izbrana za budilko';text.append(badge);}
    const button=document.createElement('button');button.type='button';button.textContent='Izbriši';button.setAttribute('aria-label','Izbriši melodijo '+name);button.onclick=()=>{
      if(button.disabled||!isOwnSound(id,version)||!el('savedPreview').paused||!el('melodyPreview').paused)return;
      if(!confirm('Izbrišem melodijo »'+name+'« z ure?'+(selected?' Budilka bo preklopila na privzeto melodijo.':' Če je izbrana za budilko, bo ta preklopila na privzeto melodijo.')))return;
      stopSavedPreview();el('ownDeleteResult').textContent='Brišem …';settings({op:'soundDelete',id,version,confirm:'yes'});
    };row.append(text,button);list.append(row);ownSoundButtons.push(button);
  }
  el('ownSoundPrev').hidden=!soundPage;el('ownSoundNext').hidden=!more;
  el('ownSoundHint').textContent=soundScanning?'Berem melodije s kartice …':!ownSoundButtons.length?(more||soundPage?'Na tej strani ni lastnih melodij.':'Na uri ni lastnih melodij.'):!ownSoundAllowed?'Brisanje trenutno ni na voljo.':'Lastne melodije lahko odstraniš z ure.';
}
for(const player of [el('savedPreview'),el('melodyPreview')])for(const event of ['play','pause','ended'])player.addEventListener(event,updateControls);
el('ownSoundPrev').onclick=()=>settings({op:'soundsPage',page:soundPage-1});
el('ownSoundNext').onclick=()=>settings({op:'soundsPage',page:soundPage+1});
el('alarmSound').onchange=()=>{updateControls();previewSavedSound();};
el('soundPrev').onclick=()=>settings({op:'soundsPage',page:soundPage-1});
el('soundNext').onclick=()=>settings({op:'soundsPage',page:soundPage+1});
el('soundSave').onclick=()=>{const [id,version]=el('alarmSound').value.split('|');settings({op:'soundSelect',id,version,confirm:'yes'});};
el('brightnessSave').onclick=()=>settings({op:'brightness',value:el('brightness').value,confirm:'yes'});
function photos(op,index=0){
  settings({op,page:index,url:el('photoUrl').value.trim(),key:el('photoKey').value,album:el('album').value.trim()});
}
for(const id of ['albums','probe','photos'])el(id).onclick=()=>photos(id);
el('next').onclick=()=>photos('albums',page+1);
el('prev').onclick=()=>photos('albums',page-1);
el('choices').onchange=e=>el('album').value=e.target.value;
el('abort').onclick=()=>settings({op:'cancel'});
el('refresh').onclick=()=>{
  if(wifiFetching||fetching)return;
  if(mediaTracking){progress();return;}
  if(wifiUncertain||busy){wifiRetries=0;send();}
  else if(serviceUncertain||serviceBusy){retries=0;settings();}
  else send();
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
el('otaAutoToggle').onclick=()=>{if(confirm(otaAuto?'Izklopim samodejne posodobitve?':'Dovolim samodejno namestitev posebej odobrenih izdaj podnevi?'))settings({op:'otaAuto',enabled:otaAuto?'0':'1',confirm:'yes'});};
el('otaCancel').onclick=()=>settings({op:'otaCancel'});
el('auth').onchange=()=>el('tokenLabel').hidden=el('auth').value!=='replace';
el('ca').onchange=()=>el('pemLabel').hidden=el('ca').value!=='custom';
for(const op of ['ntfy','ntfyTest'])el(op).onclick=()=>settings({
  op,url:el('server').value.trim(),inbox:el('inbox').value.trim(),ack:el('ack').value.trim(),
  auth:el('auth').value,token:el('auth').value==='replace'?el('bearer').value:'',
  ca:el('ca').value,pem:el('ca').value==='custom'?el('pem').value.replace(/\r?\n/g,'|'):''
});
function sessionDisplay(){
  if(batteryReadAt&&Date.now()-batteryReadAt>20000)displayBattery(null);
  remaining=sessionEnd?Math.max(0,Math.ceil((sessionEnd-Date.now())/1000)):0;
  if(sessionEnd&&!remaining){el('melodyPreview').pause();if(savedPreviewController||savedPreviewUrl)stopSavedPreview();}
  if(sessionEnd){
    el('sessionTime').textContent=sessionFinishing?'Zaključujem prenos …':
      remaining?'Seja · '+Math.floor(remaining/60)+':'+String(remaining%60).padStart(2,'0'):'Seja je potekla. Odpri novo povezavo na uri.';
  }
  el('extendHint').hidden=remaining<1800;
  el('extend').title=remaining>=1800?'Podaljšanje je na voljo, ko ostane manj kot 30 minut.':'Podaljšaj sejo za 10 minut.';
  el('sessionNotice').hidden=!(sessionEnd&&remaining<=60&&remaining>0);
  el('sessionNoticeText').textContent=mediaTracking&&fetching?'Seja se med prenosom po potrebi samodejno podaljša.':canExtend?'Ostala je manj kot minuta.':'Počakaj, da se opravilo konča, ali odpri novo povezavo.';
  updateControls();
}
function applyProgress(d){
  if(!d||typeof d.token!=='string'||!d.token||typeof d.busy!=='boolean'||typeof d.result!=='string'||!Number.isInteger(d.remaining))throw Error();
  token=d.token;sessionEnd=Date.now()+d.remaining*1000;canExtend=!!d.canExtend;sessionFinishing=!!d.finishing;
  lastProgress=Date.now();
  displayBattery(d);
  // A page reopened after radio migration can reconcile a transfer already
  // admitted by the clock. Never re-send its bytes or the album mutation.
  if(d.busy&&(d.kind==='photo'||d.kind==='wav')){mediaTracking=true;mediaKind=d.kind;serviceBusy=serverServiceBusy=true;}
  if(mediaTracking){
    el('feedback').textContent='';
    const target=mediaKind==='photo'?'memoryResult':'melodyResult';
    const percent=(n)=>d.bytes?Math.min(100,Math.floor(100*(n||0)/d.bytes)):0;
    const steps={ready:'Čakam na datoteko …',receiving:'Telefon → ura · '+percent(d.received)+' %',
      wifi:'Fotografija je na uri. Ura se bo začasno odklopila in sama naložila spomin.',album:'Preverjam album Immich …',
      upload:'Ura → Immich · '+percent(d.sent)+' %',associate:'Dodajam v album …'};
    el(target).textContent=d.busy?(steps[d.stage]||d.result):
      d.kind===mediaKind&&d.result?d.result:'Prenos ni potrjen. Preveri album pred novim poskusom.';
    serviceUncertain=false;
    if(!d.busy){
      mediaTracking=false;serviceBusy=serverServiceBusy=false;mediaKind='';mediaFile=null;operation='';
      el('feedback').textContent='';
      // Wait until the current HTTP response is fully handled, then refresh settings.
      setTimeout(()=>settings(),400);
    }
  }else if(d.kind&&d.result&&!(d.kind==='wav'&&preparedAlarm&&!mediaTracking)){el(d.kind==='photo'?'memoryResult':'melodyResult').textContent=d.result;}
  sessionDisplay();
}
async function progress(extend=false){
  if(savedPreviewLoading)return;
  if(extend&&el('extend').disabled)return;
  if(audioConverting||galleryLoading||progressFetching||wifiFetching||fetching||busy)return;
  progressFetching=true;extensionInFlight=extend;const epoch=stateEpoch;updateControls();
  try{
    const opts={cache:'no-store'};
    if(extend)Object.assign(opts,{method:'POST',headers:{'X-Session':token}});
    const d=await fetchJSON(extend?'/extend':'/progress',opts);
    if(epoch===stateEpoch&&!fetching&&!wifiFetching)applyProgress(d);
  }catch{
    displayBattery(null);
    if(mediaTracking){el(mediaKind==='photo'?'memoryResult':'melodyResult').textContent='Ura nalaga spomin. Če je treba, se znova poveži z omrežjem ure. Prenosa ne ponavljaj.';}
    if(extend)el('sessionTime').textContent='Podaljšanje ni potrjeno. Preverjam …';
  }finally{progressFetching=extensionInFlight=false;updateControls();}
}
el('extend').onclick=el('extendNotice').onclick=()=>progress(true);
el('closeForm').onsubmit=e=>{if(mediaTracking){e.preventDefault();}else {el('melodyPreview').pause();stopSavedPreview();}};
window.addEventListener('pagehide',()=>{el('melodyPreview').pause();stopSavedPreview();});
el('copyAddress').onclick=()=>{
  const input=document.createElement('textarea');input.value='http://192.168.4.1/';
  input.style.position='fixed';input.style.opacity='0';document.body.appendChild(input);
  input.select();let ok=false;try{ok=document.execCommand('copy')}catch{}input.remove();
  el('copyResult').textContent=ok?'Naslov je kopiran. Odpri ga v brskalniku.':'V brskalnik vpiši http://192.168.4.1/';
};
setInterval(()=>{
  sessionDisplay();
  if(soundScanning&&!savedPreviewLoading&&!audioConverting&&!galleryLoading&&!busy&&!fetching&&!wifiFetching&&!progressFetching&&!mediaTracking&&!serviceBusy&&Date.now()-soundScanPoll>=3000){soundScanPoll=Date.now();settings();return;}
  // Keep the remaining time authoritative without continuously allocating
  // full settings JSON on the ESP; faster read-only polling during transfers.
  if((mediaTracking||(!canExtend&&remaining===1799)||Date.now()-lastProgress>=10000)&&(!sessionEnd||Date.now()<sessionEnd+300000))progress();
},1000);
updateControls();
send();
)JS";
