/**
 * @file main.cpp
 * @brief Version 0.0 (Intro & Hardware Verification) - Buoc dem truoc khi vao du an that (ESP-IDF v5.x)
 *
 * Muc tieu cua version 0.0 tren Arduino Core (ESP-IDF v4.4.7):
 *   1. Kiem chung cau hinh phan cung ESP32-S3 N16R8 (16 MB Flash, 8 MB OPI PSRAM, phan vung fw_storage).
 *   2. Giu Serial debug di qua cong COM/UART (ARDUINO_USB_MODE=0) de nhuong GPIO19/20 cho USB OTG Host.
 *   3. Chay song song Tinh nang 1 (Blink LED 0.001s = 1 ms) tren Core 1 + esp_timer va do Max Jitter.
 *   4. Khoi chay USB Host that tren GPIO19/20 (Core 0), phat hien cam/rut ESP32 #2, doc VID/PID & String Descriptor
 *      de xac minh cap OTG, nguon VBUS va xac dinh dung driver can dung khi sang version 1.0 (ESP-IDF).
 *   5. Cap phat tinh cap Ping-Pong Buffer (MALLOC_CAP_DMA) va mo phong doc streaming tu fw_storage (khong ghi file).
 */

#include <Arduino.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_chip_info.h"
#include "usb/usb_host.h"

/* ======================== CAU HINH PHAN CUNG & THAM SO ======================== */
// Doi dung chan LED don tren bo ESP32-S3 của ban (luu y tranh GPIO19/20 cua USB OTG)
static const gpio_num_t LED1_GPIO          = GPIO_NUM_4;
static const uint64_t   BLINK_PERIOD_US    = 1000;          // 0.001s = 1 ms (song vuong 500 Hz)
static const size_t     CHUNK_SIZE         = 4096;          // Kich thuoc moi khoi streaming (4 KB)
static const size_t     PING_PONG_COUNT    = 2;
static const size_t     DRY_RUN_READ_BYTES = (256 * 1024);  // Mo phong doc 256 KB tu fw_storage

/* ======================== BIEN TOAN CUC & TRANG THAI ========================= */
typedef struct {
    usb_host_client_handle_t client_hdl;
    usb_device_handle_t      dev_hdl;
    uint8_t                  pending_dev_addr;
    volatile bool            has_new_dev;
    volatile bool            dev_gone;
    volatile bool            session_handled;
    uint32_t                 plug_cycles;
} usb_app_state_t;

typedef struct {
    volatile uint32_t toggle_count;
    volatile int64_t  last_us;
    volatile int64_t  max_jitter_us;
    volatile int      led_level;
} feature1_stats_t;

static usb_app_state_t    s_usb_state       = {};
static feature1_stats_t   s_f1_stats        = {};
static uint8_t           *s_dma_buf[PING_PONG_COUNT] = { nullptr, nullptr };
static SemaphoreHandle_t  s_host_ready_sem  = nullptr;
static const esp_partition_t *s_fw_part     = nullptr;

/* ======================== HELPER CHUYEN CHUOI & NHAN DIEN ==================== */

static void usb_str_to_ascii(const usb_str_desc_t *desc, char *out, size_t out_len)
{
    if (out_len == 0) {
        return;
    }
    if (desc == nullptr || desc->bLength <= 2) {
        strncpy(out, "(khong co)", out_len - 1);
        out[out_len - 1] = '\0';
        return;
    }

    size_t num_chars = (desc->bLength - 2) / 2;
    size_t copy_len = (num_chars < (out_len - 1)) ? num_chars : (out_len - 1);
    for (size_t i = 0; i < copy_len; i++) {
        uint16_t ch = desc->wData[i];
        out[i] = (ch >= 0x20 && ch <= 0x7E) ? static_cast<char>(ch) : '?';
    }
    out[copy_len] = '\0';
}

static const char *usb_speed_to_str(usb_speed_t speed)
{
    switch (speed) {
        case USB_SPEED_LOW:
            return "Low-Speed (1.5 Mbps)";
        case USB_SPEED_FULL:
            return "Full-Speed (12 Mbps)";
        default:
            return "Khac";
    }
}

static void identify_target_bridge(uint16_t vid, uint16_t pid)
{
    Serial.print("[NHAN DIEN] ");
    if (vid == 0x303A && pid == 0x1001) {
        Serial.println("ESP32-S3 / C3 / C6 Native USB-Serial/JTAG");
        Serial.println("  -> Sang version 1.0 (IDF): dung driver 'usb_host_cdc_acm'");
        Serial.println("  -> Bootloader offset: 0x0 | Luu y chong Re-enumeration khi reset");
    } else if (vid == 0x10C4 && pid == 0xEA60) {
        Serial.println("Silicon Labs CP2102 / CP2104 UART Bridge");
        Serial.println("  -> Sang version 1.0 (IDF): dung driver 'usb_host_cp210x_vcp'");
        Serial.println("  -> Bootloader offset: 0x1000 (ESP32 classic) hoac 0x0 (S3/C3)");
    } else if (vid == 0x1A86 && pid == 0x7523) {
        Serial.println("WCH CH340 UART Bridge");
        Serial.println("  -> Sang version 1.0 (IDF): dung driver 'usb_host_ch34x_vcp'");
    } else if (vid == 0x1A86 && pid == 0x55D3) {
        Serial.println("WCH CH343 UART Bridge");
        Serial.println("  -> Sang version 1.0 (IDF): dung driver 'usb_host_ch34x_vcp'");
    } else if (vid == 0x0403 && pid == 0x6001) {
        Serial.println("FTDI FT232 UART Bridge");
        Serial.println("  -> Sang version 1.0 (IDF): dung driver 'usb_host_ftdi_vcp'");
    } else {
        Serial.printf("Thiet bi USB khac (VID=0x%04X, PID=0x%04X)\n", vid, pid);
        Serial.println("  -> Kiem tra lai VID/PID de chon driver VCP tuong ung trong version 1.0");
    }
}

/* ======================== TONG QUAN PHAN CUNG LUC KHOI DONG ================= */

static void print_hardware_intro(void)
{
    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);

    Serial.println();
    Serial.println("=================================================================");
    Serial.println("  USB OTG ESP32-S3 FLASHER - VERSION 0.0 (INTRO & HARDWARE CHECK)");
    Serial.println("=================================================================");
    Serial.printf("Chip: ESP32-S3 | Cores: %d | Rev: %d\n", chip_info.cores, chip_info.revision);
    Serial.printf("Flash: %.2f MB | PSRAM: %.2f MB (Free: %.2f MB)\n",
                  ESP.getFlashChipSize() / (1024.0f * 1024.0f),
                  ESP.getPsramSize() / (1024.0f * 1024.0f),
                  ESP.getFreePsram() / (1024.0f * 1024.0f));
    Serial.printf("Internal Heap Free: %u B | DMA Largest Block: %u B\n",
                  static_cast<unsigned>(ESP.getFreeHeap()),
                  static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL)));

    s_fw_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "fw_storage");
    if (s_fw_part != nullptr) {
        Serial.printf("Partition 'fw_storage': OK (Offset=0x%06X, Size=%.2f MB)\n",
                      static_cast<unsigned>(s_fw_part->address),
                      s_fw_part->size / (1024.0f * 1024.0f));
    } else {
        Serial.println("Partition 'fw_storage': KHONG TIM THAY (kiem tra partitions.csv)");
    }
    Serial.println("-----------------------------------------------------------------");
}

/* ======================== TINH NANG 1: BLINK LED 0.001S ===================== */

static void blink_1ms_timer_cb(void *arg)
{
    (void)arg;
    int64_t now_us = esp_timer_get_time();
    if (s_f1_stats.last_us > 0) {
        int64_t delta_us = now_us - s_f1_stats.last_us;
        int64_t jitter_us = delta_us - static_cast<int64_t>(BLINK_PERIOD_US);
        if (jitter_us < 0) {
            jitter_us = -jitter_us;
        }
        if (jitter_us > s_f1_stats.max_jitter_us) {
            s_f1_stats.max_jitter_us = jitter_us;
        }
    }
    s_f1_stats.last_us = now_us;

    int next_level = !s_f1_stats.led_level;
    s_f1_stats.led_level = next_level;
    gpio_set_level(LED1_GPIO, next_level);
    s_f1_stats.toggle_count++;
}

static void start_feature1_blink_1ms(void)
{
    gpio_reset_pin(LED1_GPIO);
    gpio_set_direction(LED1_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(LED1_GPIO, 0);

    esp_timer_create_args_t timer_args = {};
    timer_args.callback = &blink_1ms_timer_cb;
    timer_args.name     = "blink_1ms";

    esp_timer_handle_t blink_timer = nullptr;
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &blink_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(blink_timer, BLINK_PERIOD_US));

    Serial.printf("[TINH NANG 1] Blink LED GPIO%d chu ky 0.001s (500 Hz) da bat.\n",
                  static_cast<int>(LED1_GPIO));
}

/* Task giam sat Tinh nang 1 chay rieng tren Core 1 de chung minh Dual-Core */
static void feature1_monitor_task(void *arg)
{
    (void)arg;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        if (!s_usb_state.has_new_dev) {
            Serial.printf("[Core %d | Tinh nang 1] LED toggles=%lu | Max Jitter=%lld us | DMA Free Max=%u B\n",
                          xPortGetCoreID(),
                          static_cast<unsigned long>(s_f1_stats.toggle_count),
                          static_cast<long long>(s_f1_stats.max_jitter_us),
                          static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL)));
        }
    }
}

/* ======================== MO PHONG PING-PONG STREAMING ====================== */

static void run_ping_pong_dry_run(void)
{
    if (s_fw_part == nullptr || s_dma_buf[0] == nullptr || s_dma_buf[1] == nullptr) {
        Serial.println("[DRY-RUN] Bo qua vi thieu fw_storage hoac DMA buffer.");
        return;
    }

    size_t total_to_read = (s_fw_part->size < DRY_RUN_READ_BYTES) ? s_fw_part->size : DRY_RUN_READ_BYTES;
    size_t offset = 0;
    int buf_idx = 0;

    int64_t jitter_before = s_f1_stats.max_jitter_us;
    s_f1_stats.max_jitter_us = 0;

    int64_t t_start = esp_timer_get_time();
    while (offset < total_to_read) {
        size_t chunk = ((total_to_read - offset) > CHUNK_SIZE) ? CHUNK_SIZE : (total_to_read - offset);
        esp_err_t err = esp_partition_read(s_fw_part, offset, s_dma_buf[buf_idx], chunk);
        if (err != ESP_OK) {
            Serial.printf("[DRY-RUN] Loi esp_partition_read: %s\n", esp_err_to_name(err));
            break;
        }
        offset += chunk;
        buf_idx ^= 1;   // Luan phien 2 DMA buffer (Ping <-> Pong)
    }
    int64_t t_end = esp_timer_get_time();

    float elapsed_ms = (t_end - t_start) / 1000.0f;
    float speed_kbps = (elapsed_ms > 0.0f) ? ((offset / 1024.0f) / (elapsed_ms / 1000.0f)) : 0.0f;

    Serial.printf("[DRY-RUN] Da doc streaming %u KB tu fw_storage qua Ping-Pong DMA trong %.2f ms (%.1f KB/s)\n",
                  static_cast<unsigned>(offset / 1024), elapsed_ms, speed_kbps);
    Serial.printf("[DRY-RUN] Max Jitter Tinh nang 1 trong luc doc=%lld us (truoc do=%lld us) | DMA Free Max=%u B\n",
                  static_cast<long long>(s_f1_stats.max_jitter_us),
                  static_cast<long long>(jitter_before),
                  static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL)));
}

/* ======================== USB HOST OTG TREN CORE 0 ========================== */

static void client_event_cb(const usb_host_client_event_msg_t *event_msg, void *arg)
{
    usb_app_state_t *state = static_cast<usb_app_state_t *>(arg);
    switch (event_msg->event) {
        case USB_HOST_CLIENT_EVENT_NEW_DEV:
            state->pending_dev_addr = event_msg->new_dev.address;
            state->has_new_dev = true;
            break;
        case USB_HOST_CLIENT_EVENT_DEV_GONE:
            state->dev_gone = true;
            break;
        default:
            break;
    }
}

static void usb_host_lib_task(void *arg)
{
    (void)arg;
    usb_host_config_t host_cfg = {};
    host_cfg.skip_phy_setup = false;
    host_cfg.intr_flags     = ESP_INTR_FLAG_LEVEL1;

    ESP_ERROR_CHECK(usb_host_install(&host_cfg));
    Serial.printf("[Core %d | USB HOST] Da cai dat USB Host Library tren GPIO19(D-)/GPIO20(D+).\n",
                  xPortGetCoreID());
    Serial.println("[USB HOST] Hay cam dau chuyen USB-C OTG vao cong 'USB' noi sang ESP32 #2...");

    xSemaphoreGive(s_host_ready_sem);

    while (true) {
        uint32_t event_flags = 0;
        usb_host_lib_handle_events(portMAX_DELAY, &event_flags);
        if (event_flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            usb_host_device_free_all();
        }
    }
}

static void handle_new_usb_device(usb_app_state_t *state)
{
    state->has_new_dev = false;
    state->plug_cycles++;

    if (state->dev_hdl != nullptr) {
        usb_host_device_close(state->client_hdl, state->dev_hdl);
        state->dev_hdl = nullptr;
    }

    esp_err_t err = usb_host_device_open(state->client_hdl, state->pending_dev_addr, &state->dev_hdl);
    if (err != ESP_OK) {
        Serial.printf("[USB HOST] Loi mo thiet bi dia chi %u: %s\n",
                      state->pending_dev_addr, esp_err_to_name(err));
        return;
    }

    const usb_device_desc_t *dev_desc = nullptr;
    usb_device_info_t dev_info = {};
    ESP_ERROR_CHECK(usb_host_get_device_descriptor(state->dev_hdl, &dev_desc));
    ESP_ERROR_CHECK(usb_host_device_info(state->dev_hdl, &dev_info));

    char mfg[64];
    char prod[64];
    char serial[64];
    usb_str_to_ascii(dev_info.str_desc_manufacturer, mfg, sizeof(mfg));
    usb_str_to_ascii(dev_info.str_desc_product, prod, sizeof(prod));
    usb_str_to_ascii(dev_info.str_desc_serial_num, serial, sizeof(serial));

    Serial.println();
    Serial.printf(">>> [PHAT HIEN THIET BI MOI - Chu ky #%lu | Core %d] <<<\n",
                  static_cast<unsigned long>(state->plug_cycles), xPortGetCoreID());
    Serial.printf("  USB Addr    : %u | Speed: %s\n", dev_info.dev_addr, usb_speed_to_str(dev_info.speed));
    Serial.printf("  VID : PID   : 0x%04X : 0x%04X\n", dev_desc->idVendor, dev_desc->idProduct);
    Serial.printf("  Manufacturer: %s\n", mfg);
    Serial.printf("  Product     : %s\n", prod);
    Serial.printf("  Serial Num  : %s\n", serial);

    identify_target_bridge(dev_desc->idVendor, dev_desc->idProduct);

    if (!state->session_handled) {
        // O version 0.0: mo phong doc streaming tu fw_storage bang Ping-Pong DMA.
        // O version 1.0 (ESP-IDF): buoc nay se thay bang esp-serial-flasher nap firmware that sang ESP32 #2.
        run_ping_pong_dry_run();
        state->session_handled = true;
        Serial.println("[SESSION] Da danh dau 'session_handled=true' (chong nap lap lai cho den khi rut cap).");
    }
}

static void handle_usb_device_gone(usb_app_state_t *state)
{
    state->dev_gone = false;
    if (state->dev_hdl != nullptr) {
        usb_host_device_close(state->client_hdl, state->dev_hdl);
        state->dev_hdl = nullptr;
    }
    state->session_handled = false;
    Serial.println("<<< [USB HOST] Da rut cap ESP32 #2 -> Don sach handle & san sang cho luot cam tiep theo. >>>");
}

static void usb_client_task(void *arg)
{
    (void)arg;
    xSemaphoreTake(s_host_ready_sem, portMAX_DELAY);

    usb_host_client_config_t client_cfg = {};
    client_cfg.is_synchronous             = false;  // ESP-IDF v4.4 chi ho tro async
    client_cfg.max_num_event_msg          = 5;
    client_cfg.async.client_event_callback = client_event_cb;
    client_cfg.async.callback_arg          = &s_usb_state;

    ESP_ERROR_CHECK(usb_host_client_register(&client_cfg, &s_usb_state.client_hdl));

    while (true) {
        usb_host_client_handle_events(s_usb_state.client_hdl, pdMS_TO_TICKS(50));

        if (s_usb_state.has_new_dev) {
            handle_new_usb_device(&s_usb_state);
        }
        if (s_usb_state.dev_gone) {
            handle_usb_device_gone(&s_usb_state);
        }
    }
}

/* ======================== KHOI TAO CHUONG TRINH CHINH ======================= */

void setup()
{
    Serial.begin(115200);
    vTaskDelay(pdMS_TO_TICKS(1500));

    print_hardware_intro();

    // Cap phat tinh cap Ping-Pong Buffer DMA 1 lan duy nhat luc khoi dong
    for (size_t i = 0; i < PING_PONG_COUNT; i++) {
        s_dma_buf[i] = static_cast<uint8_t *>(
            heap_caps_malloc(CHUNK_SIZE, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
        assert(s_dma_buf[i] != nullptr);
    }
    Serial.printf("[MEMORY] Da cap phat tinh %u x %u B DMA Ping-Pong Buffer.\n",
                  static_cast<unsigned>(PING_PONG_COUNT), static_cast<unsigned>(CHUNK_SIZE));

    s_host_ready_sem = xSemaphoreCreateBinary();
    assert(s_host_ready_sem != nullptr);

    // 1. Bat ngay Tinh nang 1 (Blink LED 0.001s)
    start_feature1_blink_1ms();

    // 2. Tach Dual-Core: Core 0 chay USB Host, Core 1 giam sat Tinh nang 1
    xTaskCreatePinnedToCore(usb_host_lib_task,     "usb_host_lib", 4096, nullptr, 5, nullptr, 0);
    xTaskCreatePinnedToCore(usb_client_task,       "usb_client",   4096, nullptr, 4, nullptr, 0);
    xTaskCreatePinnedToCore(feature1_monitor_task, "f1_monitor",   3072, nullptr, 2, nullptr, 1);
}

void loop()
{
    // Chuong trinh chay bang FreeRTOS Tasks & esp_timer, khong chiem CPU trong loop()
    vTaskDelay(pdMS_TO_TICKS(1000));
}
