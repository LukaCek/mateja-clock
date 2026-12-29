import gzip, hashlib, subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def test_pinned_codec_asset():
    p=ROOT/'assets/amr_codec.js.gz'
    assert len(p.read_bytes())==106449
    assert hashlib.sha256(p.read_bytes()).hexdigest()=="00d5fc64e2cf22fafef81a0c0c6839132be498310b4b6ff27a0699e1982bc6a9"
    text=gzip.decompress(p.read_bytes()).decode()
    assert "export async function decodeRecorderAmr" in text
    assert "sourceforge.net" in (ROOT/'assets/amr_codec/README.md').read_text()
    assert "Apache License" in (ROOT/'assets/amr_codec/LICENSE').read_text()
def test_codec_exact_local_get(tmp_path):
    source=tmp_path/'route.cpp';exe=tmp_path/'route'
    source.write_text(r'''
#include <cassert>
#include <string>
#include "SetupPolicy.h"
int main(){
 using setupportal::Route;
 auto r=[](const char* path,const char* host,const char* tail){
    std::string h=std::string(path)+" HTTP/1.1\r\nHost: "+host+"\r\n"+tail+"\r\n";
    return setupportal::route(&h[0]);
 };
 assert(r("GET /amr-codec.js","192.168.4.1","")==Route::AudioCodec);
 assert(r("GET /amr-codec.js","192.168.4.1:80","")==Route::AudioCodec);
 assert(r("GET /amr-codec.js","example.invalid","")==Route::Redirect);
 assert(r("GET /amr-codec.js","192.168.4.1","Origin: http://example.invalid\r\n")==Route::Reject);
 assert(r("GET /amr-codec.js/","192.168.4.1","")==Route::Reject);
 assert(r("POST /amr-codec.js","192.168.4.1","")==Route::Reject);
 assert(r("GET /amr-codec.js","192.168.4.1","Content-Length: 1\r\n")==Route::Reject);
}
''')
    subprocess.run(['g++','-std=c++11','-I',str(ROOT/'include'),str(source),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
