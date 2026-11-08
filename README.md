# ESP Smart Clock (`esp-smart-clock`)

A lightweight, feature-rich smart desk clock and interactive companion built on the **ESP8266** (or ESP32), featuring an **SSD1306 OLED display**, **web dashboard**, and smooth animations. Designed for low power, high responsiveness, and a clean minimalist aesthetic right on your desk.

---
![Project Screenshot](work.webp)
---
## Features

* **Real-Time Clock (RTC):** Synchronizes time automatically via Wi-Fi (NTP client).
* **Interactive Web Dashboard:** control esp modes with web dashboard 
* **Dynamic Animations:** Features expressive UI states and eye/expression animations on a crisp 0.96-inch OLED display.
* **Compact & Low-Power:** Runs efficiently on an ESP8266/ESP32 microcontroller with minimal footprint.
* **Easy OTA / Serial Updates:** Simple Arduino IDE workflow for flashing and debugging.

---
## Video
click the image it will redirect you to youtube
[![working video](http://img.youtube.com/vi/SQqmFWu8mBk/0.jpg)](https://youtube.com/shorts/SQqmFWu8mBk "deskbot")
---

## Hardware Requirements

| Component | Description | Qty |
| :--- | :--- | :--- |
| **Microcontroller** | ESP8266 NodeMCU / ESP32 Dev Board | 1 |
| **Display** | 0.96-inch SSD1306 I2C OLED Display (128x64) | 1 |
| **Wiring** | Jumper wires (Male-to-Female / Male-to-Male) | As needed |
| **Power** | Micro-USB / Type-C cable connected to 5V USB power | 1 |

---

## Pinout & Connections

| Component Pin | ESP8266 Pin (NodeMCU) | Description |
| :--- | :--- | :--- |
| **OLED VCC** | `3V3` | Power supply |
| **OLED GND** | `GND` | Ground |
| **OLED SCL** | `D1` (GPIO 5) | I2C Clock |
| **OLED SDA** | `D2` (GPIO 4) | I2C Data |

---

## Getting Started

### 1. Prerequisites
Ensure you have the following installed on your machine:
* [Arduino IDE](https://www.arduino.cc/en/software)
* ESP8266/ESP32 board package installed in the Arduino Board Manager.

### 2. Required Libraries
Install the following libraries via the Arduino IDE Library Manager (`Sketch` -> `Include Library` -> `Manage Libraries`):
* **Adafruit SSD1306** (by Adafruit)
* **Adafruit GFX Library** (by Adafruit)

### 3. Clone the Repository
```bash
git clone https://github.com/illrix/esp-smart-clock.git
cd esp-smart-clock
```

### 4. Configuration
1. Open the project in the Arduino IDE.
2. Locate the configuration file or network credentials section (main `.ino` file).
3. Update your Wi-Fi credentials and time zone offset:
   ```cpp
   const char* ssid = "YOUR_WIFI_SSID";
   const char* password = "YOUR_WIFI_PASSWORD";
   const long utcOffsetInSeconds = 19800; // Adjust for your timezone (e.g., IST = +5:30)
   ```

### 5. Compile and Upload
1. Connect your ESP8266 board via USB.
2. Select the correct **Board** (e.g., *NodeMCU 1.0 (ESP-12E Module)*) and **Port** under `Tools`.
3. Click **Upload** to flash the firmware to your device.

---

## Usage

* **Power On:** Connect the board to a USB power source. It will automatically connect to your configured Wi-Fi network and sync the time.
* **Web Dashboard:** use serial monitor on arduino to get the ip which will be used to connect make sure your device and esp is on same wifi network , use web dashboard to control modes (e.g., clock, stopwatch, pomodoro ,image, animations).

---
