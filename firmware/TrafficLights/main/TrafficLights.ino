#include <WiFi.h>
#include <PubSubClient.h>

const char* WIFI_NAME = "-GDYw6";
const char* WIFI_PASSWORD = "";
const char* BROKER_HOST = "test.mosquitto.org";
const uint16_t BROKER_PORT = 1883;
const char* TOPIC_ROOT = "traffic-demo-7k29";
const char* CONTROLLER = "intersection-1";  
const bool ACTIVE_LOW = false;

enum Color : uint8_t { RED, YELLOW, GREEN };
const char* COLOR_NAMES[] = {"red", "yellow", "green"};
const uint8_t PINS[2][3] = {{25, 26, 27}, {32, 33, 23}};
const char* LIGHT_NAMES[] = {"light-a", "light-b"};

struct Phase {
  Color colors[2];
  uint32_t durationMs;
};

const Phase PHASES[] = {
  {{RED, RED}, 1000},
  {{GREEN, RED}, 5000},
  {{YELLOW, RED}, 2000},
  {{RED, RED}, 1000},
  {{RED, GREEN}, 5000},
  {{RED, YELLOW}, 2000},
};
const uint8_t PHASE_COUNT = sizeof(PHASES) / sizeof(PHASES[0]);

QueueHandle_t phaseQueue;
uint8_t phaseIndex = 0;
uint32_t phaseStarted;

void applyPhase() {
  for (const auto& lightPins : PINS) {
    for (uint8_t pin : lightPins) digitalWrite(pin, ACTIVE_LOW ? HIGH : LOW);
  }
  for (uint8_t light = 0; light < 2; light++) {
    digitalWrite(PINS[light][PHASES[phaseIndex].colors[light]], ACTIVE_LOW ? LOW : HIGH);
  }
  xQueueOverwrite(phaseQueue, &phaseIndex);
}

// Run network work separately so reconnect attempts cannot hold up the lights.
void mqttTask(void*) {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_NAME, WIFI_PASSWORD);

  WiFiClient socket;
  PubSubClient mqtt(socket);
  mqtt.setServer(BROKER_HOST, BROKER_PORT);
  mqtt.setKeepAlive(5);
  mqtt.setSocketTimeout(2);

  String prefix = String(TOPIC_ROOT) + "/" + CONTROLLER + "/";
  String availability = prefix + "availability";
  String topics[] = {prefix + LIGHT_NAMES[0] + "/state", prefix + LIGHT_NAMES[1] + "/state"};
  String clientId = String("traffic-") + WiFi.macAddress();
  uint8_t latestPhase = 0;
  bool publishPending = true;
  bool announceOnline = true;

  for (;;) {
    if (xQueueReceive(phaseQueue, &latestPhase, 0) == pdTRUE) publishPending = true;
    if (WiFi.status() != WL_CONNECTED) {
      socket.stop();
    } else {
      if (!mqtt.connected()) {
        if (!mqtt.connect(clientId.c_str(), availability.c_str(), 1, true, "offline")) {
          vTaskDelay(pdMS_TO_TICKS(2000));
          continue;
        }
        // Read the newest phase in case the connection attempt took a while.
        xQueueReceive(phaseQueue, &latestPhase, 0);
        publishPending = announceOnline = true;
      }
      if (mqtt.loop() && publishPending) {
        bool published = true;
        for (uint8_t light = 0; light < 2; light++) {
          Color color = PHASES[latestPhase].colors[light];
          if (!mqtt.publish(topics[light].c_str(), COLOR_NAMES[color], true)) published = false;
        }
        if (published && announceOnline) {
          published = mqtt.publish(availability.c_str(), "online", true);
          announceOnline = !published;
        }
        publishPending = !published;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(25));
  }
}

void setup() {
  phaseQueue = xQueueCreate(1, sizeof(uint8_t));
  for (const auto& lightPins : PINS) {
    for (uint8_t pin : lightPins) pinMode(pin, OUTPUT);
  }
  applyPhase();
  phaseStarted = millis();
  xTaskCreate(mqttTask, "mqtt", 6144, nullptr, 1, nullptr);
}

void loop() {
  if (millis() - phaseStarted >= PHASES[phaseIndex].durationMs) {
    phaseIndex = (phaseIndex + 1) % PHASE_COUNT;
    applyPhase();
    phaseStarted = millis();
  }
  delay(1);
}
