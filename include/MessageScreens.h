#pragma once

#include <Adafruit_GFX.h>
#include <Arduino.h>
#include <U8g2_for_Adafruit_GFX.h>

#include "MessageService.h"
#include "TimeService.h"

// Popup overlay shown on the Home screen whenever a new unread message
// arrives. It stays until tapped, read elsewhere, or removed. The icon is
// modal only while Home is visible; alarms and sleep retain priority.
class MessagePopup {
 public:
  MessagePopup(Adafruit_GFX& display, U8G2_FOR_ADAFRUIT_GFX& text,
               const MessageService& store);

  // Shows the popup for the message at `messageIndex`.
  void show(std::size_t messageIndex);

  // Draws the popup if active. Must be called *after* HomeScreen::draw().
  void draw(uint32_t backgroundRevision);
  bool contains(int16_t x, int16_t y) const;

  // Only disappearance or a completed read invalidates an offered message.
  void update();
  // Offer newest boot unread once, then only newly accepted arrivals. A
  // newer arrival while active remains available on the following offer.
  bool offer();
  enum class Tap { None, Dismiss, Open };
  Tap takeTap(int16_t x,int16_t y,std::size_t& index);

  bool active() const { return active_; }
  void dismiss();
  std::size_t messageIndex() const;

 private:
  Adafruit_GFX& display_;
  U8G2_FOR_ADAFRUIT_GFX& text_;
  const MessageService& store_;
  bool active_ = false;
  char id_[messagelogic::kMaxIdBytes]{};
  uint32_t channel_ = 0, revision_ = 0;
  bool dirty_ = true;
  uint32_t offeredGeneration_=0;
  bool bootOfferChecked_=false;
  static constexpr int16_t kPopupWidth = 218;
  static constexpr int16_t kPopupHeight = 132;
};

// Scrollable list of recent messages (newest first). Returns an OpenDetail
// action when a row is tapped; Back when the status-bar region is tapped.
class MessagesListScreen {
 public:
  enum class Action { None, Back, OpenDetail };

  MessagesListScreen(Adafruit_GFX& display, U8G2_FOR_ADAFRUIT_GFX& text,
                     const MessageService& store, const TimeService& time);

  void draw();
  Action handleTap(int16_t x, int16_t y);

  // Index of the message the user tapped, valid only when handleTap
  // returns OpenDetail.
  std::size_t selectedIndex() const { return selectedIndex_; }

 private:
  Adafruit_GFX& display_;
  U8G2_FOR_ADAFRUIT_GFX& text_;
  const MessageService& store_;
  const TimeService& time_;
  std::size_t selectedIndex_ = 0;
  std::size_t scrollOffset_ = 0;
  static constexpr std::size_t kVisibleRows = 3;
  // The list may change while this image remains on the TFT. Resolve taps
  // against the identities actually drawn, never a later index ordering.
  struct VisibleMessage {char id[messagelogic::kMaxIdBytes]{};uint32_t channel=0;};
  VisibleMessage visible_[kVisibleRows]{};
  std::size_t visibleCount_=0;
  static constexpr int16_t kHeaderHeight = 38;
};

// Full-screen detail view of a single message. Returns Back when the
// "Zapri" button is tapped.
class MessageDetailScreen {
 public:
  enum class Action { None, Back };

  MessageDetailScreen(Adafruit_GFX& display, U8G2_FOR_ADAFRUIT_GFX& text,
                      MessageService& store, const TimeService& time);

  // Opens the message at `index` and marks it as read (persisting the
  // flag). No-op while another message is already open.
  void open(std::size_t index);
  void draw();
  Action handleTap(int16_t x, int16_t y);

 private:
  Adafruit_GFX& display_;
  U8G2_FOR_ADAFRUIT_GFX& text_;
  MessageService& store_;
  const TimeService& time_;
  char id_[messagelogic::kMaxIdBytes]{};
  uint32_t channel_ = 0;
  unsigned page_ = 0, pages_ = 1;
  bool opened_ = false;
};