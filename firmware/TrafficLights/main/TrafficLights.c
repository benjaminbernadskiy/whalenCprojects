#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "mqtt_client.h"
#include "nvs_flash.h"

#define WIFI_NAME ""
#define WIFI_PASSWORD ""
#define BROKER_HOST "test.mosquitto.org"
#define BROKER_PORT 1883
#define TOPIC_ROOT "traffic-demo-7k29"
#define CONTROLLER "intersection-1"
#define TOPIC_PREFIX TOPIC_ROOT "/" CONTROLLER "/"

static const bool ACTIVE_LOW = false;

typedef enum { RED, YELLOW, GREEN } Color;

typedef struct {
    Color colors[2];
    uint32_t duration_ms;
} Phase;

static const gpio_num_t pins[2][3] = {
    {GPIO_NUM_25, GPIO_NUM_26, GPIO_NUM_27},
    {GPIO_NUM_32, GPIO_NUM_33, GPIO_NUM_23},
};
static const Phase phases[] = {
    {{RED, RED}, 1000},
    {{GREEN, RED}, 5000},
    {{YELLOW, RED}, 2000},
    {{RED, RED}, 1000},
    {{RED, GREEN}, 5000},
    {{RED, YELLOW}, 2000},
};
static const char *const color_names[] = {"red", "yellow", "green"};
static const char *const state_topics[] = {
    TOPIC_PREFIX "light-a/state",
    TOPIC_PREFIX "light-b/state",
};
static const char availability_topic[] = TOPIC_PREFIX "availability";

static QueueHandle_t phase_queue;
static atomic_bool mqtt_connected;
static atomic_bool mqtt_reconnected;

static void apply_phase(uint8_t phase)
{
    for (size_t light = 0; light < 2; light++) {
        for (size_t color = 0; color < 3; color++) {
            gpio_set_level(pins[light][color], ACTIVE_LOW);
        }
    }
    for (size_t light = 0; light < 2; light++) {
        gpio_set_level(pins[light][phases[phase].colors[light]], !ACTIVE_LOW);
    }
    xQueueOverwrite(phase_queue, &phase);
}

static void handle_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)data;

    if (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED) {
        esp_wifi_connect();
    }
}

static void start_wifi(void)
{
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_netif_create_default_wifi_sta() ? ESP_OK : ESP_ERR_NO_MEM);

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                               handle_wifi_event, NULL));

    wifi_config_t config = {
        .sta = {
            .ssid = WIFI_NAME,
            .password = WIFI_PASSWORD,
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &config));
    ESP_ERROR_CHECK(esp_wifi_start());
}

static void handle_mqtt_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)data;

    if (id == MQTT_EVENT_CONNECTED) {
        atomic_store(&mqtt_reconnected, true);
        atomic_store(&mqtt_connected, true);
    } else if (id == MQTT_EVENT_DISCONNECTED) {
        atomic_store(&mqtt_connected, false);
    }
}

static void mqtt_task(void *arg)
{
    (void)arg;
    start_wifi();

    const esp_mqtt_client_config_t config = {
        .broker.address = {
            .hostname = BROKER_HOST,
            .transport = MQTT_TRANSPORT_OVER_TCP,
            .port = BROKER_PORT,
        },
        .session = {
            .keepalive = 5,
            .last_will = {
                .topic = availability_topic,
                .msg = "offline",
                .qos = 1,
                .retain = true,
            },
        },
        .network = {
            .timeout_ms = 2000,
            .reconnect_timeout_ms = 2000,
        },
    };
    esp_mqtt_client_handle_t client = esp_mqtt_client_init(&config);
    ESP_ERROR_CHECK(client ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(esp_mqtt_client_register_event(client, MQTT_EVENT_ANY,
                                                   handle_mqtt_event, NULL));
    ESP_ERROR_CHECK(esp_mqtt_client_start(client));

    uint8_t latest_phase = 0;
    bool publish_pending = true;
    bool announce_online = true;

    for (;;) {
        if (atomic_load(&mqtt_connected) && atomic_exchange(&mqtt_reconnected, false)) {
            publish_pending = true;
            announce_online = true;
        }
        if (xQueueReceive(phase_queue, &latest_phase, pdMS_TO_TICKS(25)) == pdTRUE) {
            publish_pending = true;
        }
        if (!atomic_load(&mqtt_connected) || !publish_pending) {
            continue;
        }

        bool published = true;
        for (size_t light = 0; light < 2; light++) {
            Color color = phases[latest_phase].colors[light];
            if (esp_mqtt_client_publish(client, state_topics[light], color_names[color],
                                        0, 0, true) < 0) {
                published = false;
            }
        }
        if (published && announce_online) {
            published = esp_mqtt_client_publish(client, availability_topic, "online",
                                                0, 0, true) >= 0;
            announce_online = !published;
        }
        publish_pending = !published;
    }
}

void app_main(void)
{
    phase_queue = xQueueCreate(1, sizeof(uint8_t));
    ESP_ERROR_CHECK(phase_queue ? ESP_OK : ESP_ERR_NO_MEM);

    for (size_t light = 0; light < 2; light++) {
        for (size_t color = 0; color < 3; color++) {
            ESP_ERROR_CHECK(gpio_set_level(pins[light][color], ACTIVE_LOW));
            ESP_ERROR_CHECK(gpio_set_direction(pins[light][color], GPIO_MODE_OUTPUT));
        }
    }

    // Run network work separately so reconnect attempts cannot delay the lights.
    apply_phase(0);
    TickType_t phase_started = xTaskGetTickCount();
    BaseType_t task_created = xTaskCreate(mqtt_task, "mqtt", 6144, NULL, 1, NULL);
    ESP_ERROR_CHECK(task_created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);

    uint8_t phase = 0;
    for (;;) {
        vTaskDelayUntil(&phase_started, pdMS_TO_TICKS(phases[phase].duration_ms));
        phase = (phase + 1) % (sizeof(phases) / sizeof(phases[0]));
        apply_phase(phase);
    }
}
