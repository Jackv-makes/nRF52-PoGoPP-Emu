#ifdef PP_BOARD_MESHPOCKET
#include "pp_eink.h"
#include <nrf_gpio.h>
#include <string.h>

// ---- bit-banged SPI on raw GPIO (MODE0, MSB first) ----

void PPEink::busOutput()
{
  nrf_gpio_cfg_output(PP_EINK_PIN_CS);
  nrf_gpio_cfg_output(PP_EINK_PIN_DC);
  nrf_gpio_cfg_output(PP_EINK_PIN_SCLK);
  nrf_gpio_cfg_output(PP_EINK_PIN_MOSI);
  nrf_gpio_cfg_output(PP_EINK_PIN_RES);
  nrf_gpio_cfg_input(PP_EINK_PIN_BUSY, NRF_GPIO_PIN_NOPULL);
  nrf_gpio_pin_set(PP_EINK_PIN_CS);    // idle high
  nrf_gpio_pin_set(PP_EINK_PIN_DC);
  nrf_gpio_pin_clear(PP_EINK_PIN_SCLK);
}

void PPEink::writeByte(uint8_t b)
{
  for (int i = 7; i >= 0; --i) {
    if ((b >> i) & 1) nrf_gpio_pin_set(PP_EINK_PIN_MOSI);
    else              nrf_gpio_pin_clear(PP_EINK_PIN_MOSI);
    nrf_gpio_pin_set(PP_EINK_PIN_SCLK);    // sample on rising edge
    nrf_gpio_pin_clear(PP_EINK_PIN_SCLK);
  }
}

void PPEink::cmd(uint8_t c)
{
  nrf_gpio_pin_clear(PP_EINK_PIN_DC);     // command
  nrf_gpio_pin_clear(PP_EINK_PIN_CS);
  writeByte(c);
  nrf_gpio_pin_set(PP_EINK_PIN_CS);
  nrf_gpio_pin_set(PP_EINK_PIN_DC);
}

void PPEink::data(uint8_t d)
{
  nrf_gpio_pin_set(PP_EINK_PIN_DC);       // data
  nrf_gpio_pin_clear(PP_EINK_PIN_CS);
  writeByte(d);
  nrf_gpio_pin_set(PP_EINK_PIN_CS);
}

void PPEink::dataBuf(const uint8_t* p, size_t n)
{
  nrf_gpio_pin_set(PP_EINK_PIN_DC);
  nrf_gpio_pin_clear(PP_EINK_PIN_CS);
  for (size_t i = 0; i < n; ++i) writeByte(p[i]);
  nrf_gpio_pin_set(PP_EINK_PIN_CS);
}

bool PPEink::waitReady(uint32_t timeoutMs)
{
  uint32_t start = millis();
  while (nrf_gpio_pin_read(PP_EINK_PIN_BUSY) == 1) {   // BUSY high = busy
    if (millis() - start > timeoutMs) return false;
    delay(1);
  }
  return true;
}

void PPEink::resetPanel()
{
  nrf_gpio_pin_clear(PP_EINK_PIN_RES);    // active low
  delay(10);
  nrf_gpio_pin_set(PP_EINK_PIN_RES);
  delay(10);
  waitReady(1000);
  cmd(0x12);                              // SW reset
  waitReady(1000);
}

void PPEink::configWindow(bool fast)
{
  cmd(0x11); data(0x03);                  // data entry: X+ Y+
  cmd(0x44); data(PP_EINK_OFFSET_X);
             data(PP_EINK_ROW_BYTES + PP_EINK_OFFSET_X - 1);   // 0x01 .. 0x10
  cmd(0x45); data(0x00); data(0x00); data(0xFA); data(0x00);   // y 0..250
  cmd(0x4E); data(PP_EINK_OFFSET_X);      // X cursor
  cmd(0x4F); data(0x00); data(0x00);      // Y cursor
  cmd(0x01); data(0xF9); data(0x00); data(0x00);   // scanning / gate count
  if (fast) { cmd(0x3C); data(0x85); }    // border waveform (fast only)
  waitReady(1000);
}

void PPEink::writeImage(uint8_t ramCmd)
{
  cmd(ramCmd);
  dataBuf(_buf, PP_EINK_BUF);
}

// ---- pixel plotting into the native RAM buffer ----

void PPEink::setPixel(int16_t lx, int16_t ly, bool black)
{
  if (lx < 0 || lx >= PP_EINK_W || ly < 0 || ly >= PP_EINK_H) return;
  int nx, ny;
#if PP_EINK_ROTATION == 1
  nx = ly;
  ny = (PP_EINK_NATIVE_H - 1) - lx;
#elif PP_EINK_ROTATION == 3
  nx = (PP_EINK_NATIVE_W - 1) - ly;
  ny = lx;
#else
  nx = lx;
  ny = ly;
#endif
  if (nx < 0 || nx >= PP_EINK_NATIVE_W || ny < 0 || ny >= PP_EINK_NATIVE_H) return;
  int idx = ny * PP_EINK_ROW_BYTES + (nx >> 3);
  uint8_t mask = 0x80 >> (nx & 7);
#if PP_EINK_BIT_WHITE
  bool bitVal = !black;   // 1 = white
#else
  bool bitVal = black;    // 1 = black
#endif
  if (bitVal) _buf[idx] |= mask;
  else        _buf[idx] &= ~mask;
}

void PPEink::clear(bool white)
{
#if PP_EINK_BIT_WHITE
  memset(_buf, white ? 0xFF : 0x00, PP_EINK_BUF);
#else
  memset(_buf, white ? 0x00 : 0xFF, PP_EINK_BUF);
#endif
}

void PPEink::fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t colour)
{
  bool black = (colour == PP_UI_BLACK);
  for (int16_t yy = y; yy < y + h; ++yy)
    for (int16_t xx = x; xx < x + w; ++xx) setPixel(xx, yy, black);
}

void PPEink::blit(int16_t x, int16_t y, int16_t w, int16_t h, const uint16_t* px)
{
  for (int16_t row = 0; row < h; ++row)
    for (int16_t col = 0; col < w; ++col)
      setPixel(x + col, y + row, px[row * w + col] == PP_UI_BLACK);
}

// ---- lifecycle ----

void PPEink::begin()
{
  busOutput();
  resetPanel();     // bring the controller up
  clear(true);      // buffer all white; the board draws then refreshes
}

void PPEink::refresh(bool full)
{
  resetPanel();
  configWindow(/*fast=*/!full);
  writeImage(0x24);
  if (full) writeImage(0x26);
  cmd(0x22); data(full ? 0xF7 : 0xFF);    // load LUT (full) / diff mode (fast)
  cmd(0x20);                              // execute update
  waitReady(full ? 6000 : 3000);
  if (!full) {                            // keep old RAM in step for next diff
    writeImage(0x24);
    writeImage(0x26);
    cmd(0x7F);
    waitReady(1000);
  }
  sleep();
}

void PPEink::startRefresh(bool full)
{
  if (_updating) return;
  resetPanel();
  configWindow(/*fast=*/!full);
  writeImage(0x24);
  if (full) writeImage(0x26);
  cmd(0x22); data(full ? 0xF7 : 0xFF);
  cmd(0x20);
  _updating = true;
  _updateFull = full;
  _updateStart = millis();
  _firstPollAt = _updateStart + (full ? 2500 : 800);
}

bool PPEink::refreshBusy()
{
  if (!_updating) return false;
  uint32_t now = millis();
  if (now < _firstPollAt) return true;              // too early to poll
  if (now - _updateStart > 10000) return false;     // give up after 10 s
  return nrf_gpio_pin_read(PP_EINK_PIN_BUSY) == 1;   // high = still busy
}

void PPEink::finishRefresh()
{
  if (!_updating) return;
  if (!_updateFull) {
    writeImage(0x24);
    writeImage(0x26);
    cmd(0x7F);
    waitReady(1000);
  }
  sleep();
  _updating = false;
}

void PPEink::sleep()
{
  cmd(0x10); data(0x01);    // deep sleep mode 1, preserve image RAM
}

#endif  // PP_BOARD_MESHPOCKET
