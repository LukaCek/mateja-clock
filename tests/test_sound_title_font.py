"""Check actual embedded TFT font Unicode glyph table used by the sound settings screen."""
import ast,re
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def test_slovenian_sound_title_glyphs():
    src=(ROOT/'.pio/libdeps/cyd_tiny_wav_development/U8g2_for_Adafruit_GFX/src/u8g2_fonts.c').read_text(encoding='latin-1')
    literal=re.search(r'const uint8_t u8g2_font_helvR12_te\[\d+\].*?=\s*((?:"(?:\\.|[^"\\])*"\s*)+);',src,re.S).group(1)
    data=b''.join(ast.literal_eval('b'+x) for x in re.findall(r'"(?:\\.|[^"\\])*"',literal))
    def word(p):return int.from_bytes(data[p:p+2],'big')
    for char in 'čšžČŠŽ':
        code=ord(char);p=23+word(21);t=p
        while True:
            p+=word(t);high=word(t+2);t+=4
            if high>=code:break
        while word(p) not in (0,code):p+=data[p+2]
        assert word(p)==code and data[p+2]>3
    assert 'u8g2_font_helvR12_te' in (ROOT/'src/SoundSettingsScreen.cpp').read_text()
