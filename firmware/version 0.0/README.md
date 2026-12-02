# Version 0.0 — Intro & Kiểm chứng Phần cứng USB OTG (Arduino Core)

`version 0.0` là bước đệm thực hành trên **PlatformIO + Arduino Core** (`espressif32@6.10.0`, nền ESP-IDF `v4.4.7`) giúp bạn kiểm tra toàn bộ điều kiện phần cứng và hiểu rõ cơ chế hệ thống trước khi chuyển sang viết bộ nạp hoàn chỉnh ở `version 1.0` bằng **ESP-IDF v5.4**.

---

## 1. Chương trình này làm gì?

Khi nạp vào **ESP32-S3 N16R8 (Node Mẹ)**, chương trình thực hiện 4 việc song song mà **không ghi file**:

1. **Kiểm tra tài nguyên lúc khởi động:** In dung lượng Flash (`16 MB`), PSRAM (`8 MB OPI`), SRAM DMA trống lớn nhất và kiểm tra phân vùng `fw_storage` trong [partitions.csv](./partitions.csv).
2. **Chạy Tính năng 1 liên tục:** Blink LED tại chân `GPIO4` (có thể đổi ở biến `LED1_GPIO` trong [src/main.cpp](./src/main.cpp)) với chu kỳ **`0.001s` (`1000 µs` = `500 Hz`)** bằng `esp_timer` và theo dõi `Max Jitter` trên **Core 1**.
3. **Bật USB Host OTG thật trên `GPIO19/20` (Core 0):** Tự động phát hiện khi bạn cắm **ESP32 #2** vào cổng `USB` (Native OTG), thực hiện *Enumeration*, đọc `VID:PID`, tốc độ USB, chuỗi Manufacturer/Product/Serial và nhận diện chip cầu (`CP2102`, `CH340`, `CH343`, `FT232`, hoặc Native USB-Serial/JTAG `0x303A:0x1001`).
4. **Mô phỏng cơ chế đệm Ping-Pong DMA:** Đọc streaming `256 KB` từ phân vùng `fw_storage` luân phiên qua 2 buffer DMA cấp phát tĩnh (`4 KB x 2`), đánh dấu trạng thái phiên cắm (`session_handled`) để minh họa cách chống nạp lặp vô hạn.

---

## 2. Cách build & nạp bằng PlatformIO

> Lưu ý: Cắm cáp từ PC vào **cổng `COM` (UART)** của ESP32-S3, **không** cắm vào cổng `USB` (Native OTG).

```powershell
cd "firmware\version 0.0"
pio run -t upload
pio device monitor -b 115200
```

---

## 3. Checklist kiểm chứng trước khi lên `version 1.0`

Sau khi nạp `version 0.0` và mở Serial Monitor (`115200 baud`), thực hiện kiểm tra 4 điểm sau:

- [ ] **Phân vùng & Bộ nhớ:** Log khởi động báo đúng `Flash: 16.00 MB`, `PSRAM: 8.00 MB` và tìm thấy `Partition 'fw_storage': OK`.
- [ ] **Cáp OTG & Nguồn `VBUS`:** Khi cắm đầu chuyển **USB-C OTG** vào cổng `USB` của Node Mẹ rồi nối sang ESP32 #2, Serial Monitor hiện ngay khối `>>> [PHAT HIEN THIET BI MOI ...] <<<` *(nếu im lặng: kiểm tra lại pad hàn `USB-OTG`, cáp không được là C-to-C thẳng, và giữ `ARDUINO_USB_MODE=0` trong [platformio.ini](./platformio.ini))*.
- [ ] **Xác định đúng driver cho ESP32 #2:** Ghi lại `VID : PID` mà log in ra để khai báo đúng driver (`usb_host_cdc_acm`, `usb_host_cp210x_vcp`, `usb_host_ch34x_vcp`, hoặc `usb_host_ftdi_vcp`) trong `version 1.0`.
- [ ] **Tính năng 1 chạy song song:** Quan sát `LED toggles` tăng đều (~1000 lần/giây) và `DMA Free Max` không giảm qua nhiều lần cắm/rút cáp.
