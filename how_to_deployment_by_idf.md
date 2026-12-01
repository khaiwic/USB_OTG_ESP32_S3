# Hướng dẫn Triển khai Hệ thống ESP32-S3 Nạp Firmware qua USB OTG bằng ESP-IDF

Tài liệu này hướng dẫn từng bước cách tổ chức mã nguồn, cấu hình phần cứng/phần mềm, biên dịch, nạp một lần từ PC và kiểm thử thực tế cho bài toán dùng **ESP32-S3 N16R8 (Node Mẹ)** làm mạch nạp độc lập qua USB OTG cho các bo mạch **ESP32 khác (Node Con)**.

> **Tài liệu liên quan:**
> * Yêu cầu, phản biện kiến trúc và chỉ số kiểm soát sai số: [OTG_USB_Problems.md](./OTG_USB_Problems.md)
> * Giải thích nguyên lý USB OTG, DWC2, `CC1`/`CC2`, DMA và Cache Lock: [USB_OTG_mean.md](./USB_OTG_mean.md)

---

## Tổng quan quy trình triển khai

```mermaid
flowchart LR
    S1["1. Chuẩn bị ESP-IDF & Phần cứng"] --> S2["2. Tổ chức 2 project trong firmware/"]
    S2 --> S3["3. Build & nén .bin cho Node Con"]
    S3 --> S4["4. Cấu hình Component, Partition & sdkconfig Node Mẹ"]
    S4 --> S5["5. Cài đặt Dual-Core, Ping-Pong & USB Flasher"]
    S5 --> S6["6. Nạp 1 lần qua cổng COM & Chạy độc lập"]
    S6 --> S7["7. Benchmark 20 chu kỳ & Troubleshooting"]
```

---

## Bước 1 — Chuẩn bị môi trường ESP-IDF & Phần cứng

### 1.1. Phần mềm cần cài đặt
* **ESP-IDF phiên bản v5.2 – v5.4** (khuyến nghị `v5.3` hoặc `v5.4` để có bộ driver `usb_host_vcp` và `esp-serial-flasher` ổn định nhất).
* Trên Windows: dùng **ESP-IDF PowerShell / CMD** (hoặc **VS Code + ESP-IDF Extension**), kèm **Python 3** đi sẵn trong bộ cài ESP-IDF.
* Kiểm tra môi trường đã nạp sẵn biến `IDF_PATH`:
  ```powershell
  idf.py --version
  python --version
  ```

### 1.2. Checklist phần cứng bắt buộc
1. **Node Mẹ:** Bo mạch **ESP32-S3 N16R8** (16 MB Quad/Octal Flash, 8 MB Octal PSRAM, 2 cổng Type-C: `COM/UART` và `USB` Native OTG).
2. **Cấp nguồn `VBUS` qua pad `USB-OTG`:**
   * Hàn chập pad `USB-OTG` ở mặt dưới bo mạch ESP32-S3 để xuất nguồn `5V` ra chân `VBUS` của cổng `USB` OTG (hoặc cấp nguồn `5V` rời trực tiếp cho ESP32 #2).
   * **Cảnh báo an toàn:** Khi đã hàn chập pad `USB-OTG` và đang cấp nguồn ngoài qua cổng `COM` hoặc chân `5V`, tuyệt đối **không** cắm cổng `USB` OTG vào máy tính để tránh xung đột nguồn ngược.
3. **Nguồn & Cáp kết nối:**
   * Nguồn `5V–2A` ổn định (đảm bảo áp tại đầu vào ESP32 #2 luôn `> 4.75V` kể cả khi xóa Flash).
   * Dùng **đầu chuyển USB-C OTG (đầu C đực ra USB-A cái)** cắm vào cổng `USB` của ESP32-S3 #1, nối qua dây **USB-A sang USB-C / Micro-USB** ngắn, lõi to tới ESP32 #2 (không dùng cáp USB-C to USB-C nối thẳng vì cả 2 mạch đều có trở `Rd = 5.1 kΩ`).
4. **Xác định loại giao tiếp USB của Node Con (ESP32 #2):**
   * **Nhóm A — Qua chip cầu UART rời:** `CP2102`/`CP2104` (Silicon Labs), `CH340`/`CH343` (WCH), `FT232` (FTDI). Cần thêm các driver `usb_host_*_vcp` tương ứng.
   * **Nhóm B — Native USB-Serial/JTAG tích hợp:** ESP32-S3, ESP32-C3, ESP32-C6 cắm trực tiếp vào cổng USB native (`VID 0x303A / PID 0x1001`). Dùng trực tiếp `usb_host_cdc_acm` (và lưu ý xử lý Re-enumeration sau khi reset).

---

## Bước 2 — Tổ chức cấu trúc thư mục dự án trong `firmware/`

Tách riêng mã nguồn của **Tính năng 2** (chạy trên Node Con) và **Node Mẹ** (chạy Tính năng 1 + USB Host Flasher) thành 2 project ESP-IDF độc lập trong thư mục `firmware/`:

```text
USB_OTG_ESP32_S3/
├── OTG_USB_Problems.md
├── USB_OTG_mean.md
├── how_to_deployment_by_idf.md
└── firmware/
    ├── target_app/                 # Project ESP-IDF cho ESP32 #2 (Tính năng 2)
    │   ├── CMakeLists.txt
    │   ├── sdkconfig.defaults
    │   └── main/
    │       ├── CMakeLists.txt
    │       └── main.c
    └── host_flasher/               # Project ESP-IDF cho ESP32-S3 #1 (Node Mẹ)
        ├── CMakeLists.txt
        ├── partitions.csv          # Phân vùng 16 MB (có vùng fw_storage chứa .bin)
        ├── sdkconfig.defaults      # Cấu hình 16MB Flash, 8MB Octal PSRAM, UART0 Console
        ├── binaries/               # Chứa bootloader.bin, partition-table.bin, target_app.bin(.zlib)
        └── main/
            ├── CMakeLists.txt
            ├── idf_component.yml   # Khai báo esp-serial-flasher & usb_host_vcp
            └── main.c
```

---

## Bước 3 — Build & Tối ưu Firmware Đích (`firmware/target_app`)

### 3.1. Cấu hình `firmware/target_app/sdkconfig.defaults`
Để mạch đích không bị *bootloop* dù đã nạp khớp MD5 (sai chế độ SPI hoặc xung nhịp quá cao) và giảm dung lượng file `.bin`:

```ini
# Chế độ SPI Flash an toàn cho đa số mạch ESP32 đích
CONFIG_ESPTOOLPY_FLASHMODE_DIO=y
CONFIG_ESPTOOLPY_FLASHFREQ_40M=y

# Tối ưu kích thước file .bin (-Os) và giảm log thừa
CONFIG_COMPILER_OPTIMIZATION_SIZE=y
CONFIG_LOG_DEFAULT_LEVEL_WARN=y
```

### 3.2. Biên dịch và xác định Offset Flash của Node Con
Chạy trong thư mục `firmware/target_app` (thay `<chip_dich>` bằng `esp32`, `esp32s3`, `esp32c3`... tùy mạch #2):

```powershell
cd firmware/target_app
idf.py set-target <chip_dich>
idf.py build
```

Sau khi build xong, kiểm tra lại bảng offset chính xác trong file `build/flash_args`:

| Thành phần firmware đích | File nguồn trong `build/` | Offset cho `esp32` (classic) | Offset cho `esp32s3` / `esp32c3` / `esp32c6` |
| :--- | :--- | :--- | :--- |
| **Bootloader** | `bootloader/bootloader.bin` | `0x1000` | `0x0` |
| **Partition Table** | `partition_table/partition-table.bin` | `0x8000` | `0x8000` |
| **Application (Tính năng 2)** | `target_app.bin` | `0x10000` | `0x10000` |

> **Lưu ý quan trọng:** Nhầm lẫn offset `bootloader.bin` (`0x1000` vs `0x0`) giữa dòng ESP32 classic và ESP32-S3/C3 là nguyên nhân hàng đầu khiến Node Con **bootloop dù quá trình nạp báo khớp MD5 100%**. Ngoài ra, các mạch cùng dòng chip và cùng cấu hình Flash có thể dùng chung 1 bản `bootloader.bin` và `partition-table.bin` để tiết kiệm bộ nhớ Node Mẹ.

### 3.3. Nén trước `.bin` bằng `zlib` (giảm 40–60% dung lượng & thời gian nạp)
Khi dùng API nạp nén `esp_loader_flash_deflate_*` của `esp-serial-flasher`, ta nén trước các file `.bin` trên PC bằng thư viện `zlib` chuẩn của Python (tương thích định dạng deflate mà ROM Bootloader/stub của ESP32 giải nén):

```python
# compress_bin.py - Chạy trên PC để tạo file .bin.zlib đưa vào firmware/host_flasher/binaries/
import pathlib
import zlib

SRC_DIR = pathlib.Path("firmware/target_app/build")
OUT_DIR = pathlib.Path("firmware/host_flasher/binaries")
OUT_DIR.mkdir(parents=True, exist_ok=True)

files = {
    "bootloader.bin": SRC_DIR / "bootloader/bootloader.bin",
    "partition-table.bin": SRC_DIR / "partition_table/partition-table.bin",
    "target_app.bin": SRC_DIR / "target_app.bin",
}

for name, src_path in files.items():
    raw_data = src_path.read_bytes()
    compressed = zlib.compress(raw_data, level=9)
    out_path = OUT_DIR / f"{name}.zlib"
    out_path.write_bytes(compressed)
    ratio = (1 - len(compressed) / len(raw_data)) * 100
    print(f"{name}: {len(raw_data)} B -> {len(compressed)} B (giảm {ratio:.1f}%)")
```

> **Lưu ý khi benchmark:** Không dùng file đệm toàn `0x00` để đo tốc độ nén `zlib` vì sẽ cho tỷ lệ nén ảo (>99%). Luôn đo trên firmware biên dịch thật hoặc dữ liệu ngẫu nhiên (tỷ lệ nén thực tế khoảng `40–55%`).

---

## Bước 4 — Cấu hình Dự án Node Mẹ (`firmware/host_flasher`)

### 4.1. Khai báo phụ thuộc (`main/idf_component.yml`)
Tạo file `firmware/host_flasher/main/idf_component.yml` với các gói chính thức từ **ESP Component Registry**:

```yaml
dependencies:
  idf: ">=5.2.0"
  espressif/esp-serial-flasher: "^2.1.0"
  espressif/usb_host_cdc_acm: "^2.0.0"
  espressif/usb_host_vcp: "^1.0.0"
  # Giữ các driver chip cầu UART mà mạch ESP32 #2 thực tế sử dụng:
  espressif/usb_host_cp210x_vcp: "^2.2.0"
  espressif/usb_host_ch34x_vcp: "^2.2.1"
  espressif/usb_host_ftdi_vcp: "^2.2.0"
```

Hoặc thêm nhanh bằng CLI trong thư mục `firmware/host_flasher`:

```powershell
idf.py add-dependency "espressif/esp-serial-flasher^2.1.0"
idf.py add-dependency "espressif/usb_host_vcp^1.0.0"
idf.py add-dependency "espressif/usb_host_cdc_acm^2.0.0"
idf.py add-dependency "espressif/usb_host_cp210x_vcp^2.2.0"
idf.py add-dependency "espressif/usb_host_ch34x_vcp^2.2.1"
```

> **Lưu ý về phiên bản `esp-serial-flasher` (v1.x vs v2.x):**
> * **v1.x:** Chọn giao tiếp lúc biên dịch qua Kconfig (`SERIAL_FLASHER_INTERFACE_USB` trong `idf.py menuconfig -> Component config -> Serial Flasher`).
> * **v2.x:** Cấu hình giao tiếp linh hoạt lúc runtime qua port init (`loader_port_esp32_usb_cdc_acm_init()` / `esp_loader_init_serial()`). Để dùng nhóm hàm nén `esp_loader_flash_deflate_*`, cần kết nối kèm stub bằng `esp_loader_connect_with_stub()` (bật hỗ trợ deflate/stub trong `idf.py menuconfig -> Component config -> Serial Flasher` nếu cấu hình yêu cầu). Tham khảo thêm code mẫu đầy đủ bên trong `managed_components/espressif__esp-serial-flasher/examples/` sau lần chạy `idf.py reconfigure` đầu tiên.

### 4.2. Thiết kế Bảng phân vùng 16 MB (`partitions.csv`)
Để lưu được nhiều firmware con và đọc streaming bằng `esp_partition_read()` mà **không** bị giới hạn ánh xạ MMU/DROM như `EMBED_FILES`, tạo file `firmware/host_flasher/partitions.csv`:

```csv
# Name,       Type, SubType,  Offset,   Size,     Flags
nvs,          data, nvs,      0x9000,   0x6000,
phy_init,     data, phy,      0xf000,   0x1000,
factory,      app,  factory,  0x10000,  0x380000,
fw_storage,   data, 0x40,     0x390000, 0xC70000,
```

* Phân vùng `factory` (`3.5 MB`): Chứa chương trình Node Mẹ (Tính năng 1 + USB Host + `esp-serial-flasher` + Wi-Fi/BLE nếu có).
* Phân vùng `fw_storage` (`~12.4 MB`, subtype tùy chỉnh `0x40`): Lưu danh sách các file `.bin` (hoặc `.bin.zlib`) theo cấu trúc Raw Partition căn lề `4 KB` (4096 byte) — hoặc đổi `SubType` thành `spiffs` / dùng `LittleFS` nếu muốn quản lý theo tên file và so sánh chi phí dung lượng trong thí nghiệm 2.

**Cách đóng gói & nạp dữ liệu vào `fw_storage`:**
* **Cách 1 (Raw Partition — nhẹ nhất, không tốn metadata):** Ghép bảng header nhỏ (tên, offset, kích thước gốc, kích thước nén, địa chỉ Flash đích, MD5) + các khối `.bin.zlib` căn lề `4096 B` thành 1 file `fw_storage.bin`, sau đó ghi thẳng xuống địa chỉ `0x390000` bằng `esptool.py` hoặc `parttool.py`.
* **Cách 2 (LittleFS):** Dùng component `joltwallet/littlefs` và `littlefs_create_partition_image(...)` trong `CMakeLists.txt` để tự động đóng gói thư mục `binaries/` và nạp cùng `idf.py flash`.

### 4.3. Cấu hình `firmware/host_flasher/sdkconfig.defaults` cho ESP32-S3 N16R8
```ini
# 1. Cấu hình Flash 16 MB & Partition Table tùy chỉnh
CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y
CONFIG_PARTITION_TABLE_CUSTOM=y
CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.csv"

# 2. Kích hoạt 8 MB Octal PSRAM (chuẩn module N16R8)
CONFIG_SPIRAM=y
CONFIG_SPIRAM_MODE_OCT=y
CONFIG_SPIRAM_SPEED_80M=y

# 3. Giữ Console debug qua cổng UART0 (COM) để nhường GPIO19/20 cho USB OTG Host
CONFIG_ESP_CONSOLE_UART_DEFAULT=y

# 4. Bật hỗ trợ USB Hub 1 tầng nếu triển khai mô hình Sao (2-3 Node Con)
CONFIG_USB_HOST_HUBS_SUPPORTED=y

# 5. Đảm bảo Task Watchdog đủ an toàn khi test truyền khối lớn
CONFIG_ESP_TASK_WDT_TIMEOUT_S=10
```

> **Kiểm tra cấu hình Flasher:** Sau khi chạy `idf.py set-target esp32s3`, chạy `idf.py menuconfig` và kiểm tra mục `Component config -> Serial Flasher` để đối chiếu đúng tên cờ cho phiên bản `esp-serial-flasher` vừa tải về (như hỗ trợ MD5 check, stub/deflate, timeout hoặc `trials` kích xung DTR/RTS).

---

## Bước 5 — Kiến trúc mã nguồn chính trên Node Mẹ (`main/main.c`)

Thiết kế `main/main.c` của `host_flasher` cần đảm bảo 4 nguyên tắc kỹ thuật từ [OTG_USB_Problems.md](./OTG_USB_Problems.md):

1. **Phân quyền Dual-Core (`xTaskCreatePinnedToCore`):**
   * **Core 0:** `usb_host_task` (chạy `usb_host_lib_handle_events`) và `flasher_task` (streaming firmware qua USB).
   * **Core 1:** `feature1_task` (chạy Tính năng 1).
2. **Tránh Cache Lock khi Core 1 ghi Flash:** Tạo cờ/Mutex (`g_flashing_active` hoặc Semaphore). Khi `flasher_task` bắt đầu nạp, bật `g_flashing_active = true` để `feature1_task` tạm hoãn ghi NVS/LittleFS cho tới khi nạp xong.
3. **Cấp phát tĩnh Ping-Pong Buffer một lần duy nhất lúc khởi động:** Dùng `heap_caps_malloc(CHUNK_SIZE, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL)` cho 2 buffer (`buf_a`, `buf_b`, kích thước `1–4 KB`), tuyệt đối không `malloc`/`free` lặp lại theo từng lần cắm cáp để tránh phân mảnh DMA Heap (`ESP_ERR_NO_MEM`).
4. **Chống vòng lặp nạp lại vô hạn:**
   * Với ESP32 #2 dùng **chip cầu UART rời**: giữ cờ `flashed_in_session = true` ngay khi nạp xong; chỉ reset về `false` khi nhận sự kiện rút cáp vật lý (`DEV_GONE` / disconnect callback).
   * Với ESP32 #2 dùng **Native USB-Serial/JTAG** (có *re-enumeration* khi reset sang App): đọc **USB Serial Number string descriptor** (hoặc địa chỉ MAC) ở pha enumeration để bỏ qua thiết bị vừa nạp thành công cho tới khi rút cáp.

### Khung code minh họa (`firmware/host_flasher/main/main.c`)

```c
#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "usb/usb_host.h"
#include "esp_loader.h"

#define TAG               "OTG_FLASHER"
#define CHUNK_SIZE        4096
#define PING_PONG_COUNT   2

static uint8_t *s_dma_buf[PING_PONG_COUNT];
static volatile bool s_flashing_active = false;
static SemaphoreHandle_t s_target_ready_sem = NULL;

/* Task 1 (Core 0): Vòng lặp sự kiện USB Host Library */
static void usb_host_task(void *arg)
{
    const usb_host_config_t host_cfg = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LEVEL1,
    };
    ESP_ERROR_CHECK(usb_host_install(&host_cfg));

    // Khởi tạo usb_host_cdc_acm / usb_host_vcp và đăng ký callback cắm/rút:
    // - Khi thiết bị mới kết nối (và chưa nằm trong danh sách vừa nạp xong): xSemaphoreGive(s_target_ready_sem)
    // - Khi rút cáp vật lý: xóa trạng thái đã nạp của phiên cắm
    while (1) {
        uint32_t event_flags = 0;
        usb_host_lib_handle_events(portMAX_DELAY, &event_flags);
        if (event_flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            usb_host_device_free_all();
        }
    }
}

/* Hàm mẫu nạp một ảnh firmware từ phân vùng fw_storage bằng Ping-Pong Buffer */
static esp_loader_error_t flash_image_from_partition(
    const esp_partition_t *part, size_t part_offset,
    uint32_t target_addr, size_t raw_size, size_t compressed_size)
{
    // 1. Kết nối tới ESP32 #2 (dùng esp_loader_connect_with_stub nếu nạp nén zlib)
    esp_loader_connect_args_t conn_cfg = ESP_LOADER_CONNECT_DEFAULT();
    esp_loader_error_t err = esp_loader_connect_with_stub(&conn_cfg);
    if (err != ESP_LOADER_SUCCESS) {
        return err;
    }

    // 2. Bắt đầu nạp nén zlib (hoặc dùng esp_loader_flash_start nếu nạp raw)
    err = esp_loader_flash_deflate_start(target_addr, raw_size, compressed_size, CHUNK_SIZE);
    if (err != ESP_LOADER_SUCCESS) {
        return err;
    }

    // 3. Streaming từng khối 4 KB qua cặp buffer DMA đã cấp phát tĩnh
    size_t remaining = compressed_size;
    size_t cur_off = part_offset;
    int buf_idx = 0;

    while (remaining > 0) {
        size_t to_read = (remaining > CHUNK_SIZE) ? CHUNK_SIZE : remaining;
        ESP_ERROR_CHECK(esp_partition_read(part, cur_off, s_dma_buf[buf_idx], to_read));

        err = esp_loader_flash_deflate_write(s_dma_buf[buf_idx], to_read);
        if (err != ESP_LOADER_SUCCESS) {
            return err;
        }
        cur_off += to_read;
        remaining -= to_read;
        buf_idx ^= 1; // Đổi qua buffer còn lại (có thể tách Producer/Consumer task để chạy song song)
    }

    // 4. Kết thúc & kiểm tra MD5 Checksum
    return esp_loader_flash_deflate_finish(true);
}

/* Task 2 (Core 0): Điều phối nạp firmware khi có ESP32 #2 cắm vào */
static void flasher_task(void *arg)
{
    const esp_partition_t *fw_part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, 0x40, "fw_storage");
    assert(fw_part != NULL);

    while (1) {
        if (xSemaphoreTake(s_target_ready_sem, portMAX_DELAY) == pdTRUE) {
            s_flashing_active = true; // Tạm hoãn ghi NVS/LittleFS bên Core 1
            int64_t t_start = esp_timer_get_time();

            // Gọi flash_image_from_partition(...) lần lượt cho bootloader, partition-table, app
            // Sau đó đối chiếu MD5 (esp_loader_md5_verify) và gọi esp_loader_reset_target()

            int64_t t_end = esp_timer_get_time();
            s_flashing_active = false;

            // Chỉ in log tổng kết sau khi nạp xong để không tạo tải phụ Serial khi đo
            ESP_LOGI(TAG, "Hoan tat nap trong %.2f s | DMA free max: %u B",
                     (t_end - t_start) / 1e6f,
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
        }
    }
}

/* Task 3 (Core 1): Nghiệp vụ Tính năng 1 của Node Mẹ */
static void feature1_task(void *arg)
{
    while (1) {
        // Kiểm tra (!s_flashing_active) trước khi thực hiện ghi NVS/LittleFS để tránh Cache Lock
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void app_main(void)
{
    // Cấp phát tĩnh Ping-Pong Buffer một lần duy nhất lúc khởi động
    for (int i = 0; i < PING_PONG_COUNT; i++) {
        s_dma_buf[i] = heap_caps_malloc(CHUNK_SIZE, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        assert(s_dma_buf[i] != NULL);
    }

    s_target_ready_sem = xSemaphoreCreateBinary();
    assert(s_target_ready_sem != NULL);

    xTaskCreatePinnedToCore(usb_host_task, "usb_host", 4096, NULL, 5, NULL, 0);
    xTaskCreatePinnedToCore(flasher_task,  "flasher",  6144, NULL, 4, NULL, 0);
    xTaskCreatePinnedToCore(feature1_task, "feature1", 4096, NULL, 3, NULL, 1);
}
```

> **Gợi ý nâng cao hiệu năng Ping-Pong thật sự song song:** Khung trên đã dùng luân phiên 2 buffer DMA tĩnh để tránh phân mảnh heap. Để biến việc đọc Flash và truyền USB thành pipeline song song hoàn toàn, hãy tách 1 `flash_reader_task` đọc trước khối kế tiếp vào `s_dma_buf[next]` trong lúc `flasher_task` đang gọi `esp_loader_flash_deflate_write(s_dma_buf[cur], ...)` và đồng bộ qua 2 FreeRTOS Queue (`free_buf_queue` & `filled_buf_queue`).

---

## Bước 6 — Biên dịch, Nạp 1 lần từ PC và Vận hành độc lập

### 6.1. Biên dịch & Nạp Node Mẹ qua cổng `COM/UART`
Cắm cáp từ PC vào cổng **`COM`** (không cắm cổng `USB`) của ESP32-S3 #1, xác định cổng (ví dụ `COM5`), rồi chạy:

```powershell
cd firmware/host_flasher
idf.py set-target esp32s3
idf.py build
idf.py -p COM5 flash monitor
```

Nếu dùng **Raw Partition** tự đóng gói thành `fw_storage.bin`, nạp thêm phân vùng chứa firmware đích tại offset `0x390000`:

```powershell
parttool.py --port COM5 write_partition --partition-name=fw_storage --input binaries/fw_storage.bin
```

### 6.2. Kiểm tra vận hành độc lập (Standalone)
1. Rút cáp PC khỏi cổng `COM` (hoặc giữ nguyên chỉ để xem log debug trên Serial Monitor, nếu dùng nguồn ngoài ổn định `5V–2A`).
2. Cắm đầu chuyển **USB-C OTG (đực → USB-A cái)** vào cổng **`USB`** (Native OTG) của ESP32-S3 #1, nối cáp USB-A sang ESP32 #2.
3. Đo nhanh điện áp tại chân `5V` của ESP32 #2 bằng đồng hồ vạn năng: đảm bảo luôn **`> 4.75V`** khi bắt đầu xóa Flash.
4. Quan sát: ESP32 #1 tự phát hiện thiết bị, kích Download Mode, nạp `bootloader` + `partition-table` + `target_app`, kiểm tra MD5 và reset ESP32 #2 sang chạy **Tính năng 2** độc lập.

---

## Bước 7 — Quy trình Kiểm thử, Benchmark (20 chu kỳ) & Troubleshooting

### 7.1. Chuẩn hóa điều kiện đo (theo [OTG_USB_Problems.md](./OTG_USB_Problems.md#L75-L86))
* **Xóa trắng Flash mạch đích trước mỗi chu kỳ đo:** Đảm bảo không có sai lệch tốc độ do các sector vốn đã ở trạng thái `0xFF`:
  ```powershell
  esptool.py --port COM6 erase_flash
  ```
* **Tắt log liên tục trong lúc nạp:** Không gọi `ESP_LOGI` trong vòng lặp streaming `esp_loader_flash_*_write()`; chỉ lưu mốc `esp_timer_get_time()` vào RAM rồi in tổng kết sau khi xong.
* **Chạy tối thiểu 20 chu kỳ cắm/nạp/rút liên tiếp** và ghi lại bảng theo dõi 4 chỉ số định lượng:

| Chỉ số | Chu kỳ 1 | Chu kỳ 10 | Chu kỳ 20 | Mục tiêu / Ngưỡng đạt |
| :--- | :---: | :---: | :---: | :--- |
| **Tỷ lệ nạp thành công (`Success Rate`)** | — | — | — | `95% – 100%` (khớp MD5, chạy đúng Tính năng 2) |
| **Thông lượng thực tế (`KB/s`)** | — | — | — | So sánh Raw vs `zlib`, 1 buffer vs Ping-Pong |
| **Độ trễ tối đa Tính năng 1 (`Max Jitter`, ms)** | — | — | — | So sánh khi chạy độc lập vs khi nạp song song |
| **`heap_caps_get_largest_free_block(MALLOC_CAP_DMA)`** | Ghi lại | Ghi lại | Ghi lại | Không giảm dần (không rò rỉ/phân mảnh DMA heap) |

### 7.2. Bảng xử lý lỗi phổ biến (Troubleshooting)

| Hiện tượng / Mã lỗi | Nguyên nhân gốc rễ | Cách khắc phục |
| :--- | :--- | :--- |
| Cắm ESP32 #2 vào cổng `USB` không có phản ứng gì | Dùng nhầm cáp C-to-C thẳng (2 đầu cùng có `Rd = 5.1 kΩ`); hoặc chưa hàn pad `USB-OTG` nên mạch đích không có điện `5V`; hoặc Console đang chiếm USB-Serial/JTAG. | Dùng đầu chuyển **USB-C OTG** + cáp USB-A; hàn pad `USB-OTG` (hoặc cấp nguồn rời cho #2); đặt `CONFIG_ESP_CONSOLE_UART_DEFAULT=y`. |
| Lỗi `ESP_LOADER_ERROR_TIMEOUT` khi kết nối | Giá trị tụ trên chân `EN` của mạch đích lớn (`1–10 µF`) khiến xung `DTR`/`RTS` mặc định không kịp đưa chip vào Download Mode; hoặc thiếu driver `usb_host_*_vcp` đúng chip cầu. | Tăng thời gian giữ xung reset/boot hoặc tăng số lần thử lại (`trials`) trong cấu hình `esp-serial-flasher`; kiểm tra đúng `VID`/`PID` chip cầu (`CP210x`/`CH34x`/`FTDI`). |
| ESP32 #2 tự reset ngang giữa lúc xóa/ghi Flash | **Brownout** do dòng đỉnh `300–500 mA` làm tụt `VBUS < 4.5V` qua dây dài/nguồn yếu. | Dùng nguồn `5V–2A`, cáp ngắn lõi to, hoặc hàn thêm tụ lọc `100–470 µF` trên đường `5V` cấp ra OTG; kiểm tra áp đầu #2 `> 4.75V`. |
| Nạp báo khớp MD5 100% nhưng ESP32 #2 bị **bootloop** | Nạp sai offset `bootloader.bin` (`0x1000` vs `0x0`), hoặc firmware đích biên dịch chế độ Flash `QIO`/`80 MHz` không tương thích mạch đích. | Kiểm tra lại offset theo bảng Bước 3.2; biên dịch lại `target_app` ở chế độ an toàn `DIO`, `40 MHz`. |
| Tính năng 1 giật lag mạnh (`Max Jitter` cao) hoặc dính `TWDT` | Core 1 ghi NVS/LittleFS đúng lúc đang nạp làm **khóa Cache SPI Flash** trên cả Core 0 và Core 1. | Tạm hoãn tác vụ ghi Flash ở Core 1 bằng cờ `s_flashing_active`/Mutex trong suốt thời gian nạp; tăng `CONFIG_ESP_TASK_WDT_TIMEOUT_S`. |
| Nạp xong tự động nạp lại liên tục (vòng lặp vô hạn) | Mạch đích dùng Native USB (như ESP32-S3/C3) bị *re-enumerate* sau reset; hoặc không lưu trạng thái phiên cắm. | Lưu Serial Number/MAC của mạch vừa nạp thành công trong RAM và chỉ xóa trạng thái đó khi rút cáp vật lý. |
