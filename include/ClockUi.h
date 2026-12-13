#pragma once

#include <Adafruit_GFX.h>
#include <U8g2_for_Adafruit_GFX.h>

namespace clockui {
// RGB565: graphite, warm ivory, dusty rose, muted sage.
constexpr uint16_t background = 0x10A3;
constexpr uint16_t panel = 0x2945;
constexpr uint16_t raised = 0x39C8;
constexpr uint16_t border = 0x4A49;
constexpr uint16_t ink = 0xF77C;
constexpr uint16_t muted = 0xBDF6;
constexpr uint16_t rose = 0xDC92;
constexpr uint16_t sage = 0xA5AC;

inline void font(U8G2_FOR_ADAFRUIT_GFX& t, const uint8_t* f,
                 uint16_t color = ink, uint16_t bg = background) {
  t.setFont(f);
  t.setFontMode(1);
  t.setForegroundColor(color);
  t.setBackgroundColor(bg);
}
inline void center(U8G2_FOR_ADAFRUIT_GFX& t, int x, int baseline, const char* s) {
  t.drawUTF8(x - t.getUTF8Width(s) / 2, baseline, s);
}
inline void heart(Adafruit_GFX& d, int x, int y, int r, uint16_t c = rose) {
  d.fillCircle(x-r, y, r, c);
  d.fillCircle(x+r, y, r, c);
  d.fillTriangle(x-2*r, y, x+2*r, y, x, y+3*r, c);
}
inline void arrow(Adafruit_GFX& d, int x, int y, bool right, uint16_t c = ink) {
  const int a = right ? -4 : 4;
  for (int i=0; i<2; ++i) {
    d.drawLine(x+a, y-6+i, x-a, y+i, c);
    d.drawLine(x-a, y+i, x+a, y+6+i, c);
  }
}
inline void envelope(Adafruit_GFX& d, int x, int y, uint16_t c = ink) {
  d.drawRoundRect(x, y, 22, 16, 3, c);
  d.drawLine(x+1,y+2,x+11,y+9,c);
  d.drawLine(x+20,y+2,x+11,y+9,c);
}
inline void button(Adafruit_GFX& d, int x,int y,int w,int h,
                   uint16_t color=panel) {
  d.fillRoundRect(x,y,w,h,8,color);
}
} // namespace clockui
