# Tổng hợp Kỹ thuật: Hệ thống ESP32-S3 Nạp Firmware cho ESP32 qua USB OTG

Tài liệu này tóm tắt toàn bộ quá trình phân tích yêu cầu, thiết kế phần cứng, tính toán tài nguyên, phản biện kịch bản thử nghiệm và kiểm soát sai số cho bài toán dùng một mạch ESP32-S3 làm mạch nạp độc lập (Standalone Flasher) cho các mạch ESP32 khác.

---

## 1. Phân tích yêu cầu bài toán

* **Mục tiêu:** Chỉ nạp duy nhất 1 lần chương trình tổng từ máy tính vào **ESP32 #1** (Node Mẹ).
* **Cơ chế hoạt động liền mạch:**
  1. Bên trong bộ nhớ của ESP32 #1 nhúng/lưu sẵn file firmware (`.bin`) của **Tính năng 2**.
  2. Khi kết nối cáp giữa ESP32 #1 và ESP32 #2, ESP32 #1 tự động kích ESP32 #2 vào *Download Mode*, nạp firmware, đối chiếu MD5 checksum và reset ESP32 #2.
  3. Sau khi nạp xong: **ESP32 #1** chạy **Tính năng 1**, **ESP32 #2** chạy **Tính năng 2** hoàn toàn độc lập.
* **Thư viện lõi đề xuất:** Sử dụng bộ **ESP-IDF** kết hợp thư viện **`esp-serial-flasher`** và **`usb_host_vcp`** của Espressif.

---

## 2. Thiết kế phần cứng & Tài nguyên trên ESP32-S3 N16R8

### 2.1. Vai trò 2 cổng USB trên mạch ESP32-S3 N16R8

| Cổng trên mạch | Bản chất phần cứng | Khả năng làm USB Host | Nhiệm vụ |
| :--- | :--- | :--- | :--- |
| **Cổng `COM` / `UART`** | Qua chip cầu chuyển đổi (CH343/CP2102), chỉ là USB Device. | **Không** | Nạp code tổng từ PC vào ESP32 #1, cấp nguồn 5V và xem Serial Monitor debug. |
| **Cổng `USB` (Native OTG)** | Nối thẳng `GPIO19 (D-)` và `GPIO20 (D+)`, hỗ trợ USB OTG. | **Có** | Đóng vai trò **USB Host** để cắm cáp nạp cho ESP32 #2, #3... |

**Lưu ý phần cứng bắt buộc:**

* **Cấp nguồn VBUS (Pad OTG):** Mặc định cổng `USB` không xuất nguồn 5V ra ngoài. Cần hàn chập pad `USB-OTG` ở mặt sau mạch (kèm cấp nguồn ngoài qua cổng `COM` hoặc chân `5V`), hoặc cấp nguồn 5V riêng cho ESP32 #2. *Cảnh báo:* Không cắm cổng `USB` đã hàn pad OTG vào PC khi đang cấp nguồn ngoài để tránh xung đột nguồn ngược.
* **Loại cáp kết nối:** Cáp USB-C to USB-C thường sẽ không nhận do cả hai mạch đều hàn trở kéo xuống (`Rd = 5.1kΩ`). Cần dùng **đầu chuyển USB-C OTG (đực ra USB-A cái)** ở phía ESP32 #1, nối qua dây **USB-A sang USB-C / Micro-USB** tới ESP32 #2.

### 2.2. Phân bổ tài nguyên trên N16R8 (16MB Flash, 8MB PSRAM, 512KB SRAM)

* **Bộ nhớ Flash (16 MB):**
  * Hệ thống (Bootloader, Partition Table, NVS): ~64–128 KB.
  * Chương trình Node Mẹ (Tính năng 1 + USB Host + `esp-serial-flasher` + VCP): ~1.5–2.5 MB (tối đa ~3.5 MB nếu có Wi-Fi/BLE).
  * Vùng trống còn lại (~12–13 MB): Đủ lưu **8–15 file firmware** khác nhau (tăng gần gấp đôi nếu bật nén `zlib`).
* **RAM & PSRAM:** `esp-serial-flasher` truyền theo cơ chế **streaming** (từng khối 1–4 KB), không cần nạp toàn bộ file `.bin` lên RAM. Toàn bộ USB Host stack + Flasher chỉ tốn khoảng **45–70 KB SRAM nội**; 8 MB PSRAM gần như trống hoàn toàn cho Tính năng 1.
* **Đa luồng (FreeRTOS):** Tách 3 Task song song: `Task USB Host` (bắt sự kiện cắm/rút), `Task Flasher` (nạp firmware khi có mạch cắm vào), và `Task Tính năng 1`.

---

## 3. Phản biện mô hình & Các ý tưởng thử nghiệm

### 3.1. Phản biện mô hình chuỗi (Mẹ → Con → Cháu) chỉ dùng USB OTG

* **Nghẽn vật lý:** Mỗi chip ESP32-S3 chỉ có duy nhất 1 bộ USB-OTG (`GPIO19/20`), không thể đồng thời nhận nạp từ Mẹ và xuất nạp sang Cháu qua cùng một cổng nếu không rút-cắm tay hoặc dùng IC USB Mux.
* **Khả năng mở rộng thực tế:** USB Host của ESP-IDF hỗ trợ **USB Hub 1 tầng** (tối đa 8 kênh Host), cho phép làm **mô hình Sao** (1 Mẹ nối 2–3 Con qua Hub có nguồn ngoài) thay vì ép thành chuỗi nối tiếp.
* **Hiệu ứng "búp bê Nga":** Trong mô hình chuỗi, Node Mẹ phải chứa dồn firmware của tất cả các đời sau, làm cạn kiệt Flash rất nhanh.

### 3.2. Đánh giá và nâng cấp 5 ý tưởng thử nghiệm

| Ý tưởng | Đánh giá | Hướng triển khai thực tế mang lại giá trị cao |
| :--- | :--- | :--- |
| **1. Test ngưỡng overflow bộ nhớ** | Cần mở rộng phạm vi | Không chỉ test tràn Flash 16 MB; hãy test tràn **ánh xạ MMU/DROM** (so sánh `EMBED_FILES` vs `esp_partition_read`) và đo ngưỡng cạn **SRAM/Heap** + **Task Watchdog (TWDT)** khi tăng cỡ file `.bin`. |
| **2. Tìm ngưỡng số lượng file flash** | Đang nhầm khái niệm | Đổi thành tính **số lượng file tối đa** lưu được; so sánh trực tiếp chi phí dung lượng giữa **Raw Partition** (căn lề 4 KB) và **LittleFS**. |
| **3. Tối ưu file flash (`.bin`)** | **Rất nên làm (Trọng tâm)** | 1. Nén sẵn bằng **`zlib`** (`esp_loader_flash_deflate_*`) để giảm 40–60% dung lượng và thời gian nạp.<br>2. Bật cờ biên dịch `-Os`, LTO, tắt log/module thừa.<br>3. **Khử trùng lặp:** Dùng chung 1 bản `bootloader.bin` & `partition-table.bin` cho các chip cùng dòng. |
| **4. Phân quyền Dual-Core** | **Nên làm** | Dùng `xTaskCreatePinnedToCore` tách Core 0 (USB Host + Flasher) và Core 1 (Tính năng 1). **Điểm cần chứng minh:** Đo độ trễ (jitter) khi Core 1 thực hiện **ghi/xóa Flash** gây khóa Cache chung trên cả 2 nhân. |
| **5. Sử dụng DMA** | Hiểu nhầm tầng phần cứng | Bộ USB OTG (DWC2) và SPI Flash đã tích hợp sẵn DMA ở driver. Đổi sang cài đặt **Double Buffering (Ping-Pong Buffer)** cấp phát bằng `MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL` để tạo pipeline đọc Flash song song với truyền USB. |

---

## 4. Các sai số phát sinh & Kiểm soát đo đạc (Benchmark)

### 4.1. Các nhóm sai số vận hành chính

1. **Sụt áp VBUS (Brownout):** Dòng đỉnh khi con #2 xóa Flash/bật Wi-Fi (300–500 mA) làm tụt áp dưới 4.5V gây reset ngang. *Khắc phục:* Cáp ngắn lõi to, nguồn 5V–2A, đo áp đầu con #2 luôn > 4.75V.
2. **Sai lệch xung kích Download Mode:** Tụ chân `EN` của các mạch đích khác nhau gây lỗi `ESP_LOADER_ERROR_TIMEOUT`. *Khắc phục:* Chỉnh thời gian giữ xung DTR/RTS và tăng số lần thử lại (`trials`).
3. **Trễ truyền do khóa Cache Flash:** Core 1 ghi NVS/LittleFS làm khựng luồng USB ở Core 0. *Khắc phục:* Dùng mutex/cờ trạng thái tạm hoãn ghi Flash của Tính năng 1 trong lúc đang nạp.
4. **Vòng lặp nạp lại vô hạn:** Con #2 reset sang App làm USB re-enumeration, con #1 tưởng mạch mới nên nạp lại liên tục. *Khắc phục:* Đọc và lưu tạm địa chỉ **MAC** của con #2 vào RAM để bỏ qua cho đến khi rút cáp vật lý.
5. **Phân mảnh SRAM chuẩn DMA:** Cấp phát/giải phóng động lặp lại qua nhiều lần cắm/rút gây `ESP_ERR_NO_MEM`. *Khắc phục:* Cấp phát tĩnh (pre-allocate) cặp Ping-Pong Buffer một lần duy nhất lúc khởi động.
6. **Sai lệch cấu hình Flash đích:** Nạp khớp MD5 nhưng con #2 bị bootloop do sai chế độ SPI (`QIO`/`DIO`) hoặc tốc độ xung. *Khắc phục:* Biên dịch firmware đích ở chế độ an toàn `DIO`, 40 MHz.
7. **Lỗi truyền vật lý USB:** Nhiễu hoặc lỏng cáp gây rớt gói giữa chừng. *Khắc phục:* Bắt buộc bật **MD5 Checksum** và xử lý dọn sạch phiên USB khi rút nóng.

### 4.2. Kiểm soát sai lệch khi đo đạc thực nghiệm

* **Trạng thái Flash con #2:** Phải xóa trắng Flash (`0xFF`) của con #2 trước mỗi lần đo để so sánh công bằng tốc độ giữa các cấu hình.
* **Tải phụ từ Serial Log:** Không in `ESP_LOGI` liên tục trong lúc nạp; chỉ lưu mốc thời gian bằng `esp_timer_get_time()` vào RAM rồi in tổng kết sau khi nạp xong.
* **Dữ liệu test nén `zlib`:** Không dùng file đệm toàn `0x00` gây tỷ lệ nén ảo; phải dùng dữ liệu ngẫu nhiên hoặc ghép từ firmware biên dịch thật (tỷ lệ nén thực tế ~40–55%).

### 4.3. Chỉ số định lượng cần ghi nhận (qua tối thiểu 20 chu kỳ)

* **Tỷ lệ nạp thành công (`Success Rate`):** Mục tiêu 95%–100% (khớp MD5 và chạy đúng Tính năng 2).
* **Thông lượng thực tế (KB/s):** Trung bình và độ lệch chuẩn (chưa nén vs `zlib`, 1 buffer vs Ping-Pong).
* **Độ trễ tối đa của Tính năng 1 (`Max Jitter`, ms):** So sánh lúc chạy độc lập và lúc đang nạp song song.
* **Khối DMA Heap lớn nhất còn trống (`heap_caps_get_largest_free_block(MALLOC_CAP_DMA)`):** Ghi nhận ở chu kỳ 1, 10 và 20 để chứng minh không rò rỉ/phân mảnh bộ nhớ.