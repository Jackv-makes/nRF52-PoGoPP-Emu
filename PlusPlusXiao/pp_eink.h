#pragma once
// 2.13" e-ink of the Heltec MeshPocket (board HT-n5262), used by
// pp_board_meshpocket.cpp only.
//
// Panel: WISEVAST 2.13", SSD1680 controller, 122 x 250 (source x gate). The
// init and refresh bytes are ported from Meshtastic's own driver for this
// exact panel (src/graphics/niche/Drivers/EInk/SSD16XX.cpp + LCMEN2R13ECC1),
// because Meshtastic wrote a panel-specific driver rather than using the
// stock SSD1680 path -- the OTP waveform is relied on and there is no soft
// start / temperature / VCOM setup. Pins come from the Meshtastic variant.h
// for this board (all RAW nRF GPIO, so the XIAO Arduino pin map is bypassed):
//
//   CS   P0.24 (raw 24)   DC  P0.31 (raw 31)   RES  P1.04 (raw 36)
//   BUSY P1.06 (raw 38)   SCLK P0.22 (raw 22)  MOSI P0.20 (raw 20)
//   (MISO unused; the panel is write-only)
//
// SPI is bit-banged on those raw pins: e-ink refresh takes ~1-2 s, so the
// wire speed is irrelevant and bit-banging avoids tying up an SPIM instance
// or fighting the variant's SPI1 definition. The long panel update (after
// command 0x20) is polled asynchronously across ticks so a full refresh does
// not block BLE servicing for two seconds.
//
// Logical drawing space is LANDSCAPE 250 x 122 (PP_EINK_W x PP_EINK_H); the
// driver rotates into the panel's native 122 x 250 RAM. If the image comes
// out rotated or mirrored on the glass, change PP_EINK_ROTATION (1 or 3) and
// reflash. If black and white are swapped, flip PP_EINK_BIT_WHITE.

#include <Arduino.h>
#include <stdint.h>
#include "pp_ui147.h"   // PPCanvas, PP_UI_* colours, ppUiDrawText/Width

// Raw nRF GPIO pin numbers (port * 32 + pin).
static constexpr uint32_t PP_EINK_PIN_CS   = 24;   // P0.24
static constexpr uint32_t PP_EINK_PIN_DC   = 31;   // P0.31
static constexpr uint32_t PP_EINK_PIN_RES  = 32 + 4; // P1.04 = 36
static constexpr uint32_t PP_EINK_PIN_BUSY = 32 + 6; // P1.06 = 38
static constexpr uint32_t PP_EINK_PIN_SCLK = 22;   // P0.22
static constexpr uint32_t PP_EINK_PIN_MOSI = 20;   // P0.20

// Native panel RAM. 16 bytes/row (122 padded to 128), 250 gate lines.
static constexpr int PP_EINK_NATIVE_W = 122;   // source columns
static constexpr int PP_EINK_NATIVE_H = 250;   // gate lines
static constexpr int PP_EINK_ROW_BYTES = 16;   // ((122 - 1) / 8) + 1
static constexpr int PP_EINK_BUF = PP_EINK_ROW_BYTES * PP_EINK_NATIVE_H; // 4000
// The panel's visible left edge is one byte in (driver's bufferOffsetX = 1).
static constexpr uint8_t PP_EINK_OFFSET_X = 1;

// Landscape logical canvas.
static constexpr int16_t PP_EINK_W = 250;
static constexpr int16_t PP_EINK_H = 122;

// 1 = landscape reading left-to-right; try 3 for the opposite landscape.
#ifndef PP_EINK_ROTATION
#define PP_EINK_ROTATION 1
#endif
// SSD1680 RAM bit convention here: 1 = white, 0 = black. Flip if inverted.
#ifndef PP_EINK_BIT_WHITE
#define PP_EINK_BIT_WHITE 1
#endif

class PPEink : public PPCanvas {
public:
  // Pins, hardware reset, first (full) image cleared to white. Leaves the
  // panel in deep sleep.
  void begin();

  // PPCanvas: draw into the in-RAM 1-bit buffer (landscape coords). Nothing
  // reaches the glass until refresh()/startRefresh().
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t colour) override;
  void blit(int16_t x, int16_t y, int16_t w, int16_t h, const uint16_t* px) override;

  void clear(bool white = true);   // whole buffer

  // Push the buffer to the glass. full = ghost-clearing full refresh (~2 s),
  // otherwise the faster differential refresh (~0.8 s). Blocking.
  void refresh(bool full);

  // Async: kick off a refresh and return at once; poll refreshBusy() each
  // tick and call finishRefresh() when it goes false. Only one at a time.
  void startRefresh(bool full);
  bool refreshBusy();        // true while the panel is still updating
  void finishRefresh();      // finalize (fast path) + deep sleep; call once

  bool updating() const { return _updating; }
  void sleep();              // deep sleep, preserve RAM

private:
  void busOutput();
  void writeByte(uint8_t b);
  void cmd(uint8_t c);
  void data(uint8_t d);
  void dataBuf(const uint8_t* p, size_t n);
  void resetPanel();
  bool waitReady(uint32_t timeoutMs);
  void configWindow(bool fast);
  void writeImage(uint8_t ramCmd);
  void setPixel(int16_t lx, int16_t ly, bool black);

  uint8_t _buf[PP_EINK_BUF];
  bool _updating = false;
  bool _updateFull = false;
  uint32_t _updateStart = 0;
  uint32_t _firstPollAt = 0;
};
