# 🎮 ESP32 Bluetooth Mouse + Gamepad

![C++](https://img.shields.io/badge/C++-00599C?style=flat&logo=cplusplus&logoColor=white)
![ESP32](https://img.shields.io/badge/ESP32-E7352C?style=flat&logo=espressif&logoColor=white)
![PlatformIO](https://img.shields.io/badge/PlatformIO-F5822A?style=flat&logo=platformio&logoColor=white)
![Bluetooth](https://img.shields.io/badge/BLE_HID-0082FC?style=flat&logo=bluetooth&logoColor=white)

A wireless controller built from an ESP32, an analog joystick and four buttons. It pairs over **Bluetooth Low Energy** as a standard **HID device**, so it works with Windows, macOS, Linux, Android and iOS without any driver or companion app.

It has **two modes**, and you switch between them by holding the BOOT button:

| | 🖱️ Mouse mode | 🕹️ Gamepad mode |
|---|---|---|
| Joystick | Moves the cursor | Left stick X/Y |
| A | Left click | Button 1 |
| B | Right click | Button 2 |
| X | Scroll up | Button 3 |
| Y | Scroll down | Button 4 |
| Stick press | Middle click | Button 5 |

The onboard LED blinks **once** for mouse mode and **twice** for gamepad mode.

---

## ✨ How it works

- **Custom HID report descriptor.** One BLE HID device exposes two reports: a 3-button relative mouse with a scroll wheel (report 1) and an 8-button, 2-axis gamepad (report 2).
- **Joystick calibration.** At boot it averages 16 samples to find the resting center, then applies a **deadzone** that is subtracted so motion ramps smoothly from zero.
- **Debounced buttons.** Each button keeps its own timestamp-based debounce (10 ms), with no blocking delays.
- **Long-press mode switch.** Holding BOOT for 0.8 s toggles the mode. Every button is released first so nothing stays stuck down.
- **Bandwidth-friendly.** Reports are only sent when something changes, and scrolling is rate-limited.
- **Auto-reconnect.** It starts advertising again on disconnect and bonds with the host, so it reconnects automatically.

---

## 🔌 Wiring

| Part | ESP32 pin |
|---|---|
| Joystick VRx | GPIO 35 (ADC1) |
| Joystick VRy | GPIO 34 (ADC1) |
| Joystick SW | GPIO 27 |
| Button A | GPIO 25 |
| Button B | GPIO 26 |
| Button X | GPIO 32 |
| Button Y | GPIO 33 |
| Mode switch | GPIO 0 (onboard BOOT) |
| Status LED | GPIO 2 (onboard) |

Each button connects the pin to **GND** when pressed (internal pull-ups are used). The joystick runs on 3.3 V. The axes use ADC1 pins because ADC2 can't be used while the radio is on.

---

## 🔧 Build & Flash

Built with [PlatformIO](https://platformio.org/) using the Arduino framework.

```bash
pio run -t upload       # build + flash
pio device monitor      # serial output at 115200 baud
```

Then pair **"ESP32 Controller"** from your computer's or phone's Bluetooth settings.

**Tuning** (constants at the top of `src/main.cpp`):

| Constant | Default | What it does |
|---|---|---|
| `DEADZONE` | 250 | Raise it if the cursor drifts at rest |
| `MAX_SPEED` | 12 | Cursor speed at full deflection |
| `INVERT_X` / `INVERT_Y` | false | Flip an axis |
| `SCROLL_INTERVAL_MS` | 80 | Scroll repeat rate |

---

## 🧰 Parts

- ESP32 DevKit V1
- 2-axis analog joystick module (with push switch)
- 4× momentary push buttons
- Breadboard / jumper wires and a USB cable or LiPo for power

---

*Kanav Tyagi · Computer Engineering, Dalhousie University*
