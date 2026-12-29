#!/usr/bin/env python3
"""Compile exact SetupPortal local renderer bodies without ESP Wi-Fi backend."""
import pathlib, sys, shutil, subprocess
from PIL import Image
source = pathlib.Path(sys.argv[1]).read_text()
def section(start,end):
    return source[source.index(start):source.index(end,source.index(start))]
# Only pure renderer code; helpers/entry points are copied exactly at build
# time, not reimplemented. The class declaration is the production header.
render = section('void SetupPortal::menu(', 'bool SetupPortal::request(')
helpers = section('void label(', '// The SDK callback')
prefix = '#include "SetupPortal.h"\n#include "ClockUi.h"\n#include <cstdio>\nnamespace {\nconstexpr uint16_t bg=clockui::background, warm=clockui::ink, coral=clockui::rose;\n'
# AP screen: exact firmware draw calls; use dummy password and a valid
# version-4 ECC-M QR fixture from qrencode when available (not ESP's encoder).
wait = section('        d.fillScreen(bg);\n        label(t, "Pripravljam povezavo', '      }\n      break;')
active = section('    d.fillScreen(bg);\n    label(t, "Poveži telefon"', '    char wifi[80];')
paint = section('Adafruit_GFX* qrDisplay', 'bool startAp(')
generated = prefix+helpers+'\n}\n'+render
generated += '\nvoid renderPhoneWait(Adafruit_GFX& d,U8G2_FOR_ADAFRUIT_GFX& t){'+wait+'}\n'
if shutil.which('qrencode'):
    dst = pathlib.Path(sys.argv[2]).with_name('fixture-qr.png')
    password = 'EXAMPLEONLY12345'
    subprocess.run(['qrencode','-o',str(dst),'-s','1','-l','M','-v','4','-m','0','WIFI:T:WPA;S:MatejaClock-Setup;P:'+password+';;'],check=True)
    with Image.open(dst) as im:
        im=im.convert('L')
        assert im.width==33 and im.height==33
        matrix=','.join('1' if x<128 else '0' for x in im.getdata())
    generated += '\nnamespace {\nstruct TestQr { int n; const uint8_t* bits; }; using esp_qrcode_handle_t=TestQr*;\n'
    generated += 'int esp_qrcode_get_size(TestQr* q){return q->n;} bool esp_qrcode_get_module(TestQr* q,int x,int y){return q->bits[y*q->n+x];}\n'
    generated += 'constexpr uint8_t qrBits[] = {'+matrix+'};\n'+paint+'\n}\n'
    generated += 'bool renderPhoneActive(Adafruit_GFX& d,U8G2_FOR_ADAFRUIT_GFX& t){ constexpr char ssid[]="MatejaClock-Setup"; struct {char password[17];} ap{"'+password+'"};'+active
    generated += 'TestQr fixture{33,qrBits};qrDisplay=&d;paintQr(&fixture);qrDisplay=nullptr;d.fillRect(188,151,118,34,bg);label(t,"05:00",246,176);return true;}\n'
else:
    generated += '\nbool renderPhoneActive(Adafruit_GFX&,U8G2_FOR_ADAFRUIT_GFX&){return false;}\n'
pathlib.Path(sys.argv[2]).write_text(generated)
