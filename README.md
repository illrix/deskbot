# Deskbot

### A smart desktop companion powered by ESP8266.

Deskbot is an ESP8266-based smart desk clock and interactive desktop companion featuring a 128×64 OLED display, a web-based control dashboard, productivity tools, customizable clock faces, and animations.

\<p align="center">
&#x20; \<img src="work.webp" alt="Deskbot Project" width="700">
\</p>

---

## Features

- **Smart Clock:** Automatically synchronizes time over Wi-Fi using NTP.
- **Multiple Clock Faces:** Choose from Classic, Big Time, Analog, Binary, and Calendar layouts.
- **Web Dashboard:** Control and configure Deskbot from a browser on the same Wi-Fi network.
- **Stopwatch:** Built-in stopwatch functionality.
- **Pomodoro Timer:** Customizable work sessions, short breaks, and long breaks.
- **Marquee Messages:** Display scrolling custom messages on the OLED.
- **Image and GIF Display:** Convert images and GIFs into monochrome animations for the OLED.
- **To-do List:** Manage tasks through the dashboard.
- **Display Settings:** Adjust brightness, inversion, orientation, and other display options.
- **Night Mode:** Schedule automatic dimming or screen-off behavior.
- **Persistent Settings:** Save configuration and tasks using ESP8266 LittleFS.

--- ## Video click the image it will redirect you to youtube [![working video](http://img.youtube.com/vi/SQqmFWu8mBk/0.jpg)](https://youtube.com/shorts/SQqmFWu8mBk "deskbot") ---

## Hardware Requirements

| Component       | Description                                |  Quantity |
| --------------- | ------------------------------------------ | --------: |
| Microcontroller | ESP8266 NodeMCU development board          |         1 |
| Display         | 0.96-inch SSD1306 I2C OLED, 128×64         |         1 |
| Wiring          | Jumper wires                               | As needed |
| Power           | USB cable and suitable 5V USB power source |         1 |

## Wiring

Connect the OLED display to the ESP8266 as follows:

| OLED Pin | ESP8266 NodeMCU Pin |
| -------- | ------------------- |
| VCC      | 3V3                 |
| GND      | GND                 |
| SCL      | D1 (GPIO 5)         |
| SDA      | D2 (GPIO 4)         |

---

## Getting Started

### 1. Requirements

- Arduino IDE
- ESP8266 board package
- ESP8266 NodeMCU development board
- SSD1306 I2C OLED display

### 2. Required Libraries

Install these libraries through the Arduino IDE Library Manager:

- **Adafruit GFX Library**
- **Adafruit SSD1306**

The ESP8266 Wi-Fi, web server, filesystem, and other platform libraries are provided by the ESP8266 Arduino core.

### 3. Clone the Repository

```bash
git clone https://github.com/illrix/deskbot.git
cd deskbot
```

### 4. Configure Wi-Fi

Open `deskbot.ino` and update the Wi-Fi credentials near the beginning of the file:

```cpp
const char* ssid = "YOUR_WIFI_SSID";
const char* password = "YOUR_WIFI_PASSWORD";
```

Use your local Wi-Fi network credentials. Avoid publishing real passwords in a public repository.

The default timezone offset is configured for India Standard Time (UTC+5:30). You can change it from the dashboard settings.

### 5. Upload the Firmware

1. Connect the ESP8266 to your computer using USB.
2. Open `deskbot.ino` in Arduino IDE.
3. Select your ESP8266 board, such as **NodeMCU 1.0 (ESP-12E Module)**.
4. Select the correct serial port.
5. Compile and upload the firmware.

---

## Using Deskbot

1. Power on the ESP8266.
2. Wait for it to connect to your configured Wi-Fi network.
3. Open the Arduino IDE Serial Monitor to find the device's IP address.
4. Open that IP address in a browser on a device connected to the same Wi-Fi network.
5. Use the dashboard to control the clock, timers, display settings, messages, tasks, and animations.

---

## Project Structure

```text
deskbot/
├── deskbot.ino    # ESP8266 firmware and web dashboard
├── work.webp      # Project screenshot
└── README.md      # Project documentation
```

---

## Built With

- [Arduino](https://www.arduino.cc/)
- [ESP8266 Arduino Core](https://github.com/esp8266/Arduino)
- [Adafruit GFX Library](https://github.com/adafruit/Adafruit-GFX-Library)
- [Adafruit SSD1306 Library](https://github.com/adafruit/Adafruit_SSD1306)

---

## Author

**Illurix**

GitHub: [@illrix](https://github.com/illrix)

Project: [Deskbot](https://github.com/illrix/deskbot)

---

If you find this project interesting, consider giving the repository a star!
