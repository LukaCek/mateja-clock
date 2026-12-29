"""Streaming original validators (actual firmware header) on synthetic fixtures."""
from pathlib import Path
import subprocess, io, struct
from PIL import Image
ROOT=Path(__file__).resolve().parents[1]

def test_original_jpeg_png_structures(tmp_path):
    im=Image.new('RGB',(640,480),(45,133,166))
    def encoded(fmt,**kw):
        b=io.BytesIO();im.save(b,fmt,**kw);return b.getvalue()
    base=encoded('JPEG'); prog=encoded('JPEG',progressive=True,exif=b'Exif\x00\x00'+bytes(64))
    # JPEG EOI precedes an opaque synthetic ISO BMFF ftyp/trailer.
    motion=base+struct.pack('>I4s4sI',16,b'ftyp',b'mp42',0)+b'synthetic motion bytes'
    # Metadata with an embedded fake EOI must not be confused for primary EOI.
    app=b'\xff\xe1'+struct.pack('>H',10)+b'abc\xff\xd9xyz'
    extra=base[:2]+app+base[2:]
    png=encoded('PNG'); corrupt=bytearray(png);corrupt[-1]^=1
    fixtures=[(base,'jpg',1),(prog,'jpg',1),(motion,'jpg',1),(extra,'jpg',1),(base[:-2],'jpg',0),(extra[:-2],'jpg',0),(b'\xff\xd8\xff'+bytes(50)+b'\xff\xd9','jpg',0),(base[:2]+b'\xff\xe1\xff\xff'+base[2:],'jpg',0),(png,'png',1),(png[:-5],'png',0),(bytes(corrupt),'png',0),(png+b'junk','png',0),(base,'png',0)]
    # Every boundary from one byte to the real transfer-sized chunk.
    p=tmp_path/'check.cpp';p.write_text(r'''
#include "OriginalImageValidation.h"
#include <cassert>
#include <fstream>
#include <iterator>
#include <vector>
#include <algorithm>
int main(int argc,char** argv){assert(argc==4);std::ifstream f(argv[1],std::ios::binary);std::vector<uint8_t> v((std::istreambuf_iterator<char>(f)),{});for(size_t step:{1U,7U,127U,2048U}){originalimage::Validator check;check.reset(*argv[2]=='j'?originalimage::Validator::Kind::Jpeg:originalimage::Validator::Kind::Png);for(size_t off=0;off<v.size();off+=step)check.consume(v.data()+off,std::min(step,v.size()-off));assert(check.valid()==(*argv[3]=='1'));}}
''')
    exe=tmp_path/'check';subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-I',str(ROOT/'include'),str(p),'-o',str(exe)],check=True)
    for i,(data,ext,ok) in enumerate(fixtures):
        file=tmp_path/f'{i}.{ext}';file.write_bytes(data);subprocess.run([str(exe),str(file),ext,str(ok)],check=True)
