#include <Arduino.h>

// ESP32 BLE controller: mouse + gamepad modes
// Board: ESP32 Dev Module (ESP32 DevKit V1), Arduino IDE
//
// Hold the BOOT button (GPIO0) for ~0.8 s to switch modes.
// Onboard LED blinks 1x = mouse mode, 2x = gamepad mode.
//
// Mouse mode:   A = left click, B = right click, stick press = middle click,
//               X = scroll up, Y = scroll down, stick = move cursor
// Gamepad mode: A/B/X/Y = buttons 1-4, stick press = button 5, stick = left stick

#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <BLEHIDDevice.h>
#include <HIDTypes.h>

#define MOUSE_REPORT_ID 1
#define PAD_REPORT_ID   2

// ---------- Pins ----------
const int PIN_X    = 35;   // joystick VRx (ADC1)
const int PIN_Y    = 34;   // joystick VRy (ADC1)
const int PIN_SW   = 27;   // joystick switch (to GND when pressed)
const int PIN_A    = 25;   // button A (to GND when pressed)
const int PIN_B    = 26;   // button B
const int PIN_XBTN = 32;   // button X
const int PIN_YBTN = 33;   // button Y
const int PIN_MODE = 0;    // onboard BOOT button
const int PIN_LED  = 2;    // onboard LED

// ---------- Tuning ----------
const int  DEADZONE   = 250;   // raise if the cursor/stick drifts at rest
const int  MAX_SPEED  = 12;    // mouse pixels per update at full deflection
const bool INVERT_X   = false; // flip if left/right feels backwards
const bool INVERT_Y   = false; // flip if up/down feels backwards
const unsigned long DEBOUNCE_MS        = 10;
const unsigned long LONG_PRESS_MS      = 800;
const unsigned long SCROLL_INTERVAL_MS = 80;

// ---------- Buttons (debounced) ----------
enum { BTN_A = 0, BTN_B, BTN_X, BTN_Y, BTN_STICK, NUM_BTNS }; // Num_BTNS to tell the number of buttons as it wll get a value automaticcally from the Enum
const int BTN_PINS[NUM_BTNS] = { PIN_A, PIN_B, PIN_XBTN, PIN_YBTN, PIN_SW };
bool stableState[NUM_BTNS];     // true = pressed
bool lastRaw[NUM_BTNS];
unsigned long lastChange[NUM_BTNS];

// ---------- HID report descriptor ----------
// Report 1: mouse  (3 buttons, relative X/Y/wheel)  -> 4 bytes
// Report 2: gamepad (8 buttons, X/Y axes)           -> 3 bytes
static const uint8_t hidDescriptor[] = {
  // ----- Mouse -----
  USAGE_PAGE(1), 0x01,        // Generic Desktop
  USAGE(1), 0x02,             // Mouse
  COLLECTION(1), 0x01,        // Application
  REPORT_ID(1), MOUSE_REPORT_ID,
  USAGE(1), 0x01,             // Pointer
  COLLECTION(1), 0x00,        // Physical
  USAGE_PAGE(1), 0x09,        // Buttons
  USAGE_MINIMUM(1), 0x01,
  USAGE_MAXIMUM(1), 0x03,
  LOGICAL_MINIMUM(1), 0x00,
  LOGICAL_MAXIMUM(1), 0x01,
  REPORT_COUNT(1), 0x03,
  REPORT_SIZE(1), 0x01,
  HIDINPUT(1), 0x02,
  REPORT_COUNT(1), 0x01,      // 5 bits padding
  REPORT_SIZE(1), 0x05,
  HIDINPUT(1), 0x01,
  USAGE_PAGE(1), 0x01,
  USAGE(1), 0x30,             // X
  USAGE(1), 0x31,             // Y
  USAGE(1), 0x38,             // Wheel
  LOGICAL_MINIMUM(1), 0x81,   // -127
  LOGICAL_MAXIMUM(1), 0x7F,   // +127
  REPORT_SIZE(1), 0x08,
  REPORT_COUNT(1), 0x03,
  HIDINPUT(1), 0x06,          // relative
  END_COLLECTION(0),
  END_COLLECTION(0),

  // ----- Gamepad -----
  USAGE_PAGE(1), 0x01,        // Generic Desktop
  USAGE(1), 0x05,             // Game Pad
  COLLECTION(1), 0x01,        // Application
  REPORT_ID(1), PAD_REPORT_ID,
  USAGE_PAGE(1), 0x09,        // Buttons
  USAGE_MINIMUM(1), 0x01,
  USAGE_MAXIMUM(1), 0x08,
  LOGICAL_MINIMUM(1), 0x00,
  LOGICAL_MAXIMUM(1), 0x01,
  REPORT_SIZE(1), 0x01,
  REPORT_COUNT(1), 0x08,
  HIDINPUT(1), 0x02,
  USAGE_PAGE(1), 0x01,
  USAGE(1), 0x30,             // X
  USAGE(1), 0x31,             // Y
  LOGICAL_MINIMUM(1), 0x81,
  LOGICAL_MAXIMUM(1), 0x7F,
  REPORT_SIZE(1), 0x08,
  REPORT_COUNT(1), 0x02,
  HIDINPUT(1), 0x02,          // absolute
  END_COLLECTION(0)
};

// ---------- State ----------
BLEHIDDevice* hid;
BLECharacteristic* inputMouse;
BLECharacteristic* inputPad;
volatile bool connected = false;   // set from BLE callbacks (other task)
bool padMode = false;              // false = mouse, true = gamepad

int centerX = 2048, centerY = 2048;

uint8_t lastMouseButtons = 0;
uint8_t lastPadButtons   = 0;
int8_t  lastPadX = 0, lastPadY = 0;
unsigned long lastScroll = 0;

class ServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer*) { connected = true; }
  void onDisconnect(BLEServer*) {
    connected = false;
    BLEDevice::startAdvertising();   // allow reconnecting
  }
};

// ---------- Senders ----------
// mouse buttons: bit 0 = left, bit 1 = right, bit 2 = middle
void sendMouse(uint8_t buttons, int8_t dx, int8_t dy, int8_t wheel) {
  uint8_t r[4] = { buttons, (uint8_t)dx, (uint8_t)dy, (uint8_t)wheel };
  inputMouse->setValue(r, sizeof(r));
  inputMouse->notify();
}

// gamepad buttons: bit 0..7 = button 1..8
void sendPad(uint8_t buttons, int8_t x, int8_t y) {
  uint8_t r[3] = { buttons, (uint8_t)x, (uint8_t)y };
  inputPad->setValue(r, sizeof(r));
  inputPad->notify();
}

// ---------- Helpers ----------
int axisScaled(int raw, int center, int outMax) {
  int d = raw - center;
  if (abs(d) < DEADZONE) return 0;
  // subtract the deadzone so movement starts smoothly from 0
  d = (d > 0) ? d - DEADZONE : d + DEADZONE;
  int range = 2048 - DEADZONE;
  return constrain(map(d, -range, range, -outMax, outMax), -outMax, outMax);
}

void calibrate() {
  long sx = 0, sy = 0;
  for (int i = 0; i < 16; i++) {
    sx += analogRead(PIN_X);
    sy += analogRead(PIN_Y);
    delay(5);
  }
  centerX = sx / 16;
  centerY = sy / 16;
}

void updateButtons() {
  unsigned long now = millis();
  for (int i = 0; i < NUM_BTNS; i++) {
    bool raw = (digitalRead(BTN_PINS[i]) == LOW);
    if (raw != lastRaw[i]) {
      lastRaw[i] = raw;
      lastChange[i] = now;
    }
    if (now - lastChange[i] >= DEBOUNCE_MS) stableState[i] = raw;
  }
}

inline bool pressed(int idx) { return stableState[idx]; }

void blinkMode() {
  int n = padMode ? 2 : 1;
  for (int i = 0; i < n; i++) {
    digitalWrite(PIN_LED, HIGH);
    delay(120);
    digitalWrite(PIN_LED, LOW);
    delay(120);
  }
}

void releaseAll() {
  if (connected) {
    sendMouse(0, 0, 0, 0);
    sendPad(0, 0, 0);
  }
  lastMouseButtons = 0;
  lastPadButtons = 0;
  lastPadX = 0;
  lastPadY = 0;
}

// long-press BOOT to toggle between mouse and gamepad
void checkModeSwitch() {
  static unsigned long pressStart = 0;
  static bool handled = false;
  bool down = (digitalRead(PIN_MODE) == LOW);

  if (down) {
    if (pressStart == 0) {
      pressStart = millis();
      handled = false;
    } else if (!handled && millis() - pressStart >= LONG_PRESS_MS) {
      handled = true;
      releaseAll();                 // avoid stuck buttons in the mode we leave
      padMode = !padMode;
      Serial.println(padMode ? "Mode: GAMEPAD" : "Mode: MOUSE");
      blinkMode();
    }
  } else {
    pressStart = 0;
  }
}

// ---------- Setup ----------
void setup() {
  Serial.begin(115200);

  pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_MODE, INPUT_PULLUP);
  for (int i = 0; i < NUM_BTNS; i++) {
    pinMode(BTN_PINS[i], INPUT_PULLUP);
    lastRaw[i] = false;
    stableState[i] = false;
    lastChange[i] = 0;
  }

  BLEDevice::init("ESP32 Controller");
  BLEServer* server = BLEDevice::createServer();
  server->setCallbacks(new ServerCallbacks());

  hid = new BLEHIDDevice(server);
  inputMouse = hid->inputReport(MOUSE_REPORT_ID);
  inputPad   = hid->inputReport(PAD_REPORT_ID);

  hid->manufacturer()->setValue("DIY");
  hid->pnp(0x02, 0xE502, 0xA111, 0x0210);
  hid->hidInfo(0x00, 0x01);
  hid->reportMap((uint8_t*)hidDescriptor, sizeof(hidDescriptor));
  hid->startServices();
  hid->setBatteryLevel(100);

  BLESecurity* security = new BLESecurity();
  security->setAuthenticationMode(ESP_LE_AUTH_BOND);
  security->setCapability(ESP_IO_CAP_NONE);

  BLEAdvertising* adv = server->getAdvertising();
  adv->setAppearance(HID_MOUSE);
  adv->addServiceUUID(hid->hidService()->getUUID());
  adv->start();

  delay(500);        // let the stick settle; don't touch it
  calibrate();       // resting position
  blinkMode();       // starts in mouse mode: 1 blink
  Serial.println("Ready. Hold BOOT to switch mouse/gamepad.");
}

// ---------- Loop ----------
void loop() {
  updateButtons();
  checkModeSwitch();

  if (connected) {
    int rawX = analogRead(PIN_X);
    int rawY = analogRead(PIN_Y);
    int ax = axisScaled(rawX, centerX, padMode ? 127 : MAX_SPEED);
    int ay = axisScaled(rawY, centerY, padMode ? 127 : MAX_SPEED);
    if (INVERT_X) ax = -ax;
    if (INVERT_Y) ay = -ay;

    static unsigned long lastPrint = 0;
    if (millis() - lastPrint > 200) {
      lastPrint = millis();
      Serial.printf("%s  rawX=%d rawY=%d  ax=%d ay=%d\n",
                    padMode ? "PAD  " : "MOUSE", rawX, rawY, ax, ay);
    }

    if (!padMode) {
      // ----- Mouse mode -----
      uint8_t buttons = 0;
      if (pressed(BTN_A))     buttons |= 0x01;   // left click
      if (pressed(BTN_B))     buttons |= 0x02;   // right click
      if (pressed(BTN_STICK)) buttons |= 0x04;   // middle click

      int8_t wheel = 0;
      unsigned long now = millis();
      if ((pressed(BTN_X) || pressed(BTN_Y)) && now - lastScroll >= SCROLL_INTERVAL_MS) {
        lastScroll = now;
        wheel = pressed(BTN_X) ? 1 : -1;         // X = up, Y = down
      }

      // only send when something changed
      if (ax != 0 || ay != 0 || wheel != 0 || buttons != lastMouseButtons) {
        sendMouse(buttons, (int8_t)ax, (int8_t)ay, wheel);
        lastMouseButtons = buttons;
      }
    } else {
      // ----- Gamepad mode -----
      uint8_t buttons = 0;
      if (pressed(BTN_A))     buttons |= 0x01;   // button 1
      if (pressed(BTN_B))     buttons |= 0x02;   // button 2
      if (pressed(BTN_X))     buttons |= 0x04;   // button 3
      if (pressed(BTN_Y))     buttons |= 0x08;   // button 4
      if (pressed(BTN_STICK)) buttons |= 0x10;   // button 5

      if (buttons != lastPadButtons || (int8_t)ax != lastPadX || (int8_t)ay != lastPadY) {
        sendPad(buttons, (int8_t)ax, (int8_t)ay);
        lastPadButtons = buttons;
        lastPadX = (int8_t)ax;
        lastPadY = (int8_t)ay;
      }
    }
  }
  delay(10);
}
