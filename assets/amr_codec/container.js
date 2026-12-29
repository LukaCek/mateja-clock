// Mateja Clock: bounded AMR storage-frame preflight and simple ISO BMFF/3GP
// audio-track extraction. No network, no playlist/fragments/encryption.
// The OpenCORE decoder receives only validated single-channel AMR frames.
const nbMagic = new Uint8Array([35,33,65,77,82,10]);
const wbMagic = new Uint8Array([35,33,65,77,82,45,87,66,10]);
const NBS=[13,14,16,18,20,21,27,32,6,0,0,0,0,0,0,1];
const WBS=[18,24,33,37,41,47,51,59,61,6,0,0,0,0,1,1];
function invalid(){throw Error('Datoteka AMR ali 3GP ni veljavna oziroma ni podprta.');}
function tooLong(){throw Error('Melodija je predolga. Izberi oziroma skrajšaj zvok na največ 47 sekund.');}
function sameMagic(a,m){return a.length>=m.length&&m.every((x,i)=>a[i]===x);}
function countFrames(a,start,end,wb,max){
  let p=start,n=0; const sizes=wb?WBS:NBS;
  while(p<end){const toc=a[p],size=sizes[(toc>>3)&15];if((toc&0x83)||!size||size>end-p)invalid();p+=size;if(++n>max)tooLong();}
  if(!n)invalid();return n;
}
function extract3gp(a,maxFrames){
  const v=new DataView(a.buffer,a.byteOffset,a.byteLength);let boxCount=0;
  const u32=p=>v.getUint32(p), text=p=>String.fromCharCode(a[p],a[p+1],a[p+2],a[p+3]);
  function boxes(s,e){const out=[];while(s<e){
    if(++boxCount>512||e-s<8)invalid();let n=u32(s),h=8;const type=text(s+4);
    if(n===1){if(e-s<16||u32(s+8)!==0)invalid();n=u32(s+12);h=16;}
    if(!n)n=e-s;if(n<h||n>e-s)invalid();out.push({type,s:s+h,e:s+n});s+=n;
  }return out;}
  const one=(list,t,required=true)=>{const a=list.filter(b=>b.type===t);if(a.length>1||required&&a.length!==1)invalid();return a[0];};
  const inside=b=>boxes(b.s,b.e),root=boxes(0,a.length);
  one(root,'ftyp');if(root.some(b=>b.type==='moof'))invalid();
  const moov=one(root,'moov'),mdats=root.filter(b=>b.type==='mdat');if(!mdats.length)invalid();
  let selected=null;
  for(const trak of inside(moov).filter(b=>b.type==='trak')){
    const mdia=one(inside(trak),'mdia'),m=inside(mdia),hdlr=one(m,'hdlr');
    if(hdlr.e-hdlr.s<12||text(hdlr.s+8)!=='soun')continue;
    if(selected)invalid();
    const stbl=one(inside(one(m,'minf')),'stbl'),st=inside(stbl),stsd=one(st,'stsd');
    if(stsd.e-stsd.s<8||u32(stsd.s)!==0||u32(stsd.s+4)!==1)invalid();
    const entries=boxes(stsd.s+8,stsd.e);if(entries.length!==1)invalid();
    const entry=entries[0];if(entry.type!=='samr'&&entry.type!=='sawb')invalid();
    selected={st,wb:entry.type==='sawb'};
  }
  if(!selected)invalid();const {st,wb}=selected;
  const size=one(st,'stsz'),sc=one(st,'stsc'),co=one(st,'stco',false),co64=one(st,'co64',false);
  if(Boolean(co)===Boolean(co64))invalid();
  const table=co||co64, offsetWidth=co?4:8;
  function rows(b,width,count,max){if(b.e-b.s<8||u32(b.s)!==0||count<1||count>max||b.e-b.s!==8+width*count)invalid();}
  if(size.e-size.s<12||u32(size.s)!==0)invalid();
  const fixed=u32(size.s+4),sampleCount=u32(size.s+8);
  if(sampleCount>maxFrames)tooLong();
  if(!sampleCount||size.e-size.s!==12+(fixed?0:4*sampleCount))invalid();
  if(sc.e-sc.s<8||table.e-table.s<8)invalid();
  const nsc=u32(sc.s+4),chunks=u32(table.s+4);
  rows(sc,12,nsc,sampleCount);rows(table,offsetWidth,chunks,sampleCount);
  let entries=[];
  for(let i=0;i<nsc;i++){const p=sc.s+8+i*12,first=u32(p),per=u32(p+4),desc=u32(p+8);
    if(first<1||first>chunks||!per||per>sampleCount||desc!==1||(!i&&first!==1)||(i&&first<=entries[i-1].first))invalid();
    entries.push({first,per});
  }
  const spans=[];let sample=0,frames=0,total=0,k=0,lastEnd=0;
  for(let c=1;c<=chunks;c++){
    const p=table.s+8+(c-1)*offsetWidth;
    if(co64&&u32(p)!==0)invalid();let off=u32(p+(co64?4:0));
    if(c<1||off<lastEnd)invalid();
    if(k+1<entries.length&&entries[k+1].first===c)k++;
    for(let i=0;i<entries[k].per;i++){
      if(sample>=sampleCount)invalid();const n=fixed||u32(size.s+12+4*sample);sample++;
      // A sample can contain more than one 20ms frame; total duration remains bounded.
      if(n<1||n>61*maxFrames||off+n>a.length||!mdats.some(b=>off>=b.s&&off+n<=b.e))invalid();
      frames+=countFrames(a,off,off+n,wb,maxFrames-frames);total+=n;spans.push([off,n]);off+=n;
    }lastEnd=off;
  }
  if(sample!==sampleCount||!frames||total>61*maxFrames)invalid();
  const magic=wb?wbMagic:nbMagic,out=new Uint8Array(magic.length+total);out.set(magic);let p=magic.length;
  for(const [off,n] of spans){out.set(a.subarray(off,off+n),p);p+=n;}
  return {raw:out,frames,wb};
}
export async function decodeRecorderAmr(buffer, maxFrames){
  if(!(buffer instanceof ArrayBuffer)||buffer.byteLength<7||buffer.byteLength>8*1024*1024||!Number.isInteger(maxFrames)||maxFrames<1||maxFrames>2500)invalid();
  const a=new Uint8Array(buffer);let raw,frames,wb;
  if(sameMagic(a,nbMagic)||sameMagic(a,wbMagic)){
    wb=sameMagic(a,wbMagic);raw=a;frames=countFrames(a,wb?wbMagic.length:nbMagic.length,a.length,wb,maxFrames);
  }else ({raw,frames,wb}=extract3gp(a,maxFrames));
  const result=await decode(raw),rate=wb?16000:8000;
  if(result.sampleRate!==rate||result.channelData.length!==1||result.channelData[0].length!==frames*rate/50)invalid();
  return {samples:result.channelData[0],sampleRate:rate};
}
