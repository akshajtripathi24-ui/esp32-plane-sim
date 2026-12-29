# PlaneSim: ESP32-S3 Flight Simulator ✈️

**My small end-of-year final project for 2026: a flight simulator you fly by tilting an MPU6050.**

![Board](https://img.shields.io/badge/board-ESP32--S3-e7352c) ![Sensor](https://img.shields.io/badge/sensor-MPU6050-2563eb) ![License](https://img.shields.io/badge/license-MIT-green)

Tilt the MPU6050 left or right to roll, forward or back to dive and climb, and fly a plane over a New York-style city: skyscrapers with glass and window grids, four suspension bridges, a park with a lake, a town with an airport, a harbour with a statue, other planes, people, taxis and boats. There are no limits: loops, barrel rolls and flying upside down all work. Fly through the 10 rings to score.

The ESP32-S3 reads the sensor 200 times a second, joins your home Wi-Fi and serves the game itself, to up to 4 screens at once. The 3D city is plain JavaScript in the browser, with no 3D library.

![PlaneSim flying over the city](images/city.jpg)

![A crash: the fireball and the plane breaking apart](images/crash.jpg)

- 🎮 **Play it in your browser** (W A S D or arrow keys, Q/E throttle, or your own sensor over USB): https://akshajtripathi24-ui.github.io/esp32-plane-sim/play.html
- 📖 **Project page, with the build log:** https://akshajtripathi24-ui.github.io/esp32-plane-sim/

## Features

- **The sensor is the controller.** A complementary filter blends the gyroscope (smooth, but it drifts) and the accelerometer (knows which way is down, but it's jumpy): 98% / 2%.
- **Fly in any direction.** Hold a tilt and the plane keeps rotating, like a real control stick. Easy mode (in Settings) levels the wings for you.
- **Real crashes.** Hit a building and it snaps at that height: the top tips over on its broken edge, falls and shatters on the ground with a dust shockwave, and glass towers spray glass. The plane breaks into its real parts (body, wings, engines, tail), which tumble, bounce and burn. Fuel tanks go off a moment later, a smoke column drifts with the wind, and you hear the explosion. Water crashes splash, and hitting another plane blows up both. Restart rebuilds the city.
- **Collision alerts.** "Caution: building close" within about 40 m, and "PULL UP!" with beeps and a red flashing edge when you'll hit a building or the ground in about 2 seconds.
- **Cockpit view and full screen** (buttons, or the C and F keys).
- **2-step controller setup.** Tilt the nose down, then the right wing down: the game works out how your sensor is mounted and saves it on the ESP32-S3, so every browser and phone gets the same directions.
- **Wi-Fi or USB.** The board joins your home Wi-Fi (and always makes its own network too, `PlaneSim-ESP32`). Over USB, Chrome and Edge can read the board directly with Web Serial.

## Parts

| Part | Notes |
|---|---|
| ESP32-S3 dev board (DevKitC-1 style) | [Amazon](https://www.amazon.com/dp/B0H7HQJ4NW), comes with a USB-C cable |
| MPU6050 (GY-521) module, pre-soldered | [Amazon](https://www.amazon.com/dp/B0HQMVZBFL), pins already soldered on |
| 4 female-to-female jumper wires | [Amazon](https://www.amazon.com/dp/B0BRTJQGS6). Plug them straight from the sensor to the board, so you don't need a breadboard. The 20 cm wires let you hold the MPU6050 like a controller |
| USB-C cable | Comes with the board. Into the port labelled COM / UART |

About $23 in parts (Amazon prices on Dec 29, 2026: board $11.99, sensor $6.64, wires $4.59). I used a breadboard in my build, but you don't need one.

## Wiring (4 wires, one side of the board)

![My build](images/build.jpg)

| MPU6050 | ESP32-S3 |
|---|---|
| VCC | **3V3** (not 5V) |
| GND | **GND** |
| SCL | **GPIO 9** |
| SDA | **GPIO 8** |
| XCL, XDA, AD0, INT | not connected |

Only the side of the ESP32-S3 with the 3V3 pins is used, so it works when the board is pushed into a small breadboard. If your wires are on other pins of that side, the sketch finds the MPU6050 anyway and tells you where.

## Upload

1. Get the code: on this page click **Code → Download ZIP**, and unzip it. Install the free [Arduino IDE](https://www.arduino.cc/en/software) if you don't have it.
2. In **Boards Manager**, install the **esp32** board package (3.x) by Espressif in the Arduino IDE. No other libraries are needed.
3. Open `firmware/PlaneSim/PlaneSim.ino`. The game is in `page.h`, the second tab, and it's uploaded with the sketch in one go.
4. **Tools:** Board **ESP32S3 Dev Module**, USB CDC On Boot **Enabled**, PSRAM **Disabled**. A different ESP32-S3 board setting can number the pins differently, so the sensor isn't found.
5. Click **Upload**, then open the Serial Monitor at **115200**.

## Connect it to your Wi-Fi (once)

In the Serial Monitor, set the line ending to **New Line** and send:

```
wYourWiFiName|YourPassword
```

The board saves it (only on the board, never in the code) and restarts. The Serial Monitor then shows its address, for example `Connected! Open http://192.168.1.50  or  http://planesim.local`. Open that on any computer or phone on the same Wi-Fi. Send `w` on its own to forget the Wi-Fi.

The board also makes its **own Wi-Fi network, always**, even while it's on your home Wi-Fi: join **PlaneSim-ESP32** (password `flyhigh123`) and open http://192.168.50.1. That's handy when your computer is on a different network (for example a 5 or 6 GHz one: the ESP32-S3 itself only uses 2.4 GHz). Without saved Wi-Fi, that's the only network it makes.

## Fly

1. Keep the MPU6050 still and level for 2 seconds while it starts (the LED is blue).
2. Open the game. The status bar should say **"MPU6050 controller connected (50/s)"**.
3. **Settings → Set up controller (2 steps)** the first time.
4. Hold it level and press **Re-center** (or the board's BOOT button). Push the throttle up, tilt back to take off.

**Save it:** your Wi-Fi and controller setup stay saved on the ESP32-S3, even after you unplug it. Bookmark the game, or on a phone tap **Share → Add to Home Screen**. No Wi-Fi? Plug in USB, open the [website version of the game](https://akshajtripathi24-ui.github.io/esp32-plane-sim/play.html) in Chrome or Edge and click **Connect by USB**. (Browsers only allow USB on secure https pages, so the button only works on the website version. On the ESP32-S3's own address you're already connected by Wi-Fi.)

**Keyboard:** W A S D (or the arrow keys) to fly, Q/E throttle, C cockpit view, F full screen.

## How it works

- `firmware/PlaneSim/PlaneSim.ino`: reads the MPU6050 over I²C, runs the filter, serves the game (port 80) and streams the angles over a WebSocket (port 81) at 50 updates a second. It also prints them over USB for Web Serial.
- `firmware/PlaneSim/page.html`: the game. `page.h` is the same file packed for the Arduino IDE: after editing `page.html`, run `python tools/make_page_h.py`.

The full build log (14 problems and how I fixed them) is on the [project page](https://akshajtripathi24-ui.github.io/esp32-plane-sim/#log).

## License

MIT, see [LICENSE](LICENSE).
