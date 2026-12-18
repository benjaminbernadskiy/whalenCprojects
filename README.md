# Traffic Light Dashboard

Two LED traffic signals on a classic ESP32 share a 16-second cycle. The ESP32 publishes their colors over Wi-Fi to an MQTT broker. The Node.js server subscribes to the broker and serves a live HTML status page. The dashboard discovers lights from their MQTT topics.

## 1. Wire the ESP32

| Signal | Red GPIO | Yellow GPIO | Green GPIO |
| --- | ---: | ---: | ---: |
| Light A | 25 | 26 | 27 |
| Light B | 32 | 33 | 23 |

The firmware defaults to active-high LEDs. For individual LEDs, connect each GPIO through its own 330 Ω resistor to the LED anode and connect the cathode to ESP32 GND. For a 3.3 V-compatible module, follow its pinout and check whether it includes resistors. Set `ACTIVE_LOW` to `true` for an active-low module. GPIO numbers refer to the labels on the board.

## 2. Start the broker and dashboard

Install Node.js 20 or newer. In a terminal inside this folder, run:

```sh
npm install
npm start
```

Open [the dashboard](http://localhost:3000) on that computer. The Node.js process also starts the MQTT broker on TCP port 1883. Both listeners bind to the local network for this classroom demo. Use a trusted LAN. `PORT` and `MQTT_PORT` override the defaults.

## 3. Upload the firmware

1. Install [ESP-IDF v6.1 for ESP32](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32/get-started/index.html) and open an ESP-IDF terminal.
2. In `firmware/TrafficLights/main/TrafficLights.c`, set `WIFI_NAME` and `WIFI_PASSWORD` for your 2.4 GHz network. To use the local broker, set `BROKER_HOST` to the Node.js computer's LAN IP address and `TOPIC_ROOT` to `traffic`. Match `BROKER_PORT` to the server if you changed its default.
3. Connect the ESP32 by USB and run these commands from the repository root. Replace `/dev/cu.YOUR_PORT` with your board's serial port.

   ```sh
   cd firmware/TrafficLights
   idf.py set-target esp32
   idf.py build
   idf.py -p /dev/cu.YOUR_PORT flash
   ```

The signals cycle through both red for 1 second, A green for 5 seconds, A yellow for 2 seconds, both red for 1 second, B green for 5 seconds, and B yellow for 2 seconds. The other signal stays red during each green/yellow pair. The cycle continues while Wi-Fi or MQTT is down.

## Add more lights

Flash additional ESP32 boards with distinct `CONTROLLER` values, such as `intersection-2`. The dashboard automatically lists each board's two lights. Any MQTT publisher can also participate using the following retained messages:

| Topic | Payload |
| --- | --- |
| `traffic/<controller>/<light>/state` | `red`, `yellow`, or `green` |
| `traffic/<controller>/availability` | `online` or `offline` |

The firmware publishes `online` after reporting the light states and registers `offline` as its MQTT last will. An unplanned disconnect can take several seconds to appear on the dashboard while the broker detects the timeout.

[ESP32 GPIO reference](https://documentation.espressif.com/ESP32_Technical_Reference_Manual_en.pdf#page=115)

## Use an online MQTT broker

For a classroom demo, use the [public Eclipse Mosquitto test broker](https://test.mosquitto.org/). Pick a unique topic root using letters, numbers, hyphens, or underscores, and use that same value in the firmware and the dashboard command.

In the firmware, keep your Wi-Fi settings and change these values before uploading:

```c
#define BROKER_HOST "test.mosquitto.org"
#define BROKER_PORT 1883
#define TOPIC_ROOT "traffic-demo-your-unique-id"
```

From the project folder, run:

```sh
npm install
MQTT_URL=mqtt://test.mosquitto.org:1883 MQTT_TOPIC_ROOT=traffic-demo-your-unique-id npm start
```

Open [the dashboard](http://localhost:3000) on your Mac. The ESP32 and Mac each need internet access. The broker is public and port 1883 is unencrypted, so publish only demo light states. The topic table above uses the default root `traffic`. Replace that first topic segment with your chosen root in online mode.
