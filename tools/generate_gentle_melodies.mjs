// Original compositions for Mateja Clock. No external samples or copyrighted melodies.
// Node.js: node tools/generate_gentle_melodies.mjs
import {mkdirSync,writeFileSync} from "node:fs";
import {resolve} from "node:path";
const designs=[
  {
    "id": "morning_dew",
    "name": "Jutranja rosa",
    "english": "Morning Dew",
    "kind": "piano",
    "bpm": 60,
    "root": 60,
    "chords": [
      [
        48,
        55,
        64,
        67
      ],
      [
        45,
        52,
        60,
        64
      ],
      [
        41,
        48,
        57,
        60
      ],
      [
        43,
        50,
        59,
        62
      ]
    ],
    "melody": [
      [
        72,
        76,
        79,
        76
      ],
      [
        72,
        69,
        76,
        74
      ],
      [
        69,
        72,
        77,
        76
      ],
      [
        74,
        71,
        67,
        72
      ]
    ],
    "description": "Mehak klavir, mirna melodija in topel akordni spremljevalni zvok."
  },
  {
    "id": "forest_dawn",
    "name": "Gozdno jutro",
    "english": "Forest Dawn",
    "kind": "forest",
    "bpm": 60,
    "root": 62,
    "chords": [
      [
        50,
        57,
        66,
        69
      ],
      [
        47,
        54,
        62,
        66
      ],
      [
        43,
        50,
        59,
        62
      ],
      [
        45,
        52,
        61,
        64
      ]
    ],
    "melody": [
      [
        74,
        78,
        81,
        78
      ],
      [
        74,
        71,
        78,
        76
      ],
      [
        71,
        74,
        79,
        78
      ],
      [
        76,
        73,
        69,
        74
      ]
    ],
    "description": "Nežna piščal in sintetični ptičji napevi, brez nenadnih glasnih klicev."
  },
  {
    "id": "sunrise_bells",
    "name": "Sončni vzhod",
    "english": "Sunrise Bells",
    "kind": "bells",
    "bpm": 60,
    "root": 65,
    "chords": [
      [
        53,
        60,
        69,
        72
      ],
      [
        50,
        57,
        65,
        69
      ],
      [
        46,
        53,
        62,
        65
      ],
      [
        48,
        55,
        64,
        67
      ]
    ],
    "melody": [
      [
        77,
        81,
        84,
        81
      ],
      [
        77,
        74,
        81,
        79
      ],
      [
        74,
        77,
        82,
        81
      ],
      [
        79,
        76,
        72,
        77
      ]
    ],
    "description": "Mehki stekleni zvončki, dolgi izzveni in nežna harmonija."
  },
  {
    "id": "quiet_meadow",
    "name": "Tihi travnik",
    "english": "Quiet Meadow",
    "kind": "flute",
    "bpm": 60,
    "root": 60,
    "chords": [
      [
        48,
        55,
        64,
        67
      ],
      [
        45,
        52,
        60,
        64
      ],
      [
        41,
        48,
        57,
        60
      ],
      [
        43,
        50,
        59,
        62
      ]
    ],
    "melody": [
      [
        67,
        72,
        76,
        74
      ],
      [
        72,
        69,
        67,
        69
      ],
      [
        72,
        76,
        77,
        76
      ],
      [
        74,
        71,
        67,
        72
      ]
    ],
    "description": "Zračna flavta s počasnim fraziranjem in toplim ozadjem."
  },
  {
    "id": "gentle_stream",
    "name": "Ob potočku",
    "english": "Gentle Stream",
    "kind": "harp",
    "bpm": 60,
    "root": 62,
    "chords": [
      [
        50,
        57,
        66,
        69
      ],
      [
        47,
        54,
        62,
        66
      ],
      [
        43,
        50,
        59,
        62
      ],
      [
        45,
        52,
        61,
        64
      ]
    ],
    "melody": [
      [
        69,
        74,
        78,
        76
      ],
      [
        71,
        74,
        78,
        74
      ],
      [
        69,
        71,
        74,
        78
      ],
      [
        76,
        73,
        69,
        74
      ]
    ],
    "description": "Mehka harfa in tiho tekoče arpeggio, navdihnjeno z naravo."
  }
];
function generate(design) {
  const sr=22050, seconds=16, N=sr*seconds, out=new Float64Array(N), tau=2*Math.PI;
  const hz=m=>440*Math.pow(2,(m-69)/12);
  const smooth=x=>{x=Math.max(0,Math.min(1,x));return x*x*(3-2*x)};
  function note(m,start,dur,amp,kind){
    const f=hz(m),offset=Math.floor(start*sr),count=Math.min(N-offset,Math.ceil(dur*sr));
    for(let i=0;i<count;i++){
      const t=i/sr, phase=tau*f*t, fade=smooth((dur-t)/Math.min(.22,dur*.32));
      let env=0,s=0;
      if(kind==="pad"){
        env=smooth(t/.35)*fade;
        s=.83*Math.sin(phase)+.12*Math.sin(2*phase)+.035*Math.sin(3*phase)+.045*Math.sin(phase*1.003);
      }else if(kind==="piano"){
        env=smooth(t/.038)*Math.exp(-t/1.05)*fade;
        s=.76*Math.sin(phase)+.17*Math.exp(-t/.58)*Math.sin(2.001*phase)+.06*Math.exp(-t/.26)*Math.sin(3.006*phase)+.025*Math.exp(-t/.15)*Math.sin(4.012*phase);
      }else if(kind==="bells"){
        env=smooth(t/.065)*Math.exp(-t/1.15)*fade;
        s=.77*Math.sin(phase)+.14*Math.exp(-t/.62)*Math.sin(2.005*phase)+.065*Math.exp(-t/.28)*Math.sin(2.76*phase)+.025*Math.exp(-t/.18)*Math.sin(4.07*phase);
      }else if(kind==="harp"){
        env=smooth(t/.027)*Math.exp(-t/.77)*fade;
        s=.76*Math.sin(phase)+.18*Math.exp(-t/.42)*Math.sin(2*phase)+.055*Math.exp(-t/.23)*Math.sin(3*phase);
      }else{
        env=smooth(t/.16)*fade;
        const ph=phase+.13*Math.sin(tau*4.8*t)*smooth(t/.35);
        s=.88*Math.sin(ph)+.095*Math.sin(2*ph)+.035*Math.sin(3*ph);
      }
      out[offset+i]+=amp*env*s;
    }
  }
  for(let b=0;b<4;b++){
    let chord=design.chords[b],mel=design.melody[b],start=b*4;
    for(let j=0;j<chord.length;j++)note(chord[j],start+.08*j,3.8-.08*j,j===0?.12:.045,"pad");
    if(design.kind==="harp"){
      for(let j=0;j<8;j++)note(chord[[0,2,1,3,2,1,3,2][j]]+12,start+.5*j,1.18,.11*(j%2?.8:1),"harp");
    }
    const times=design.kind==="flute"||design.kind==="forest"?[.12,1.18,2.1,3.1]:[.08,1.12,2.04,3.02];
    for(let j=0;j<4;j++)note(mel[j],start+times[j],Math.min(design.kind==="flute"||design.kind==="forest"?1.05:1.75,16-start-times[j]-.1),.23*(j===0?1:.86),design.kind==="forest"?"flute":design.kind);
  }
  if(design.kind==="forest"){
    for(const start of [2.7,6.45,10.65,14.2]){
      for(let k=0;k<2;k++){
        const s=start+k*.32, dur=.24, n=Math.floor(dur*sr),o=Math.floor(s*sr);
        const f0=k===0?1020:1300, delta=k===0?470:-340;
        for(let i=0;i<n&&o+i<N;i++){const t=i/sr,u=t/dur,phase=tau*(f0*t+delta*t*t/(2*dur));out[o+i]+=.033*Math.pow(Math.sin(Math.PI*u),2)*Math.sin(phase);}
      }
    }
  }
  const dry=out.slice();
  for(const [delay,gain] of [[.073,.10],[.137,.075],[.223,.048],[.317,.026]]){
    const k=Math.round(delay*sr);for(let i=k;i<N;i++)out[i]+=dry[i-k]*gain;
  }
  let sum=0,peak=0;
  for(let i=0;i<N;i++){
    const t=i/sr;out[i]*=(.30+.70*smooth(t/5))*smooth(t/.32)*smooth((seconds-t)/.55);
    peak=Math.max(peak,Math.abs(out[i]));sum+=out[i]*out[i];
  }
  const scale=Math.min(.033/Math.sqrt(sum/N),.28/peak);
  const bytes=new Uint8Array(44+N*2), dv=new DataView(bytes.buffer);
  const str=(o,s)=>{for(let i=0;i<s.length;i++)bytes[o+i]=s.charCodeAt(i)};
  str(0,"RIFF");dv.setUint32(4,bytes.length-8,true);str(8,"WAVE");str(12,"fmt ");dv.setUint32(16,16,true);dv.setUint16(20,1,true);dv.setUint16(22,1,true);dv.setUint32(24,sr,true);dv.setUint32(28,sr*2,true);dv.setUint16(32,2,true);dv.setUint16(34,16,true);str(36,"data");dv.setUint32(40,N*2,true);
  let p=0,r=0,clipped=0,first=0;for(let i=0;i<N;i++){const x=Math.round(out[i]*scale*32767);if(Math.abs(x)>=32767)clipped++;dv.setInt16(44+2*i,x,true);p=Math.max(p,Math.abs(x)/32768);r+=(x/32768)**2;if(i<sr)first+=(x/32768)**2}
  if(clipped||dv.getUint32(24,true)!==22050||dv.getUint32(40,true)!==N*2||dv.getInt16(44,true)!==0||dv.getInt16(bytes.length-2,true)!==0)throw Error("WAV validation failed");
  return {bytes,stats:{duration_seconds:seconds,sample_rate:sr,channels:1,bit_depth:16,bytes:bytes.length,peak_dbfs:+(20*Math.log10(p)).toFixed(2),rms_dbfs:+(10*Math.log10(r/N)).toFixed(2),first_second_rms_dbfs:+(10*Math.log10(first/sr)).toFixed(2),clipped_samples:clipped}};
}
const dir=resolve("assets/sd/audio/melodies");mkdirSync(dir,{recursive:true});for(const design of designs){const {bytes,stats}=generate(design);writeFileSync(resolve(dir,design.id+".wav"),bytes);console.log(design.id,stats);}
