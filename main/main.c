#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/ledc.h"
#include "driver/gpio.h"

#include "esp_err.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_random.h"
#include "esp_spiffs.h"

// ======================= CONFIG ========================

#define NUM_BANKS 8
#define MAX_MODE  3

// LED output pins
const int led_gpio_pins[NUM_BANKS] = {
    32, 33, 25, 26, 27, 14, 12, 22
};

// Input pins
#define DRL_PIN 4
#define BRAKE_PIN 5
#define FOG_PIN 18

#define SHOW_MODE_SWITCH_PIN_1  19
#define SHOW_MODE_SWITCH_PIN_2  21
#define SHOW_MODE_SWITCH_PIN_3  23

#define BRIGHT 255
#define DIM    30

static const char *TAG = "LS400";

static volatile int selected_mode = 0;  // 0=loop(default),1=flicker,2=wave,3=knight
static bool show_effects_enabled = true;

// ======================= LED CONTROL ========================

static inline void set_bank_level(int bank, int level)
{
    ledc_set_duty(LEDC_HIGH_SPEED_MODE, LEDC_CHANNEL_0 + bank, level);
    ledc_update_duty(LEDC_HIGH_SPEED_MODE, LEDC_CHANNEL_0 + bank);
}

void init_pwm()
{
    ledc_timer_config_t timer = {
        .speed_mode = LEDC_HIGH_SPEED_MODE,
        .timer_num = LEDC_TIMER_0,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .freq_hz = 1000,
        .clk_cfg = LEDC_AUTO_CLK
    };
    ledc_timer_config(&timer);

    for (int i = 0; i < NUM_BANKS; i++) {
        ledc_channel_config_t ch = {
            .channel   = LEDC_CHANNEL_0 + i,
            .duty      = 0,
            .gpio_num  = led_gpio_pins[i],
            .speed_mode= LEDC_HIGH_SPEED_MODE,
            .hpoint    = 0,
            .timer_sel = LEDC_TIMER_0
        };
        ledc_channel_config(&ch);
    }

    // Kept installed in case smooth fades are reintroduced.
    ledc_fade_func_install(0);
}

void set_all(int v)
{
    for (int i = 0; i < NUM_BANKS; i++) {
        set_bank_level(i, v);
    }
}

void normal_mode()
{
    int drl = gpio_get_level(DRL_PIN);
    int brk = gpio_get_level(BRAKE_PIN);

    if (brk) {
        int outer[4] = {0, 1, 6, 7};
        int inner[4] = {2, 3, 4, 5};

        for (int i = 0; i < 4; i++) {
            set_bank_level(outer[i], BRIGHT);
        }
        for (int i = 0; i < 4; i++) {
            set_bank_level(inner[i], DIM);
        }
    } else if (drl) {
        for (int i = 0; i < NUM_BANKS; i++) {
            set_bank_level(i, DIM);
        }
    } else {
        set_all(0);
    }
}

// ======================= SHOW MODE STATE MACHINES ========================

typedef struct {
    bool initialized;
    bool led_on;
    int bank;
    TickType_t phase_deadline;
    TickType_t cycle_deadline;
} flicker_state_t;

typedef struct {
    bool initialized;
    int phase;         // 0=on sweep, 1=hold, 2=off sweep, 3=inter-loop gap
    int pair_index;
    int loops_done;
    TickType_t next_step;
} wave_state_t;

typedef struct {
    bool initialized;
    int step;
    int dir;
    TickType_t next_step;
} knight_state_t;

static flicker_state_t g_flicker = {0};
static wave_state_t g_wave = {0};
static knight_state_t g_knight = {0};

static int g_mode0_sequence = 0;  // 0=flicker, 1=wave
static int g_active_show_mode = -1;

static inline TickType_t now_ticks(void)
{
    return xTaskGetTickCount();
}

static void clear_show_states(void)
{
    memset(&g_flicker, 0, sizeof(g_flicker));
    memset(&g_wave, 0, sizeof(g_wave));
    memset(&g_knight, 0, sizeof(g_knight));
    g_mode0_sequence = 0;
    g_active_show_mode = -1;
}

static bool flicker_tick(void)
{
    const TickType_t blink_ticks = pdMS_TO_TICKS(40);
    const TickType_t cycle_ticks = pdMS_TO_TICKS(4000);
    TickType_t now = now_ticks();

    if (!g_flicker.initialized) {
        g_flicker.initialized = true;
        g_flicker.led_on = false;
        g_flicker.phase_deadline = 0;
        g_flicker.cycle_deadline = now + cycle_ticks;
        set_all(0);
    }

    if (now >= g_flicker.cycle_deadline) {
        g_flicker.initialized = false;
        set_all(0);
        return true;
    }

    if (now < g_flicker.phase_deadline) {
        return false;
    }

    if (!g_flicker.led_on) {
        g_flicker.bank = esp_random() % NUM_BANKS;
        set_all(0);
        set_bank_level(g_flicker.bank, BRIGHT);
        g_flicker.led_on = true;
    } else {
        set_bank_level(g_flicker.bank, 0);
        g_flicker.led_on = false;
    }

    g_flicker.phase_deadline = now + blink_ticks;
    return false;
}

static bool wave_tick(void)
{
    const TickType_t gap_ticks = pdMS_TO_TICKS(120);
    const TickType_t hold_ticks = pdMS_TO_TICKS(300);
    const TickType_t inter_loop_ticks = pdMS_TO_TICKS(150);
    const int pairs[4][2] = {
        {0, 1}, {2, 3}, {4, 5}, {6, 7}
    };
    TickType_t now = now_ticks();

    if (!g_wave.initialized) {
        g_wave.initialized = true;
        g_wave.phase = 0;
        g_wave.pair_index = 0;
        g_wave.loops_done = 0;
        g_wave.next_step = 0;
        set_all(0);
    }

    if (now < g_wave.next_step) {
        return false;
    }

    switch (g_wave.phase) {
        case 0:  // turn pairs on with spacing
            set_bank_level(pairs[g_wave.pair_index][0], BRIGHT);
            set_bank_level(pairs[g_wave.pair_index][1], BRIGHT);
            g_wave.pair_index++;
            if (g_wave.pair_index >= 4) {
                g_wave.phase = 1;
                g_wave.pair_index = 0;
                g_wave.next_step = now + hold_ticks;
            } else {
                g_wave.next_step = now + gap_ticks;
            }
            break;

        case 1:  // hold full wave
            g_wave.phase = 2;
            g_wave.pair_index = 0;
            g_wave.next_step = now;
            break;

        case 2:  // turn pairs off with spacing
            set_bank_level(pairs[g_wave.pair_index][0], 0);
            set_bank_level(pairs[g_wave.pair_index][1], 0);
            g_wave.pair_index++;
            if (g_wave.pair_index >= 4) {
                g_wave.loops_done++;
                if (g_wave.loops_done >= 3) {
                    g_wave.initialized = false;
                    set_all(0);
                    return true;
                }
                g_wave.phase = 3;
                g_wave.next_step = now + inter_loop_ticks;
            } else {
                g_wave.next_step = now + gap_ticks;
            }
            break;

        case 3:  // brief gap before next wave loop
        default:
            g_wave.phase = 0;
            g_wave.pair_index = 0;
            g_wave.next_step = now;
            break;
    }

    return false;
}

static bool knight_tick(void)
{
    const int order[8] = {0, 2, 4, 6, 1, 3, 5, 7};
    const TickType_t step_ticks = pdMS_TO_TICKS(30);
    TickType_t now = now_ticks();

    if (!g_knight.initialized) {
        g_knight.initialized = true;
        g_knight.step = 0;
        g_knight.dir = 1;
        g_knight.next_step = 0;
        set_all(0);
    }

    if (now < g_knight.next_step) {
        return false;
    }

    int current_bank = order[g_knight.step];
    int prev_step = g_knight.step - g_knight.dir;

    set_all(0);
    set_bank_level(current_bank, BRIGHT);
    if (prev_step >= 0 && prev_step < 8) {
        set_bank_level(order[prev_step], DIM);
    }

    g_knight.step += g_knight.dir;
    if (g_knight.step >= 8) {
        g_knight.dir = -1;
        g_knight.step = 6;
    } else if (g_knight.step < 0) {
        g_knight.dir = 1;
        g_knight.step = 1;
    }

    g_knight.next_step = now + step_ticks;
    return false;
}

static void show_mode_tick(int mode)
{
    if (mode != g_active_show_mode) {
        clear_show_states();
        g_active_show_mode = mode;
        set_all(0);
    }

    if (mode == 0) {
        if (g_mode0_sequence == 0) {
            if (flicker_tick()) {
                g_mode0_sequence = 1;
            }
        } else {
            if (wave_tick()) {
                g_mode0_sequence = 0;
            }
        }
    } else if (mode == 1) {
        (void)flicker_tick();
    } else if (mode == 2) {
        (void)wave_tick();
    } else if (mode == 3) {
        (void)knight_tick();
    }
}

// ======================= HTTP ========================

static esp_err_t root_handler(httpd_req_t *req)
{
    FILE *f = fopen("/spiffs/index.html", "r");
    if (f == NULL) {
        ESP_LOGE(TAG, "Failed to open /spiffs/index.html");
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "No index.html");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "text/html");

    char buf[512];
    size_t read_bytes;

    while ((read_bytes = fread(buf, 1, sizeof(buf), f)) > 0) {
        esp_err_t err = httpd_resp_send_chunk(req, buf, read_bytes);
        if (err != ESP_OK) {
            fclose(f);
            return err;
        }
    }

    fclose(f);
    return httpd_resp_send_chunk(req, NULL, 0);
}

esp_err_t init_spiffs()
{
    esp_vfs_spiffs_conf_t conf = {
        .base_path = "/spiffs",
        .partition_label = NULL,   // use the "spiffs" partition from partitions.csv
        .max_files = 5,
        .format_if_mount_failed = true
    };

    esp_err_t ret = esp_vfs_spiffs_register(&conf);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SPIFFS init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    size_t total = 0, used = 0;
    esp_spiffs_info(NULL, &total, &used);
    ESP_LOGI(TAG, "SPIFFS mounted, total=%d, used=%d", (int)total, (int)used);
    return ESP_OK;
}

static esp_err_t cmd_handler(httpd_req_t *req)
{
    char buf[32], param[8];
    if (httpd_req_get_url_query_str(req, buf, sizeof(buf)) == ESP_OK) {
        if (httpd_query_key_value(buf, "mode", param, sizeof(param)) == ESP_OK) {
            int parsed = atoi(param);
            if (parsed >= 0 && parsed <= MAX_MODE) {
                selected_mode = parsed;
                ESP_LOGW(TAG, "SHOW MODE CHANGE -> %d", selected_mode);
            } else {
                ESP_LOGW(TAG, "Ignoring invalid mode value: %d", parsed);
            }
        }
    }
    httpd_resp_send(req, "OK", 2);
    return ESP_OK;
}

static esp_err_t live_handler(httpd_req_t *req)
{
    int levels[NUM_BANKS];
    for (int i = 0; i < NUM_BANKS; i++) {
        levels[i] = ledc_get_duty(LEDC_HIGH_SPEED_MODE, LEDC_CHANNEL_0 + i);
    }

    int drl  = gpio_get_level(DRL_PIN);
    int brk  = gpio_get_level(BRAKE_PIN);
    int show = gpio_get_level(SHOW_MODE_SWITCH_PIN_1);

    char out[256];
    int len = snprintf(out, sizeof(out),
    "{\"b\":[%d,%d,%d,%d,%d,%d,%d,%d],"
    "\"d\":%d,\"k\":%d,\"m\":%d,\"s\":%d}",
    levels[0], levels[1], levels[2], levels[3],
    levels[4], levels[5], levels[6], levels[7],
    drl, brk, show ? 1 : 0, selected_mode);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, out, len);
    return ESP_OK;
}

static esp_err_t show_handler(httpd_req_t *req)
{
    FILE *f = fopen("/spiffs/showmode.html", "r");
    if (!f) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "showmode.html missing");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "text/html");

    char buf[512];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        httpd_resp_send_chunk(req, buf, n);
    }

    fclose(f);
    return httpd_resp_send_chunk(req, NULL, 0);
}

httpd_handle_t start_web()
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = 80;

    httpd_handle_t s = NULL;
    if (httpd_start(&s, &cfg) == ESP_OK) {
        httpd_uri_t root = { .uri = "/", .method = HTTP_GET, .handler = root_handler, .user_ctx = NULL };
        httpd_uri_t cmd  = { .uri = "/cmd", .method = HTTP_GET, .handler = cmd_handler, .user_ctx = NULL };
        httpd_uri_t live = { .uri = "/live", .method = HTTP_GET, .handler = live_handler, .user_ctx = NULL };
        httpd_uri_t showpage = { .uri = "/showmode.html", .method = HTTP_GET, .handler = show_handler, .user_ctx = NULL };
        httpd_register_uri_handler(s, &showpage);
        httpd_register_uri_handler(s, &root);
        httpd_register_uri_handler(s, &cmd);
        httpd_register_uri_handler(s, &live);
    }
    return s;
}

// ======================= WIFI AP ========================

esp_err_t wifi_ap()
{
    esp_err_t ret = esp_netif_init();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        return ret;
    }

    ret = esp_event_loop_create_default();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        return ret;
    }

    if (esp_netif_create_default_wifi_ap() == NULL) {
        return ESP_FAIL;
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ret = esp_wifi_init(&cfg);
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        return ret;
    }

    wifi_config_t wc = {0};
    strcpy((char*)wc.ap.ssid, "POLICE UNDERCOVER UNIT 637");
    wc.ap.ssid_len = strlen("POLICE UNDERCOVER UNIT 637");
    strcpy((char*)wc.ap.password, "lexus123");
    wc.ap.authmode = WIFI_AUTH_WPA_WPA2_PSK;
    wc.ap.max_connection = 5;

    ret = esp_wifi_set_mode(WIFI_MODE_AP);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = esp_wifi_set_config(WIFI_IF_AP, &wc);
    if (ret != ESP_OK) {
        return ret;
    }

    return esp_wifi_start();
}

// ======================= INPUT PINS ========================

void init_inputs()
{
    gpio_config_t io = {
        .intr_type = GPIO_INTR_DISABLE,
        .mode = GPIO_MODE_INPUT,
        .pin_bit_mask =
            (1ULL << DRL_PIN) |
            (1ULL << BRAKE_PIN) |
            (1ULL << SHOW_MODE_SWITCH_PIN_1),
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE
    };
    gpio_config(&io);
}

// ======================= MAIN LOOP ========================

void app_main()
{
    nvs_flash_init();

    esp_err_t spiffs_ok = init_spiffs();
    esp_err_t wifi_ok = wifi_ap();
    httpd_handle_t web = start_web();

    init_pwm();
    init_inputs();
    set_all(0);

    if (spiffs_ok != ESP_OK || wifi_ok != ESP_OK || web == NULL) {
        show_effects_enabled = false;
        ESP_LOGW(TAG, "Fail-safe active: show effects disabled (spiffs=%d wifi=%d web=%p)",
                 spiffs_ok, wifi_ok, (void *)web);
    }

    while (1) {
        int brk = gpio_get_level(BRAKE_PIN);
        int show_switch = gpio_get_level(SHOW_MODE_SWITCH_PIN_1);

        // Safety priority: BRAKE always overrides show logic.
        if (brk || !show_effects_enabled) {
            normal_mode();
            clear_show_states();
            selected_mode = 0;
        } else if (show_switch) {
            int mode = selected_mode;
            if (mode < 0 || mode > MAX_MODE) {
                mode = 0;
                selected_mode = 0;
            }
            show_mode_tick(mode);
        } else {
            normal_mode();
            clear_show_states();
            selected_mode = 0;
        }

        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
