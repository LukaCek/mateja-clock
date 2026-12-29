#include "AlarmScreens.h"
#include "ClockUi.h"

#include <cstdio>

#include "HomeLogic.h"

namespace {

constexpr uint16_t kBackground = 0x1082;
constexpr uint16_t kPanel = 0x2104;
constexpr uint16_t kPanelRaised = 0x3186;
constexpr uint16_t kWarmWhite = 0xFF7B;
constexpr uint16_t kMuted = 0xAD55;
constexpr uint16_t kCoral = 0xEBAC;
constexpr uint16_t kCoralDark = 0xA9E8;
constexpr uint16_t kError = 0xF986;

// Draws a bold, high-contrast X centered over the given rect. Used to mark a
// control as physically disabled (hardware gate closed).
void drawDisabledX(Adafruit_GFX& display, const AlarmScreenRect& rect) {
  constexpr int16_t kThickness = 3;
  const int16_t left = rect.x + 9;
  const int16_t right = rect.x + rect.width - 9;
  const int16_t top = rect.y + 9;
  const int16_t bottom = rect.y + rect.height - 9;
  for (int16_t offset = 0; offset < kThickness; ++offset) {
    display.drawLine(left, top + offset, right, bottom + offset, kBackground);
    display.drawLine(left, bottom - offset, right, top - offset, kBackground);
  }
}

void setFont(U8G2_FOR_ADAFRUIT_GFX& text, const uint8_t* font,
             uint16_t color) {
  text.setFont(font);
  text.setFontMode(1);
  text.setForegroundColor(color);
}

void centeredText(U8G2_FOR_ADAFRUIT_GFX& text, const char* value,
                  int16_t centerX, int16_t baseline) {
  text.drawUTF8(centerX - text.getUTF8Width(value) / 2, baseline, value);
}

void drawButton(Adafruit_GFX& display, const AlarmScreenRect& rect,
                uint16_t fill, uint16_t border) {
  display.fillRoundRect(rect.x, rect.y, rect.width, rect.height, 8, fill);
  display.drawRoundRect(rect.x, rect.y, rect.width, rect.height, 8, border);
}

const char* daysSummary(uint8_t mask) {
  if (mask == 0x1F) return u8"Vsak delavnik";
  if (mask == 0x7F) return u8"Vsak dan";
  if (mask == 0x60) return u8"Vikend";
  return u8"Izbrani dnevi";
}

}

bool AlarmScreenRect::contains(int16_t pointX, int16_t pointY) const {
  return pointX >= x && pointY >= y && pointX < x + width &&
         pointY < y + height;
}

AlarmSettingsScreen::AlarmSettingsScreen(
    Adafruit_GFX& display, U8G2_FOR_ADAFRUIT_GFX& text)
    : display_(display),
      text_(text),
      edit_(),
      saveError_(false),
      hardwareAllowed_(true) {}

void AlarmSettingsScreen::beginEdit(const alarmclock::AlarmConfig& config) {
  edit_ = config;
  liveVolume_ = config.volume;
  details_ = false;
  saveError_ = false;
  repeatTarget_ = RepeatTarget::None;
}

const alarmclock::AlarmConfig& AlarmSettingsScreen::editConfig() const {
  return edit_;
}

alarmclock::AlarmConfig& AlarmSettingsScreen::editConfig() { return edit_; }

void AlarmSettingsScreen::setSaveError(bool error) { saveError_ = error; }

void AlarmSettingsScreen::setHardwareAllowed(bool allowed) {
  if (hardwareAllowed_ == allowed) return;
  hardwareAllowed_ = allowed;
  draw();
}

AlarmScreenRect AlarmSettingsScreen::backTarget() { return {0, 0, 48, 44}; }
AlarmScreenRect AlarmSettingsScreen::enabledTarget() {
  return {244, 8, 64, 32};
}
AlarmScreenRect AlarmSettingsScreen::hourMinusTarget() {
  return {18, 73, 44, 54};
}
AlarmScreenRect AlarmSettingsScreen::hourPlusTarget() {
  return {112, 73, 44, 54};
}
AlarmScreenRect AlarmSettingsScreen::minuteMinusTarget() {
  return {164, 73, 44, 54};
}
AlarmScreenRect AlarmSettingsScreen::minutePlusTarget() {
  return {258, 73, 44, 54};
}
AlarmScreenRect AlarmSettingsScreen::dayTarget(uint8_t day) {
  return {static_cast<int16_t>(9 + day * 44), 142, 38, 32};
}
AlarmScreenRect AlarmSettingsScreen::saveTarget() { return {80, 198, 160, 36}; }

void AlarmSettingsScreen::draw() {
  if (details_) { drawDetails(); return; }
  display_.fillScreen(clockui::background);
  display_.fillRect(0, 0, 320, 48, clockui::panel);

  display_.drawLine(30, 13, 18, 22, clockui::ink);
  display_.drawLine(18, 22, 30, 31, clockui::ink);
  display_.drawLine(18, 22, 38, 22, clockui::ink);
  setFont(text_, u8g2_font_helvB14_te, clockui::ink);
  text_.drawUTF8(54, 30, u8"Budilka");

  // Keep the existing back and enable targets untouched.
  for (int16_t i = -1; i <= 1; ++i) {
    display_.drawLine(195, 24 + i, 221, 24 + i, clockui::ink);
    display_.drawLine(208 + i, 11, 208 + i, 37, clockui::ink);
    display_.drawLine(199 + i, 15, 217 + i, 33, clockui::ink);
    display_.drawLine(199 + i, 33, 217 + i, 15, clockui::ink);
  }
  display_.fillCircle(208, 24, 10, clockui::ink);
  display_.fillCircle(208, 24, 5, clockui::panel);

  const AlarmScreenRect toggle = enabledTarget();
  display_.fillRoundRect(toggle.x, toggle.y, toggle.width, toggle.height, 16,
                         edit_.softwareEnabled ? clockui::rose : clockui::raised);
  display_.fillCircle(edit_.softwareEnabled ? toggle.x + 48 : toggle.x + 16,
                      toggle.y + 16, 12, clockui::ink);
  if (!hardwareAllowed_) {
    drawDisabledX(display_, toggle);
  }

  setFont(text_, u8g2_font_6x12_te, clockui::muted);
  text_.drawUTF8(18, 65, u8"URA");
  text_.drawUTF8(164, 65, u8"MINUTA");

  const AlarmScreenRect controls[] = {
      hourMinusTarget(), hourPlusTarget(), minuteMinusTarget(),
      minutePlusTarget()};
  for (uint8_t i = 0; i < 4; ++i) {
    drawButton(display_, controls[i], clockui::panel, clockui::raised);
  }
  setFont(text_, u8g2_font_helvB18_te, clockui::ink);
  centeredText(text_, "-", 40, 108);
  centeredText(text_, "+", 134, 108);
  centeredText(text_, "-", 186, 108);
  centeredText(text_, "+", 280, 108);

  char value[3];
  setFont(text_, u8g2_font_logisoso38_tf, clockui::ink);
  std::snprintf(value, sizeof(value), "%02u", static_cast<unsigned>(edit_.hour));
  centeredText(text_, value, 87, 117);
  std::snprintf(value, sizeof(value), "%02u",
                static_cast<unsigned>(edit_.minute));
  centeredText(text_, value, 233, 117);
  setFont(text_, u8g2_font_helvB18_te, clockui::muted);
  centeredText(text_, ":", 160, 111);

  const char* labels[] = {"P", "T", "S", u8"Č", "P", "S", "N"};
  for (uint8_t day = 0; day < 7; ++day) {
    const AlarmScreenRect target = dayTarget(day);
    const bool selected = (edit_.daysMask & (1U << day)) != 0;
    drawButton(display_, target, selected ? clockui::rose : clockui::panel,
               selected ? clockui::rose : clockui::raised);
    setFont(text_, u8g2_font_helvB12_te,
            selected ? clockui::background : clockui::muted);
    centeredText(text_, labels[day], target.x + target.width / 2, 165);
  }

  setFont(text_, u8g2_font_6x12_te, saveError_ ? kError : clockui::muted);
  const char* summary = saveError_ ? u8"Shranjevanje ni uspelo"
                                   : daysSummary(edit_.daysMask);
  centeredText(text_, summary, 160, 191);

  const AlarmScreenRect save = saveTarget();
  drawButton(display_, save, clockui::rose, clockui::border);
  setFont(text_, u8g2_font_helvB14_te, clockui::background);
  centeredText(text_, u8"Shrani", 160, 224);
  drawButton(display_, {246, 198, 66, 36}, clockui::raised, clockui::muted);
  setFont(text_, u8g2_font_helvB12_te, clockui::ink);
  centeredText(text_, u8"Več", 279, 222);
}

void AlarmSettingsScreen::setLiveVolume(uint8_t volume, bool redraw) {
  if (liveVolume_ == volume) return;
  liveVolume_ = volume;
  if (details_ && redraw) drawLiveVolumeValue();
}

void AlarmSettingsScreen::drawLiveVolumeValue() {
  // Clear just the old digits and progress bar inside the panel. Never repaint
  // the screen, title, snooze or save controls on a physical volume update.
  display_.fillRect(25,164,68,22,clockui::panel);
  char value[8]; std::snprintf(value,sizeof(value),"%u%%",unsigned(liveVolume_));
  setFont(text_,u8g2_font_helvB14_te,clockui::ink);text_.drawUTF8(30,180,value);
  // A narrow previous fill has a different corner radius from the track.
  // Clear the entire slot so no pixels survive subsequent live updates.
  display_.fillRect(95,167,187,12,clockui::panel);
  display_.fillRoundRect(95,167,187,12,6,clockui::raised);
  const int width=(187*liveVolume_+99)/100;
  if(width>0) display_.fillRoundRect(95,167,width,12,width<12?width/2:6,clockui::rose);
}

void AlarmSettingsScreen::drawDetails() {
  display_.fillScreen(clockui::background);
  display_.fillRect(0,0,320,48,clockui::panel);
  display_.drawLine(30,13,18,22,clockui::ink);
  display_.drawLine(18,22,30,31,clockui::ink);
  display_.drawLine(18,22,38,22,clockui::ink);
  setFont(text_,u8g2_font_helvB14_te,clockui::ink);
  text_.drawUTF8(54,30,u8"Budilka · več");
  setFont(text_,u8g2_font_helvR12_te,clockui::muted);
  centeredText(text_,u8"Dremež (min)",160,66);
  drawButton(display_,{18,78,56,48},clockui::panel,clockui::raised);
  drawButton(display_,{246,78,56,48},clockui::panel,clockui::raised);
  setFont(text_,u8g2_font_helvB18_te,clockui::ink);
  display_.fillRect(35,101,22,3,clockui::ink); centeredText(text_,"+",274,110);
  char value[8]; std::snprintf(value,sizeof(value),"%u",unsigned(edit_.snoozeMinutes));
  setFont(text_,u8g2_font_logisoso38_tf,clockui::ink); centeredText(text_,value,160,119);
  display_.fillRoundRect(18,140,284,48,8,clockui::panel);
  setFont(text_,u8g2_font_helvR12_te,clockui::muted);text_.drawUTF8(30,158,u8"Glasnost · vrtljivi gumb");
  drawLiveVolumeValue();
  const auto save=saveTarget();drawButton(display_,save,clockui::rose,clockui::border);
  setFont(text_,u8g2_font_helvB14_te,clockui::background);centeredText(text_,u8"Shrani",160,224);
  if(saveError_) {setFont(text_,u8g2_font_6x12_te,kError);centeredText(text_,u8"Napaka",280,221);}
}

AlarmSettingsScreen::Action AlarmSettingsScreen::handleTap(int16_t x,
                                                             int16_t y) {
  saveError_ = false;
  repeatTarget_ = RepeatTarget::None;
  if(details_) {
    if(backTarget().contains(x,y)) {details_=false;return Action::None;}
    if(AlarmScreenRect{18,78,56,48}.contains(x,y) && edit_.snoozeMinutes>1) --edit_.snoozeMinutes;
    if(AlarmScreenRect{246,78,56,48}.contains(x,y) && edit_.snoozeMinutes<60) ++edit_.snoozeMinutes;
    if(saveTarget().contains(x,y)) return Action::Save;
    return Action::None;
  }
  if (backTarget().contains(x, y)) return Action::Cancel;
  if (AlarmScreenRect{246,198,66,36}.contains(x,y)) {details_=true;return Action::None;}
  if (AlarmScreenRect{184, 0, 48, 48}.contains(x, y)) return Action::Settings;
  if (enabledTarget().contains(x, y)) {
    edit_.softwareEnabled = !edit_.softwareEnabled;
    return Action::None;
  }
  if (hourMinusTarget().contains(x, y)) {
    edit_.hour = (edit_.hour + 23) % 24;
    repeatTarget_ = RepeatTarget::HourMinus;
  } else if (hourPlusTarget().contains(x, y)) {
    edit_.hour = (edit_.hour + 1) % 24;
    repeatTarget_ = RepeatTarget::HourPlus;
  } else if (minuteMinusTarget().contains(x, y)) {
    edit_.minute = ((edit_.minute + 59) / 5 * 5) % 60;
    repeatTarget_ = RepeatTarget::MinuteMinus;
  } else if (minutePlusTarget().contains(x, y)) {
    edit_.minute = ((edit_.minute / 5 + 1) * 5) % 60;
    repeatTarget_ = RepeatTarget::MinutePlus;
  } else {
    for (uint8_t day = 0; day < 7; ++day) {
      if (dayTarget(day).contains(x, y)) {
        const uint8_t bit = static_cast<uint8_t>(1U << day);
        if ((edit_.daysMask & bit) != 0 && edit_.daysMask == bit) {
          saveError_ = true;
        } else {
          edit_.daysMask ^= bit;
        }
        return Action::None;
      }
    }
    if (saveTarget().contains(x, y)) return Action::Save;
  }
  return Action::None;
}

void AlarmSettingsScreen::startRepeatTracking(uint32_t nowMs) {
  if (repeatTarget_ != RepeatTarget::None) {
    repeatStartMs_ = nowMs;
    lastRepeatMs_ = nowMs;
  }
}

void AlarmSettingsScreen::checkRepeatStart(int16_t x, int16_t y,
                                            uint32_t nowMs) {
  if (details_ || repeatTarget_ != RepeatTarget::None) return;
  if (hourMinusTarget().contains(x, y)) {
    repeatTarget_ = RepeatTarget::HourMinus;
  } else if (hourPlusTarget().contains(x, y)) {
    repeatTarget_ = RepeatTarget::HourPlus;
  } else if (minuteMinusTarget().contains(x, y)) {
    repeatTarget_ = RepeatTarget::MinuteMinus;
  } else if (minutePlusTarget().contains(x, y)) {
    repeatTarget_ = RepeatTarget::MinutePlus;
  }
  if (repeatTarget_ != RepeatTarget::None) {
    repeatStartMs_ = nowMs;
    lastRepeatMs_ = nowMs;
  }
}

void AlarmSettingsScreen::handleRepeat(bool touchActive, int16_t x,
                                        int16_t y, uint32_t nowMs) {
  if (repeatTarget_ == RepeatTarget::None || !touchActive) {
    repeatTarget_ = RepeatTarget::None;
    return;
  }
  // Verify the finger is still over the same button area.
  bool stillOver = false;
  switch (repeatTarget_) {
    case RepeatTarget::HourMinus:   stillOver = hourMinusTarget().contains(x, y); break;
    case RepeatTarget::HourPlus:    stillOver = hourPlusTarget().contains(x, y); break;
    case RepeatTarget::MinuteMinus: stillOver = minuteMinusTarget().contains(x, y); break;
    case RepeatTarget::MinutePlus:  stillOver = minutePlusTarget().contains(x, y); break;
    default: break;
  }
  if (!stillOver) {
    repeatTarget_ = RepeatTarget::None;
    return;
  }
  if (nowMs - repeatStartMs_ < 450) return;  // initial delay
  if (nowMs - lastRepeatMs_ < 120) return;   // repeat interval
  lastRepeatMs_ = nowMs;
  applyRepeat();

  // Partial redraw: only update the changed number.
  char value[3];
  if (repeatTarget_ == RepeatTarget::HourMinus ||
      repeatTarget_ == RepeatTarget::HourPlus) {
    std::snprintf(value, sizeof(value), "%02u",
                  static_cast<unsigned>(edit_.hour));
    // The 38-pixel font rises above y=90; clear its whole slot.
    display_.fillRect(62, 73, 50, 57, clockui::background);
    setFont(text_, u8g2_font_logisoso38_tf, clockui::ink);
    centeredText(text_, value, 87, 117);
  } else {
    std::snprintf(value, sizeof(value), "%02u",
                  static_cast<unsigned>(edit_.minute));
    display_.fillRect(208, 73, 50, 57, clockui::background);
    setFont(text_, u8g2_font_logisoso38_tf, clockui::ink);
    centeredText(text_, value, 233, 117);
  }
}

void AlarmSettingsScreen::applyRepeat() {
  switch (repeatTarget_) {
    case RepeatTarget::HourMinus:   edit_.hour = (edit_.hour + 23) % 24; break;
    case RepeatTarget::HourPlus:    edit_.hour = (edit_.hour + 1) % 24; break;
    case RepeatTarget::MinuteMinus: edit_.minute = ((edit_.minute + 59) / 5 * 5) % 60; break;
    case RepeatTarget::MinutePlus:  edit_.minute = ((edit_.minute / 5 + 1) * 5) % 60; break;
    default: break;
  }
}

RingingScreen::RingingScreen(Adafruit_GFX& display,
                             U8G2_FOR_ADAFRUIT_GFX& text)
    : display_(display), text_(text) {}

AlarmScreenRect RingingScreen::snoozeTarget() { return {4, 148, 154, 88}; }
AlarmScreenRect RingingScreen::stopTarget() { return {162, 148, 154, 88}; }

void RingingScreen::draw(bool timeValid, int currentHour, int currentMinute,
                         uint8_t snoozeMinutes, void (*serviceAudio)()) {
  // Keep the existing screen layout. One full clear held the loop for longer
  // than the Tiny WAV DMA window; refill between synchronous display writes.
  for (int16_t y = 0; y < 240; y += 40) {
    display_.fillRect(0, y, 320, 40, 0x0841);
    serviceAudio();
  }
  display_.fillRoundRect(30, 16, 260, 34, 17, kPanel);
  setFont(text_, u8g2_font_helvB14_te, kWarmWhite);
  centeredText(text_, u8"Dobro jutro ♥", 160, 40);
  serviceAudio();

  timeKnown_ = false;
  refreshCurrentTime(timeValid, currentHour, currentMinute);
  serviceAudio();

  const AlarmScreenRect snooze = snoozeTarget();
  const AlarmScreenRect stop = stopTarget();
  drawButton(display_, snooze, kCoral, kCoralDark);
  serviceAudio();
  drawButton(display_, stop, kPanelRaised, kMuted);
  serviceAudio();

  char snoozeLabel[24];
  std::snprintf(snoozeLabel, sizeof(snoozeLabel), u8"Dremež +%u min",
                static_cast<unsigned>(snoozeMinutes));
  setFont(text_, u8g2_font_helvB12_te, kWarmWhite);
  centeredText(text_, snoozeLabel, snooze.x + snooze.width / 2, 202);
  centeredText(text_, u8"Ugasni", stop.x + stop.width / 2, 202);
}

void RingingScreen::refreshCurrentTime(bool timeValid, int currentHour,
                                       int currentMinute, bool redraw) {
  if (!redraw && timeKnown_ && displayedTimeValid_ == timeValid &&
      (!timeValid || (displayedHour_ == currentHour &&
                      displayedMinute_ == currentMinute))) {
    return;
  }
  // The Ringing screen has a uniform background, so this partial redraw does
  // not require restoring photo pixels.
  display_.fillRect(40, 55, 240, 78, 0x0841);
  char time[6];
  home::formatRingingTime(timeValid, currentHour, currentMinute, time,
                          sizeof(time));
  setFont(text_, u8g2_font_logisoso50_tf, kWarmWhite);
  centeredText(text_, time, 160, 126);
  timeKnown_ = true;
  displayedTimeValid_ = timeValid;
  displayedHour_ = currentHour;
  displayedMinute_ = currentMinute;
}

RingingScreen::Action RingingScreen::handleTap(int16_t x, int16_t y) const {
  if (snoozeTarget().contains(x, y)) return Action::Snooze;
  if (stopTarget().contains(x, y)) return Action::Stop;
  return Action::None;
}
