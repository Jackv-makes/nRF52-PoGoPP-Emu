// Heltec MeshPocket (board HT-n5262, nRF52840), -DPP_BOARD_MESHPOCKET.
//
// Headless pogo emulator with a status screen on the MeshPocket's 2.13"
// SSD1680 e-ink (pp_eink.*). One user button (P1.10):
//   click        -> refresh the screen now (a full, ghost-clearing redraw)
//   double-click -> next mode: AUTO (catch + spin), CATCH, SPIN
//   hold 5 s     -> wipe pairing (pp_app_lifecycle, raw P1.10)
//
// The single LED (P0.13, active low) is off except for a 3-blink burst on a
// catch or a spin (PP_LED_CAUGHT / PP_LED_ITEMS), driven non-blocking.
//
// The e-ink shows link state, mode, the caught / fled / spin counters, the
// connection time and battery. Auto-refresh is ON by default but gentle: at
// most once a minute, and only when something changed, so it does not refresh
// constantly. A USR click (or console 'r') refreshes immediately without
// waiting out the minute. Console 'o' turns the one-minute auto-refresh off
// to freeze the screen (manual only). Refreshes are fast (differential) with
// a full, ghost-clearing refresh on link changes, every few refreshes, and on
// every manual refresh. The long panel update is polled across ticks so it
// never blocks BLE for seconds. E-ink keeps its last image with no power, so
// the screen stays readable after the board sleeps or powers off.
//
// USB console (115200 baud, no Enter needed):
//   p press   s auto spin   c catch on/off   m next mode   a advertise
//   r refresh screen   o auto-refresh on/off   i status   W wipe pairing   ? help
#ifdef PP_BOARD_MESHPOCKET
#include "pp_board.h"

#include <Adafruit_LittleFS.h>
#include <InternalFileSystem.h>
#include <nrf_gpio.h>
#include <nrf_soc.h>
#include <string.h>
#include <stdio.h>

#include "pp_app_lifecycle.h"
#include "pp_eink.h"
#include "pp_ui147.h"

using namespace Adafruit_LittleFS_Namespace;

namespace {

PPEink gEink;

// ---------------- persisted settings ----------------

static const char* kSettingsPath = "/board_cfg.bin";
static constexpr uint32_t kSettingsMagic = 0x504D5050UL;  // "PPMP"

struct PersistedBoardSettings {
  uint32_t magic;
  uint16_t version;    // 2
  uint16_t size;
  uint8_t catchMode;   // PP_CATCH_OFF or PP_CATCH_ALL
  uint8_t autoSpin;    // 0/1
  uint8_t advertise;   // 0/1
  uint8_t lastDropReason;
  uint8_t autoRefresh; // 0/1 (v2): screen refreshes on changes, else manual only
};

static uint8_t gCatchMode = PP_CATCH_ALL;
static bool gAutoSpin = true;
static bool gAdvertise = true;
static uint8_t gLastDropReason = 0;
// Default on: the screen auto-refreshes about once a minute (only when
// something changed), and a USR click / console 'r' refreshes immediately.
// Console 'o' turns the one-minute auto-refresh off to freeze the screen.
static bool gAutoRefresh = true;
static bool gSettingsLoaded = false;
static bool gSavePending = false;
static uint32_t gSaveDueAt = 0;
static constexpr uint32_t kSaveDelayMs = 2000;

static bool loadSettings()
{
  PersistedBoardSettings rec;
  File f(InternalFS);
  if (!f.open(kSettingsPath, FILE_O_READ)) return false;
  int n = f.read(reinterpret_cast<uint8_t*>(&rec), sizeof(rec));
  f.close();
  if (n != static_cast<int>(sizeof(rec)) || rec.magic != kSettingsMagic ||
      rec.version != 2 || rec.size != sizeof(rec)) {
    return false;
  }
  gCatchMode = rec.catchMode == PP_CATCH_OFF ? static_cast<uint8_t>(PP_CATCH_OFF)
                                             : static_cast<uint8_t>(PP_CATCH_ALL);
  gAutoSpin = rec.autoSpin != 0;
  gAdvertise = rec.advertise != 0;
  gLastDropReason = rec.lastDropReason;
  gAutoRefresh = rec.autoRefresh != 0;
  return true;
}

static void saveSettings()
{
  PersistedBoardSettings rec = {};
  rec.magic = kSettingsMagic;
  rec.version = 2;
  rec.size = sizeof(rec);
  rec.catchMode = gCatchMode;
  rec.autoSpin = gAutoSpin ? 1 : 0;
  rec.advertise = gAdvertise ? 1 : 0;
  rec.lastDropReason = gLastDropReason;
  rec.autoRefresh = gAutoRefresh ? 1 : 0;
  InternalFS.remove(kSettingsPath);
  File f(InternalFS);
  if (!f.open(kSettingsPath, FILE_O_WRITE)) {
    Serial.println("Board settings: write failed");
    return;
  }
  f.write(reinterpret_cast<const uint8_t*>(&rec), sizeof(rec));
  f.close();
  gSavePending = false;
}

static void saveSettingsSoon()
{
  gSavePending = true;
  gSaveDueAt = millis() + kSaveDelayMs;
}

// ---------------- counters / last event ----------------

static uint16_t gCountCaught = 0;
static uint16_t gCountFled = 0;
static uint16_t gCountSpins = 0;
static uint32_t gConnSince = 0;
static bool gWasConnected = false;
static bool gRngSeeded = false;

static char gLastEvent[20] = "boot";
static uint32_t gLastEventAt = 0;

static void setLastEvent(const char* s)
{
  strncpy(gLastEvent, s, sizeof(gLastEvent) - 1);
  gLastEvent[sizeof(gLastEvent) - 1] = '\0';
  gLastEventAt = millis();
}

// ---------------- battery (ADC on P0.29 via ADC_CTRL P1.02) ----------------
//
// The MeshPocket has no fuel gauge: Meshtastic reads BATTERY_PIN (P0.29 =
// SAADC AIN5) through a divider enabled by driving ADC_CTRL (P1.02) high.
// Reference 3.0 V (internal 0.6 V ref, gain 1/5), 12-bit, multiplier 4.6425,
// so battery_mV = raw * 4.6425 * 3000 / 4096 = raw * 3.40027. Percent comes
// from Meshtastic's open-circuit-voltage curve for the pack (default 5000).
static constexpr uint32_t PP_ADC_CTRL_RAW = 32 + 2;   // P1.02

#ifndef PP_MESHPOCKET_BATTERY_10000
// 5000 mAh pack (Jack's unit); 11 points, 100% down to 0% in 10% steps.
static const int kOcv[] = { 4300, 4240, 4120, 4000, 3888, 3800, 3740, 3698, 3655, 3580, 3400 };
#else
static const int kOcv[] = { 4100, 4060, 3960, 3840, 3729, 3625, 3550, 3500, 3420, 3345, 3100 };
#endif
static constexpr int kOcvN = 11;
static const int kNoBatMv = kOcv[kOcvN - 1] - 500;   // below this => no battery
static const int kChargingMv = kOcv[0] + 10;         // above this => USB/charging

static uint16_t gBatteryMv = 0;
static int gBatterySoc = -1;        // 0..100, or -1 if none/unknown
static float gBatterySmoothed = 0;  // smoothed raw mV
static bool gBatteryRead = false;
static uint32_t gBatteryAt = 0;
static constexpr uint32_t kBatteryPeriodMs = 10000;

// One blocking single-ended SAADC read of AIN5 (P0.29), 3.0 V full scale.
static int readSaadcAin5()
{
  volatile int16_t result = 0;
  NRF_SAADC->RESOLUTION = SAADC_RESOLUTION_VAL_12bit;
  NRF_SAADC->CH[0].CONFIG =
      (SAADC_CH_CONFIG_GAIN_Gain1_5   << SAADC_CH_CONFIG_GAIN_Pos) |
      (SAADC_CH_CONFIG_MODE_SE        << SAADC_CH_CONFIG_MODE_Pos) |
      (SAADC_CH_CONFIG_REFSEL_Internal << SAADC_CH_CONFIG_REFSEL_Pos) |
      (SAADC_CH_CONFIG_TACQ_10us      << SAADC_CH_CONFIG_TACQ_Pos) |
      (SAADC_CH_CONFIG_RESP_Bypass    << SAADC_CH_CONFIG_RESP_Pos) |
      (SAADC_CH_CONFIG_RESN_Bypass    << SAADC_CH_CONFIG_RESN_Pos) |
      (SAADC_CH_CONFIG_BURST_Disabled << SAADC_CH_CONFIG_BURST_Pos);
  NRF_SAADC->CH[0].PSELP = SAADC_CH_PSELP_PSELP_AnalogInput5 << SAADC_CH_PSELP_PSELP_Pos;
  NRF_SAADC->CH[0].PSELN = SAADC_CH_PSELN_PSELN_NC << SAADC_CH_PSELN_PSELN_Pos;
  NRF_SAADC->RESULT.PTR = (uint32_t) &result;
  NRF_SAADC->RESULT.MAXCNT = 1;
  NRF_SAADC->ENABLE = SAADC_ENABLE_ENABLE_Enabled << SAADC_ENABLE_ENABLE_Pos;
  NRF_SAADC->EVENTS_STARTED = 0;
  NRF_SAADC->TASKS_START = 1;
  while (!NRF_SAADC->EVENTS_STARTED) {}
  NRF_SAADC->EVENTS_STARTED = 0;
  NRF_SAADC->EVENTS_END = 0;
  NRF_SAADC->TASKS_SAMPLE = 1;
  while (!NRF_SAADC->EVENTS_END) {}
  NRF_SAADC->EVENTS_END = 0;
  NRF_SAADC->EVENTS_STOPPED = 0;
  NRF_SAADC->TASKS_STOP = 1;
  while (!NRF_SAADC->EVENTS_STOPPED) {}
  NRF_SAADC->EVENTS_STOPPED = 0;
  NRF_SAADC->ENABLE = SAADC_ENABLE_ENABLE_Disabled << SAADC_ENABLE_ENABLE_Pos;
  return result < 0 ? 0 : result;
}

static int socFromMv(int mv)
{
  if (mv < kNoBatMv) return -1;
  if (mv >= kOcv[0]) return 100;
  for (int i = 1; i < kOcvN; ++i) {
    if (mv >= kOcv[i]) {
      float soc = 100.0f / (kOcvN - 1) *
          ((kOcvN - 1) - i + (float)(mv - kOcv[i]) / (kOcv[i - 1] - kOcv[i]));
      if (soc < 0) soc = 0;
      if (soc > 100) soc = 100;
      return (int)(soc + 0.5f);
    }
  }
  return 0;
}

static void readBattery()
{
  nrf_gpio_cfg_output(PP_ADC_CTRL_RAW);
  nrf_gpio_pin_set(PP_ADC_CTRL_RAW);     // enable the divider
  delay(10);
  uint32_t raw = 0;
  const int kSamples = 15;
  for (int i = 0; i < kSamples; ++i) raw += readSaadcAin5();
  nrf_gpio_pin_clear(PP_ADC_CTRL_RAW);   // disable the divider
  float avg = (float)raw / kSamples;
  float mv = avg * 4.6425f * 3000.0f / 4096.0f;
  gBatterySmoothed = gBatteryRead ? gBatterySmoothed + (mv - gBatterySmoothed) * 0.5f : mv;
  gBatteryMv = (uint16_t)(gBatterySmoothed + 0.5f);
  gBatterySoc = socFromMv(gBatteryMv);
  gBatteryRead = true;
}

static bool batteryIsUsb() { return gBatteryMv > kChargingMv; }

// ---------------- status LED (P0.13, active low) ----------------
//
// The MeshPocket's one MCU LED is P0.13 (Meshtastic's PIN_LED1, active low).
// Normally off; it blinks N times on an event. Non-blocking: ledTick() runs
// the on/off timing from ppBoardTick so it never stalls BLE.
static constexpr uint32_t PP_LED_PIN_RAW = 13;   // P0.13
static constexpr uint32_t kLedOnMs = 100;
static constexpr uint32_t kLedOffMs = 130;
static int gLedPulses = 0;        // ON pulses still to run
static bool gLedOn = false;
static uint32_t gLedNextAt = 0;

static void ledSet(bool on)
{
  if (on) nrf_gpio_pin_clear(PP_LED_PIN_RAW);   // active low: LOW = lit
  else    nrf_gpio_pin_set(PP_LED_PIN_RAW);
  gLedOn = on;
}

static void ledBlink(int pulses)
{
  gLedPulses = pulses;
  gLedNextAt = millis();   // first pulse turns on at the next tick
}

static void ledTick()
{
  uint32_t now = millis();
  if (gLedOn) {
    if (static_cast<int32_t>(now - gLedNextAt) >= 0) {   // end of an on-pulse
      ledSet(false);
      gLedNextAt = now + kLedOffMs;
    }
  } else if (gLedPulses > 0) {
    if (static_cast<int32_t>(now - gLedNextAt) >= 0) {   // start the next pulse
      ledSet(true);
      --gLedPulses;
      gLedNextAt = now + kLedOnMs;
    }
  }
}

// ---------------- screen state / refresh scheduling ----------------

static PPUiState gShown = {};
static bool gHaveShown = false;
static bool gDirty = true;
static bool gForceFull = false;
static bool gManualRefresh = false;   // a click / console 'r' asked for a redraw
static uint8_t gFastCount = 0;
static constexpr uint8_t kFullEvery = 8;            // ghost-clear this often
static constexpr uint32_t kAutoPeriodMs = 60000;    // auto refresh cadence: 1 min
static uint32_t gLastRefreshAt = 0;

static const char* linkText(uint8_t link)
{
  switch (link) {
    case PP_UI_LINK_READY: return "READY";
    case PP_UI_LINK_PAIRING: return "PAIRING";
    case PP_UI_LINK_SEARCHING: return "SEARCHING";
    default: return "ADV OFF";
  }
}

static const char* presetText(uint8_t catchMode, bool spin)
{
  switch (ppUiPreset(catchMode, spin)) {
    case PP_UI_PRESET_AUTO: return "AUTO";
    case PP_UI_PRESET_CATCH: return "CATCH";
    case PP_UI_PRESET_SPIN: return "SPIN";
    default: return "MANUAL";
  }
}

// Draw a label + value line, dropping to scale 1 if scale 2 overflows.
static void drawLine(int16_t y, const char* s)
{
  uint8_t sc = (ppUiTextWidth(s, 2) <= PP_EINK_W) ? 2 : 1;
  ppUiDrawText(gEink, 4, y, s, sc, PP_UI_BLACK, PP_UI_WHITE);
}

// Battery icon + percent on the right of the (black) title bar, drawn white.
static void drawBattery()
{
  const int16_t iconW = 24, iconH = 12, by = 4;
  char txt[8];
  bool usb = batteryIsUsb();
  int pct = gBatterySoc;
  if (usb) snprintf(txt, sizeof(txt), "USB");
  else if (pct < 0) snprintf(txt, sizeof(txt), "--");
  else snprintf(txt, sizeof(txt), "%d%%", pct);
  int16_t tw = ppUiTextWidth(txt, 2);
  int16_t bx = PP_EINK_W - 4 - iconW;      // icon hugs the right edge
  int16_t tx = bx - 4 - tw;                // percent sits left of the icon
  ppUiDrawText(gEink, tx, 2, txt, 2, PP_UI_WHITE, PP_UI_BLACK);
  gEink.fillRect(bx, by, 22, 1, PP_UI_WHITE);
  gEink.fillRect(bx, by + iconH - 1, 22, 1, PP_UI_WHITE);
  gEink.fillRect(bx, by, 1, iconH, PP_UI_WHITE);
  gEink.fillRect(bx + 21, by, 1, iconH, PP_UI_WHITE);
  gEink.fillRect(bx + 22, by + 3, 2, 6, PP_UI_WHITE);   // terminal nub
  int fillPct = usb ? 100 : (pct < 0 ? 0 : pct);
  int16_t fw = (int16_t)(18 * fillPct / 100);
  if (fw > 0) gEink.fillRect(bx + 2, by + 2, fw, iconH - 4, PP_UI_WHITE);
}

static void drawScreen(const PPUiState& st)
{
  char buf[40];
  gEink.clear(true);   // white

  // Title bar: black strip, white title on the left, battery on the right.
  gEink.fillRect(0, 0, PP_EINK_W, 20, PP_UI_BLACK);
  ppUiDrawText(gEink, 4, 2, "GO Plus +", 2, PP_UI_WHITE, PP_UI_BLACK);
  drawBattery();

  snprintf(buf, sizeof(buf), "LINK: %s", linkText(st.link));
  drawLine(26, buf);

  snprintf(buf, sizeof(buf), "MODE: %s", presetText(st.catchMode, st.spin));
  drawLine(48, buf);

  snprintf(buf, sizeof(buf), "C:%u F:%u S:%u", st.caught, st.fled, st.spins);
  drawLine(70, buf);

  if (st.linkedSec != PP_UI_NOT_LINKED) {
    char dur[9];
    ppUiFormatDuration(st.linkedSec, dur);
    snprintf(buf, sizeof(buf), "UP %s", dur);
  } else {
    snprintf(buf, sizeof(buf), "%s", gLastEvent);
  }
  drawLine(96, buf);
}

static PPUiState currentState(bool connected, bool authenticated)
{
  PPUiState st = {};
  if (authenticated) st.link = PP_UI_LINK_READY;
  else if (connected) st.link = PP_UI_LINK_PAIRING;
  else st.link = gAdvertise ? PP_UI_LINK_SEARCHING : PP_UI_LINK_HIDDEN;
  st.catchMode = gCatchMode;
  st.spin = gAutoSpin;
  st.locked = false;
  st.caught = gCountCaught;
  st.fled = gCountFled;
  st.spins = gCountSpins;
  st.linkedSec = (connected && gConnSince) ? (millis() - gConnSince) / 1000 : PP_UI_NOT_LINKED;
  st.power = batteryIsUsb() ? PP_UI_POWER_USB : PP_UI_POWER_BATTERY;
  // Quantize to 5% so a 1% jitter does not keep refreshing the e-ink.
  st.batteryPct = (gBatterySoc < 0) ? 0 : (uint8_t)((gBatterySoc / 5) * 5);
  st.banner = PP_UI_BANNER_IDLE;
  return st;
}

// Treat the uptime as changed only once a second (its own line redraws then).
static bool sameState(const PPUiState& a, const PPUiState& b)
{
  return a.link == b.link && a.catchMode == b.catchMode && a.spin == b.spin &&
         a.caught == b.caught && a.fled == b.fled && a.spins == b.spins &&
         a.linkedSec == b.linkedSec && a.power == b.power && a.batteryPct == b.batteryPct;
}

// ---------------- button ----------------

struct Button {
  uint32_t rawPin;
  bool stable;
  bool raw;
  uint32_t rawSince;
  uint32_t pressedAt;
};

static Button gBtn = { PP_BOARD_PIN_CATCH_RAW, false, false, 0, 0 };
static bool gBtnSeeded = false;

static constexpr uint32_t kDebounceMs = 25;
static constexpr uint32_t kClickMaxMs = 600;
static constexpr uint32_t kDoubleTapMs = 350;
static bool gClickPending = false;
static uint32_t gClickAt = 0;

// Returns 1 on a short click (debounced release), else 0.
static uint8_t pollButton(Button& b)
{
  bool raw = nrf_gpio_pin_read(b.rawPin) == 0;   // active low, pulled up
  uint32_t now = millis();
  if (raw != b.raw) { b.raw = raw; b.rawSince = now; }
  if ((now - b.rawSince) >= kDebounceMs && raw != b.stable) {
    b.stable = raw;
    if (raw) {
      b.pressedAt = now;
    } else if ((now - b.pressedAt) < kClickMaxMs) {
      return 1;
    }
  }
  return 0;
}

// ---------------- actions ----------------

static void actFastAdvertising(const BoardRefs& refs, const char* what)
{
  Serial.print(what);
  Serial.println(" while disconnected -> fast advertising window");
  refs.startAdvertising();
  refs.armDisconnectedSleepTimer("button");
  setLastEvent("advertising");
}

static void actCatchPress(const BoardRefs& refs, bool authenticated)
{
  if (authenticated) {
    Serial.println("Button -> manual press");
    refs.manualButtonPress();
    setLastEvent("pressed");
  } else {
    Serial.println("Button pressed, not connected");
    setLastEvent("not connected");
  }
}

static const char* presetLabelLong(uint8_t p)
{
  switch (p) {
    case PP_UI_PRESET_AUTO: return "AUTO (catch + spin)";
    case PP_UI_PRESET_CATCH: return "CATCH (catch only)";
    case PP_UI_PRESET_SPIN: return "SPIN (spin only)";
    default: return "MANUAL";
  }
}

// MANUAL (catch off + spin off) was removed: never rest on that combo. If a
// change lands there, turn spin back on so it becomes SPIN.
static void clampNoManual()
{
  if (gCatchMode == PP_CATCH_OFF && !gAutoSpin) gAutoSpin = true;
}

static void applyPreset(uint8_t p)
{
  bool catching = (p == PP_UI_PRESET_AUTO || p == PP_UI_PRESET_CATCH);
  bool spin = (p == PP_UI_PRESET_AUTO || p == PP_UI_PRESET_SPIN);
  gCatchMode = catching ? PP_CATCH_ALL : PP_CATCH_OFF;
  gAutoSpin = spin;
  clampNoManual();
  saveSettingsSoon();
  Serial.print("Mode -> ");
  Serial.println(presetLabelLong(ppUiPreset(gCatchMode, gAutoSpin)));
}

static void actNextMode()
{
  // Cycle over the three modes only: AUTO -> CATCH -> SPIN -> AUTO.
  uint8_t cur = ppUiPreset(gCatchMode, gAutoSpin);
  if (cur > PP_UI_PRESET_SPIN) cur = PP_UI_PRESET_AUTO;   // escape a stray MANUAL
  applyPreset((cur + 1) % 3);
}

static void actToggleAutoSpin()
{
  gAutoSpin = !gAutoSpin;
  clampNoManual();
  saveSettingsSoon();
  Serial.print("Auto spin -> ");
  Serial.println(gAutoSpin ? "on" : "off");
}

static void actToggleCatch()
{
  gCatchMode = (gCatchMode == PP_CATCH_OFF) ? PP_CATCH_ALL : PP_CATCH_OFF;
  clampNoManual();
  saveSettingsSoon();
  Serial.print("Catch -> ");
  Serial.println(gCatchMode == PP_CATCH_OFF ? "off" : "all");
}

// ---------------- console ----------------

static const char* dropReasonText(uint8_t reason)
{
  switch (reason) {
    case 0x00: return "none yet";
    case 0x13: return "phone hung up";
    case 0x08: return "out of range";
    case 0x16: return "by the board";
    case 0x3e: return "setup failed";
    case 0x22: return "link timeout";
    case 0x3b: return "bad params";
    default: return "other";
  }
}

static void printSettings()
{
  Serial.print("Board: mode ");
  Serial.print(presetLabelLong(ppUiPreset(gCatchMode, gAutoSpin)));
  Serial.print(", catch ");
  Serial.print(gCatchMode == PP_CATCH_OFF ? "off" : "on");
  Serial.print(", spin ");
  Serial.print(gAutoSpin ? "on" : "off");
  Serial.print(", adv ");
  Serial.print(gAdvertise ? "on" : "off");
  Serial.print(", screen ");
  Serial.println(gAutoRefresh ? "auto" : "manual");
}

static void printConsoleHelp()
{
  Serial.println("Keys: p press, s auto spin, c catch on/off, m next mode, a advertise,");
  Serial.println("      r refresh screen, o auto-refresh on/off, i status, W wipe, ? list");
}

static void printStatus(const BoardRefs& refs, bool connected)
{
  Serial.print("Link: ");
  Serial.print(connected ? refs.pairingStageLabel(*refs.pairingStage) : "not connected");
  Serial.print(", pairing stored ");
  Serial.print(*refs.persistentReconnectReady ? "yes" : "no");
  Serial.print(", last drop ");
  Serial.print(dropReasonText(gLastDropReason));
  Serial.print(", radio ");
  Serial.print(Bluefruit.getTxPower());
  Serial.print(" dBm, regulator ");
  Serial.println(ppRegulatorStatusText());
  Serial.print("Battery: ");
  if (!gBatteryRead) {
    Serial.println("not read yet");
  } else {
    Serial.print(gBatteryMv);
    Serial.print(" mV, ");
    if (batteryIsUsb()) Serial.println("USB/charging");
    else if (gBatterySoc < 0) Serial.println("no battery?");
    else { Serial.print(gBatterySoc); Serial.println(" %"); }
  }
  printSettings();
  Serial.print("Since boot: caught ");
  Serial.print(gCountCaught);
  Serial.print(", fled ");
  Serial.print(gCountFled);
  Serial.print(", spins ");
  Serial.println(gCountSpins);
}

static void serviceConsole(const BoardRefs& refs, bool connected, bool authenticated)
{
  while (Serial.available() > 0) {
    switch (Serial.read()) {
      case 'p':
        if (connected) actCatchPress(refs, authenticated);
        else if (gAdvertise) actFastAdvertising(refs, "Console key");
        break;
      case 's': actToggleAutoSpin(); break;
      case 'c': actToggleCatch(); break;
      case 'm': actNextMode(); break;
      case 'a':
        if (!connected && gAdvertise) actFastAdvertising(refs, "Console key");
        break;
      case 'r':
      case 'f':
        Serial.println("Screen -> manual refresh");
        gManualRefresh = true;
        break;
      case 'o':
        gAutoRefresh = !gAutoRefresh;
        saveSettingsSoon();
        Serial.print("Screen auto-refresh -> ");
        Serial.println(gAutoRefresh ? "on" : "off");
        if (gAutoRefresh) gDirty = true;   // catch the screen up now
        break;
      case 'i': printStatus(refs, connected); break;
      case 'W': refs.resetPairing("console"); break;
      case '?':
      case 'h': printConsoleHelp(); break;
      default: break;
    }
  }
}

// ---------------- LoRa radio (SX1262) sleep ----------------
// This firmware never uses the MeshPocket's SX1262. Left alone it idles in its
// reset-default standby (~0.6 mA). We bit-bang one SetSleep command over the
// LoRa SPI0 bus at boot so it drops to its sleep current (~1 uA) instead. Pins
// from Meshtastic's HT-n5262 variant; this is a separate bus from the e-ink.
static constexpr uint32_t PP_LORA_CS    = 26;   // P0.26
static constexpr uint32_t PP_LORA_SCK   = 4;    // P0.04
static constexpr uint32_t PP_LORA_MOSI  = 5;    // P0.05
static constexpr uint32_t PP_LORA_RESET = 12;   // P0.12
static constexpr uint32_t PP_LORA_BUSY  = 15;   // P0.15

// Keep the bit-bang clock well under the SX1262's 16 MHz limit.
static inline void loraClkDelay() { for (volatile int i = 0; i < 4; ++i) {} }

static void loraWrite(uint8_t b)
{
  for (int i = 7; i >= 0; --i) {
    if (b & (1u << i)) nrf_gpio_pin_set(PP_LORA_MOSI);
    else               nrf_gpio_pin_clear(PP_LORA_MOSI);
    nrf_gpio_pin_set(PP_LORA_SCK);     // SPI mode 0: sampled on the rising edge
    loraClkDelay();
    nrf_gpio_pin_clear(PP_LORA_SCK);
    loraClkDelay();
  }
}

// Reset the SX1262 to a known state, then command cold sleep. Nothing wakes it
// afterwards (CS stays high and no other code drives the bus), so one call does
// it. DIO1/DIO2/DIO3 are left untouched: DIO3 drives the TCXO from the chip and
// must not be driven by the CPU.
static void loraSleep()
{
  nrf_gpio_cfg_output(PP_LORA_CS);    nrf_gpio_pin_set(PP_LORA_CS);      // idle high
  nrf_gpio_cfg_output(PP_LORA_SCK);   nrf_gpio_pin_clear(PP_LORA_SCK);   // mode 0 idle low
  nrf_gpio_cfg_output(PP_LORA_MOSI);  nrf_gpio_pin_clear(PP_LORA_MOSI);
  nrf_gpio_cfg_output(PP_LORA_RESET);
  nrf_gpio_cfg_input(PP_LORA_BUSY, NRF_GPIO_PIN_NOPULL);

  nrf_gpio_pin_clear(PP_LORA_RESET);  delay(2);
  nrf_gpio_pin_set(PP_LORA_RESET);    delay(5);
  uint32_t t0 = millis();
  while (nrf_gpio_pin_read(PP_LORA_BUSY) && (millis() - t0) < 50) { }   // wait ready

  nrf_gpio_pin_clear(PP_LORA_CS);
  loraWrite(0x84);   // SetSleep
  loraWrite(0x00);   // cold start, no RTC wake -> lowest power
  nrf_gpio_pin_set(PP_LORA_CS);
  Serial.println("SX1262 LoRa radio put to sleep");
}

}  // namespace

// ---------------- public API ----------------

void ppBoardInit()
{
  // Single LED on P0.13 (active low): off normally, blinks 3x on catch/spin.
  nrf_gpio_cfg_output(PP_LED_PIN_RAW);
  nrf_gpio_pin_set(PP_LED_PIN_RAW);   // off (active low)
  nrf_gpio_cfg_input(PP_BOARD_PIN_CATCH_RAW, NRF_GPIO_PIN_PULLUP);

  loraSleep();   // the LoRa radio is unused on this build; sleep it (~0.6 mA saved)

  Bluefruit.autoConnLed(false);
  randomSeed(micros());
  InternalFS.begin();
  gSettingsLoaded = loadSettings();
  clampNoManual();   // MANUAL mode removed: never start in catch-off + spin-off

  nrf_gpio_cfg_output(PP_ADC_CTRL_RAW);
  nrf_gpio_pin_clear(PP_ADC_CTRL_RAW);   // divider off until a read
  readBattery();                         // so the first screen has a value

  gEink.begin();
  PPUiState st = currentState(false, false);
  drawScreen(st);
  gEink.refresh(true);     // one full draw at boot (blocking, nothing connected)
  gShown = st;
  gHaveShown = true;
  gDirty = false;
  gFastCount = 0;
  gLastRefreshAt = millis();
}

void ppBoardLogSettings()
{
  if (!gSettingsLoaded) Serial.println("Board settings: no valid record, using defaults");
  printSettings();
  Serial.println("MeshPocket e-ink build: 1 button (click=refresh, double=mode, hold5s=wipe)");
  printConsoleHelp();
}

void ppBoardPrepareSystemOff()
{
  if (gSavePending) saveSettings();
  gEink.sleep();   // the glass keeps its last image with no power
}

bool ppBoardAutoSpin() { return gAutoSpin; }
uint8_t ppBoardCatchMode() { return gCatchMode; }
uint8_t ppBoardPressSpeed() { return PP_SPEED_NORMAL; }
bool ppBoardAdvertiseEnabled() { return gAdvertise; }
bool ppBoardResetHoldAllowed() { return true; }

void ppBoardOnEvent(PPLedEvent evt, const char* label)
{
  (void) label;
  switch (evt) {
    case PP_LED_POKEMON: setLastEvent("pokemon"); break;
    case PP_LED_NEW_POKEMON: setLastEvent("new pokemon"); break;
    case PP_LED_POKESTOP: setLastEvent("pokestop"); break;
    case PP_LED_CAUGHT: ++gCountCaught; setLastEvent("caught!"); ledBlink(3); break;
    case PP_LED_FLED: ++gCountFled; setLastEvent("fled"); break;
    case PP_LED_ITEMS: ++gCountSpins; setLastEvent("items"); ledBlink(3); break;
    case PP_LED_SPIN_FAILED: setLastEvent("spin cooldown"); break;
    case PP_LED_BALLS_EMPTY: setLastEvent("no balls!"); break;
    case PP_LED_BAG_FULL: setLastEvent("bag full!"); break;
    case PP_LED_BOX_FULL: setLastEvent("box full!"); break;
    default: break;
  }
}

void ppBoardSetNote(const char* text)
{
  Serial.print("Note: ");
  Serial.println(text);
}

void ppBoardOnDisconnect(uint8_t reason)
{
  gLastDropReason = reason;
  Serial.print("Link dropped: ");
  Serial.print(dropReasonText(reason));
  Serial.print(" (0x");
  Serial.print(reason, HEX);
  Serial.println(")");
}

void ppBoardTick(const BoardRefs& refs)
{
  bool connected = (*refs.activeConnHandle != BLE_CONN_HANDLE_INVALID);
  bool authenticated = connected && (*refs.pairingStage == PAIR_STAGE_AUTHENTICATED);
  uint32_t now = millis();

  if (!gRngSeeded) {
    uint8_t rnd[4];
    if (sd_rand_application_vector_get(rnd, sizeof(rnd)) == NRF_SUCCESS) {
      randomSeed((uint32_t) rnd[0] | ((uint32_t) rnd[1] << 8) |
                 ((uint32_t) rnd[2] << 16) | ((uint32_t) rnd[3] << 24));
      gRngSeeded = true;
    }
  }

  if (connected && !gWasConnected) {
    gConnSince = now | 1;
  } else if (!connected && gWasConnected) {
    gConnSince = 0;
  }
  gWasConnected = connected;

  if (gSavePending && static_cast<int32_t>(now - gSaveDueAt) >= 0) saveSettings();

  if ((now - gBatteryAt) >= kBatteryPeriodMs) { gBatteryAt = now; readBattery(); }

  ledTick();   // run any in-progress event blink

  // Button: first poll takes whatever is held as the baseline.
  if (!gBtnSeeded) {
    bool down = nrf_gpio_pin_read(gBtn.rawPin) == 0;
    gBtn.raw = down; gBtn.stable = down; gBtn.rawSince = now; gBtn.pressedAt = now;
    gBtnSeeded = true;
  } else {
    uint8_t c = pollButton(gBtn);
    if (c == 1) {
      if (gClickPending) {                                           // double
        gClickPending = false;
        actNextMode();
        gManualRefresh = true;   // show the new mode now, don't wait for auto
      }
      else { gClickPending = true; gClickAt = now; }
    }
    if (gClickPending && !gBtn.stable && (now - gClickAt) > kDoubleTapMs) {
      gClickPending = false;                                         // single
      gManualRefresh = true;                                         // click = refresh
      Serial.println("Button -> screen refresh");
    }
  }

  serviceConsole(refs, connected, authenticated);

  // Finish any refresh that was in flight; then start a new one if due.
  if (gEink.updating()) {
    if (!gEink.refreshBusy()) gEink.finishRefresh();
  } else {
    PPUiState st = currentState(connected, authenticated);
    if (!gHaveShown || !sameState(st, gShown)) gDirty = true;
    // Auto refresh: at most once a minute, and only if something changed
    // (so an idle, unchanged screen is left alone). A button press / console
    // 'r' refreshes immediately, without waiting out the minute.
    bool autoDue = gAutoRefresh && gDirty &&
                   static_cast<int32_t>(now - gLastRefreshAt) >= (int32_t)kAutoPeriodMs;
    bool start = gManualRefresh || autoDue;
    if (start) {
      bool linkChanged = gHaveShown && st.link != gShown.link;
      // Manual refreshes are full, to clear any ghosting that built up.
      bool full = gManualRefresh || gForceFull || linkChanged || (++gFastCount >= kFullEvery);
      if (full) gFastCount = 0;
      drawScreen(st);
      gEink.startRefresh(full);
      gShown = st;
      gHaveShown = true;
      gDirty = false;
      gForceFull = false;
      gManualRefresh = false;
      gLastRefreshAt = now;
    }
  }
}

void ppBoardFatal(const char* what)
{
  gEink.clear(true);
  int16_t w = ppUiTextWidth(what, 2);
  uint8_t sc = (w <= PP_EINK_W) ? 2 : 1;
  ppUiDrawText(gEink, 4, 50, what, sc, PP_UI_BLACK, PP_UI_WHITE);
  gEink.refresh(true);
  for (;;) {
    Serial.print("FATAL: ");
    Serial.println(what);
    delay(2000);
  }
}

#endif  // PP_BOARD_MESHPOCKET
