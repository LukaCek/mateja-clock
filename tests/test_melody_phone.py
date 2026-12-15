"""Run the shipped phone JS against rotating session tokens (no real hardware)."""
from pathlib import Path
import shutil
import subprocess
import pytest

ROOT = Path(__file__).resolve().parents[1]


@pytest.mark.skipif(not shutil.which('node'), reason='requires node')
def test_phone_upload(tmp_path):
    js = (ROOT / 'include/PortalPage.h').read_text().split('R"JS(')[1].split(')JS"')[0]
    script = tmp_path / 'phone.cjs'
    script.write_text(r'''
const assert = require('node:assert/strict');
const nodes = {};
global.document = {getElementById(id){return nodes[id] ??= {
  options:[], add(o){this.options.push(o)}, replaceChildren(){this.options=[]}
}}};
global.Option = function(name,value){return {name,value}};
''' + js.rsplit('send();', 1)[0] + r'''
const data = require('fs').readFileSync('assets/sd/audio/melodies/morning_dew.wav');
let offset=0, seq=0, finished=false;
token='t0';
settings=()=>{};
fetch=async (url,opts)=>{
  assert.equal(url,'/settings');
  assert.equal(opts.headers['X-Session'],'t'+seq);
  const p=new URLSearchParams(opts.body);
  switch(p.get('op')){
    case 'melodyBegin':
      assert.equal(p.get('id'),'1');
      assert.equal(Number(p.get('crc')),0xcae86c80);
      assert.equal(Number(p.get('bytes')),data.length);
      break;
    case 'melodyChunk': {
      assert.equal(Number(p.get('offset')),offset);
      const chunk=Buffer.from(p.get('data'),'hex');
      assert.ok(chunk.length>0 && chunk.length<=1536);
      assert.deepEqual(chunk,data.subarray(offset,offset+chunk.length));
      offset+=chunk.length;
      break;
    }
    case 'melodyFinish': assert.equal(offset,data.length);finished=true;break;
    default: assert.fail(p.get('op'));
  }
  return {ok:true,json:async()=>({token:'t'+(++seq),result:'Nastavitve so shranjene.',
    melodyOffset:offset,melodyUploading:!finished,melodyMask:finished?3:1})};
};
const state={sd:true,melodyMask:1,melodyId:0};
drawMelodies(state);
assert.equal(el('melodyChoice').value,'0');
assert.equal(el('melodyTarget').options[0].value,'6');
el('melodyTarget').value='1';
el('melodyFile').files=[{size:data.length,arrayBuffer:async()=>data}];
el('melodyUpload').onclick().then(()=>{
  assert.ok(finished,el('melodyProgress').textContent);
  assert.equal(seq,462);
  assert.equal(token,'t462');
  drawMelodies({...state,melodyMask:63});
  assert.equal(el('melodyChoice').options.length,6);
  assert.equal(el('melodyChoice').value,'0');
  assert.equal(el('melodyTarget').options.length,3);
  assert.equal(el('otaMelodies').hidden,true);
});
''')
    subprocess.run(['node', script], cwd=ROOT, check=True, timeout=15)
