from pathlib import Path
import subprocess
ROOT=Path(__file__).resolve().parents[1]

def test_exact_three_mount_attempts(tmp_path):
    src=tmp_path/'sd.cpp';src.write_text(r'''
#include <cassert>
#include "SdStartupRecovery.h"
int main(){using namespace sdstartup;
 for(unsigned mode=0;mode<4;++mode){unsigned calls=0,recovered=0,cleaned=0;uint32_t actual=0;
  const bool ok=mount(10000000,actual,[&](unsigned i,uint32_t hz){assert(i==++calls);assert(hz==(i==1?10000000:kFallbackHz));assert(recovered==i-1);return mode==i-1;},[&](uint32_t settle){assert(calls==recovered+1);assert(settle==(recovered==0?200:350));++recovered;},[&](){assert(calls==3);++cleaned;});
  assert(ok==(mode!=3));assert(calls==(mode==0?1:mode==1?2:3));assert(recovered==calls-1);assert(cleaned==(mode==3?1:0));assert(actual==(mode==0?10000000:kFallbackHz));
 }
 uint32_t hz=0;assert(mount(1000000,hz,[](unsigned i,uint32_t v){assert(v==1000000);return i==2;},[](uint32_t){},[](){}));
 assert(kRecoverySettleMs==200&&kFinalSettleMs==350&&kRecoveryBytes==64&&kRecoveryClockHz==250000);
}
''');exe=tmp_path/'sd';subprocess.run(['g++','-std=c++11','-I',str(ROOT/'include'),str(src),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)
    code=(ROOT/'src/PhotoService.cpp').read_text();start=code[code.index('PhotoService::StartResult PhotoService::begin'):code.index('bool PhotoService::reloadManifest')]
    assert 'SD.begin(pins::kSdChipSelect,sdSpi_,hz,"/sd",5,false)' in start
    assert start.index('cleanup();')<start.index('sdSpi_.end();')<start.index('delay(settleMs)')<start.index('sdSpi_.begin(',start.index('sdSpi_.end();'))
    assert 'sdSpi_.transfer(0xff)' in start and 'sdSpi_.endTransaction()' in start
    assert start.index('sdstartup::mount(')<start.index('recoverStorage != nullptr')
    assert 'SD.remove' not in start and 'SD.format' not in start
