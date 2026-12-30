"""Browser compositing of synthetic raster pixels must match the production CYD resampler."""
from pathlib import Path
import shutil
import subprocess
import pytest

ROOT = Path(__file__).resolve().parents[1]

def test_browser_compositor_exact_rgb565_parity(tmp_path):
    if not shutil.which("node"):
        pytest.skip("Node is required for actual shipped browser JS")
    source=(ROOT/"include/PortalPage.h").read_text()
    helper=source[source.index("function photoRound("):source.index("function composeDisplayCanvas(")]
    node=tmp_path/"compose.js"
    node.write_text(helper+r"""
const [w,h]=process.argv.slice(2).map(Number);
const img=new Uint16Array(w*h);
for(let y=0;y<h;y++)for(let x=0;x<w;x++)img[y*w+x]=photoPack((x*7+y*13)%32,(x*11+y*3)%64,(x*17+y*5)%32);
const pixels=composePhoto565(img,w,h);
process.stdout.write(Buffer.from(pixels.buffer));
""")
    cpp=tmp_path/"compose.cpp"
    cpp.write_text(r'''
#include "PhotoResample.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <algorithm>
int main(int argc,char** argv){
 using namespace photo;
 const unsigned sw=atoi(argv[1]),sh=atoi(argv[2]);
 std::vector<uint16_t> src(sw*sh),output(320*240),background(40*30);
 for(unsigned y=0;y<sh;y++)for(unsigned x=0;x<sw;x++)src[y*sw+x]=pack565((x*7+y*13)%32,(x*11+y*3)%64,(x*17+y*5)%32);
 for(unsigned y=0;y<30;y++)for(unsigned x=0;x<40;x++){
  const auto v=src[(y*sh/30)*sw+x*sw/40];
  uint32_t r,g,b;unpack565(v,r,g,b);background[y*40+x]=pack565(r*2/5,g*2/5,b*2/5);
 }
 const auto fit=computeFit(sw,sh,320,240);
 for(unsigned y=0;y<240;y++){
  const bool row=!fit.portrait||(y>=fit.offsetY&&y<fit.offsetY+fit.foregroundHeight);
  Tap yt[kMaxTaps],byt[kMaxTaps];int ny=0;
  if(row)ny=buildAxisTaps(sh,fit.sourceStartY,fit.sourceExtentY,fit.portrait?fit.foregroundHeight:240,fit.portrait?y-fit.offsetY:y,yt);
  const int nby=buildAxisTaps(30,0,30,240,y,byt);
  uint16_t br[40];
  for(unsigned x=0;x<40;x++){Blend565 v;for(int i=0;i<nby;i++)v.add(background[byt[i].index*40+x],byt[i].weight);br[x]=v.value();}
  for(unsigned x=0;x<320;x++){
   const bool col=!fit.portrait||(x>=fit.offsetX&&x<fit.offsetX+fit.foregroundWidth);
   Tap xt[kMaxTaps];int nx=buildAxisTaps(40,0,40,320,x,xt);auto v=blend565(br,xt,nx);
   if(row&&col){nx=buildAxisTaps(sw,fit.sourceStartX,fit.sourceExtentX,fit.portrait?fit.foregroundWidth:320,fit.portrait?x-fit.offsetX:x,xt);Blend565 res;
    for(int i=0;i<ny;i++)res.add(blend565(src.data()+yt[i].index*sw,xt,nx),yt[i].weight);v=res.value();}
   output[y*320+x]=v;
  }
 }
 fwrite(output.data(),sizeof(uint16_t),output.size(),stdout);
}
''')
    binary=tmp_path/"compose"
    subprocess.run(["g++","-std=c++17","-O2","-I",str(ROOT/"include"),str(cpp),"-o",str(binary)],check=True)
    for w,h in [(120,240),(180,240),(239,240),(1,8192),(320,240),(241,241),(480,240),(400,300),(320,239),(8192,1),(17,11),(11,17)]:
        expected=subprocess.check_output([str(binary),str(w),str(h)])
        actual=subprocess.check_output(["node",str(node),str(w),str(h)])
        assert len(actual)==320*240*2
        assert actual==expected, f"RGB565 mismatch on {w}x{h}"
