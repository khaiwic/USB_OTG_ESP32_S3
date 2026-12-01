# Giải thích Chuyên sâu USB OTG cho Hệ thống Nạp Firmware ESP32-S3

Tài liệu này giải thích chi tiết ý nghĩa, nguyên lý phần cứng, kiến trúc phần mềm và các thuật ngữ kỹ thuật xuất hiện trong [OTG_USB_Problems.md](./OTG_USB_Problems.md), giúp hiểu rõ cách một bo mạch **ESP32-S3 N16R8** đóng vai trò **USB Host** để tự động nạp firmware cho các bo mạch ESP32 khác qua cổng **USB OTG**.

---

## 0. USB là gì? (Tổng quan nhanh)

* **Khái niệm:** **USB (*Universal Serial Bus*)** là chuẩn giao tiếp nối tiếp phổ biến cho phép vừa **truyền dữ liệu** vừa **cấp nguồn điện** trên cùng một dây cáp, hỗ trợ cắm nóng (*Hot-plug*) và tự nhận diện thiết bị (*Plug & Play*).
* **4 đường dây cơ bản (USB 2.0):**
  * `VBUS` (`+5V`) và `GND` (`0V`): Cấp nguồn.
  * `D+` và `D-`: Cặp tín hiệu vi sai truyền dữ liệu chống nhiễu (riêng đầu nối **USB Type-C** có thêm cặp chân `CC1`/`CC2` để nhận diện chiều cắm và thương lượng vai trò/nguồn).
* **Các mốc tốc độ USB 2.0 chính:** **Low-Speed** (`1.5 Mbps`), **Full-Speed** (`12 Mbps` — mức tối đa của ESP32-S3) và **High-Speed** (`480 Mbps`).
* **Hạn chế dẫn tới USB OTG:** Kiến trúc USB gốc luôn cần một thiết bị trung tâm điều khiển (**Host**, thường là PC), nên hai thiết bị ngoại vi không thể tự giao tiếp trực tiếp với nhau. Đó là lý do chuẩn mở rộng **USB OTG** ra đời (chi tiết ở mục 1).

---

## 1. USB OTG là gì?

### 1.1. Mô hình USB truyền thống (Host vs. Device)

Giao tiếp USB truyền thống hoạt động theo kiến trúc **Master / Slave (Host / Device)** hoàn toàn bất đối xứng:

| Tiêu chí | USB Host (Chủ - thường là PC) | USB Device (Tớ - chuột, bàn phím, mạch ESP32) |
| :--- | :--- | :--- |
| **Vai trò điều khiển** | Chủ động khởi tạo mọi giao dịch, cấp phát địa chỉ và tạo khung thời gian (*polling*). | Bị động, chỉ trả lời khi được Host hỏi đến. |
| **Cấp nguồn (`VBUS`)** | Xuất nguồn `5V` ra bus USB. | Nhận nguồn `5V` từ Host (hoặc dùng nguồn riêng). |
| **Khởi tạo kết nối (*Enumeration*)** | Đọc Descriptor (VID/PID, cấu hình endpoint) và nạp driver phù hợp. | Khai báo thông tin thiết bị của mình cho Host. |

### 1.2. USB OTG (On-The-Go) và vai trò trong dự án

**USB OTG (USB On-The-Go)** là phần mở rộng của chuẩn USB 2.0 cho phép một thiết bị nhúng đóng vai trò **Dual-Role** (hai vai): lúc cắm vào máy tính thì là **USB Device**, còn lúc cắm vào thiết bị khác thì tự chuyển sang làm **USB Host** mà không cần máy tính làm trung gian.

Ánh xạ trực tiếp sang bài toán trong [OTG_USB_Problems.md](./OTG_USB_Problems.md):

```mermaid
flowchart LR
    PC["PC (Chỉ nạp 1 lần ban đầu)"] -->|"Qua cổng COM/UART"| M["ESP32-S3 #1: Node Mẹ (USB Host qua OTG)"]
    M -->|"Cổng USB Native OTG (GPIO19/20)"| C["ESP32 #2: Node Con (USB Device)"]
```

* **ESP32-S3 #1 (Node Mẹ):** Đóng vai trò **USB Host** (thay thế hoàn toàn PC + phần mềm `esptool`), tự động kích chế độ nạp và đẩy file `.bin` sang mạch đích.
* **ESP32 #2 (Node Con):** Đóng vai trò **USB Device** như khi đang cắm vào cổng USB của máy tính để nhận firmware.

---

## 2. Phần cứng USB OTG trên ESP32-S3 N16R8

### 2.1. Bộ điều khiển DWC2 trên `GPIO19` và `GPIO20`

Chip ESP32-S3 tích hợp sẵn khối phần cứng **DWC2 (DesignWare USB 2.0 OTG Controller)** nối trực tiếp ra 2 chân vi điều khiển:

* **`GPIO19` (`D-`)** và **`GPIO20` (`D+`)**: Cặp tín hiệu vi sai USB vật lý.
* **Tốc độ hỗ trợ:** **Full-Speed (`12 Mbps`)** và **Low-Speed (`1.5 Mbps`)** (không hỗ trợ High-Speed `480 Mbps`).
* **DMA tích hợp sẵn:** Bộ điều khiển DWC2 có DMA nội bộ để truyền gói dữ liệu giữa bộ đệm FIFO của USB và SRAM mà không cần CPU copy từng byte.

### 2.2. Phân biệt 2 cổng USB trên bo mạch ESP32-S3 N16R8

Nhiều bo mạch DevKit ESP32-S3 N16R8 có 2 cổng USB Type-C dễ gây nhầm lẫn:

| Đặc điểm | Cổng `COM` / `UART` | Cổng `USB` (Native OTG) |
| :--- | :--- | :--- |
| **Đường đi tín hiệu** | Cổng USB → Chip cầu nối `CH343` / `CP2102` → `UART0` (`TX/RX`) của ESP32-S3. | Cổng USB → Nối thẳng vào `GPIO19 (D-)` và `GPIO20 (D+)` của ESP32-S3. |
| **Làm USB Host được không?** | **Không.** Chip cầu `CH343`/`CP2102` chỉ là USB Device cố định, không thể điều khiển thiết bị USB khác. | **Có.** Khối DWC2 bên trong ESP32-S3 hỗ trợ chuyển sang chế độ USB Host. |
| **Nhiệm vụ trong dự án** | Nạp chương trình tổng từ PC vào ESP32 #1, cấp nguồn `5V` cho mạch và xuất log debug qua Serial Monitor. | Làm **USB Host** kết nối cáp sang ESP32 #2, #3 để nạp firmware. |

### 2.3. Tại sao cắm cáp USB-C to USB-C thẳng không nhận? (`CC1`/`CC2` và `Rd = 5.1 kΩ`)

Trên chuẩn **USB Type-C**, hai đầu cáp không tự nhận diện vai trò Host/Device qua `D+/D-` mà thương lượng trước qua dây **CC (Configuration Channel)**:

* Thiết bị đóng vai trò **Device (UFP - Sink)** gắn điện trở kéo xuống GND **`Rd = 5.1 kΩ`** trên chân `CC1`/`CC2`.
* Thiết bị đóng vai trò **Host (DFP - Source)** gắn điện trở kéo lên **`Rp`** (hoặc nguồn dòng) trên chân `CC` và chỉ bật nguồn/giao tiếp khi đo thấy có `Rd = 5.1 kΩ` ở đầu bên kia.

**Hệ quả thực tế trên 2 mạch ESP32 DevKit:**

* Cả ESP32 #1 và ESP32 #2 đều được thiết kế mặc định như một USB Device nên cả hai đều hàn sẵn trở kéo xuống **`Rd = 5.1 kΩ`**.
* Khi cắm trực tiếp cáp **USB-C to USB-C**, cả hai đầu đều chờ đầu kia kéo lên nên thương lượng CC thất bại → không cấp nguồn, không nhận USB.
* **Cách giải quyết:** Dùng **đầu chuyển USB-C OTG (đầu C đực ra đầu USB-A cái)**. Bên trong đầu chuyển OTG này (hoặc mạch adapter OTG) chuyển tiếp kết nối theo kiểu USB-A Host, rồi nối tiếp bằng cáp **USB-A sang USB-C / Micro-USB** tới ESP32 #2 để phía ESP32-S3 ép chạy chế độ Host và giao tiếp bình thường với trở `Rd` của ESP32 #2.

### 2.4. Cơ chế cấp nguồn `VBUS`, pad hàn `USB-OTG` và hiện tượng Brownout

* **Tại sao mặc định cổng `USB` không có điện `5V`?** Để an toàn khi cắm bo mạch vào máy tính (tránh nguồn từ ESP32 đụng với nguồn từ cổng USB của PC), nhà sản xuất để hở mạch nối từ đường `5V` ra chân `VBUS` của cổng `USB` OTG.
* **Pad hàn `USB-OTG`:** Khi hàn chập pad `USB-OTG` ở mặt dưới bo mạch, đường `5V` của mạch (lấy từ cổng `COM` hoặc chân `5V`) sẽ được thông thẳng ra chân `VBUS` của cổng `USB` để nuôi ESP32 #2.
  > **Cảnh báo xung đột nguồn ngược:** Một khi đã hàn chập pad `USB-OTG` và đang cấp nguồn ngoài qua cổng `COM`/chân `5V`, tuyệt đối **không** cắm cổng `USB` OTG đó vào PC, vì hai nguồn `5V` đấu song song có thể gây dòng ngược làm hỏng cổng USB máy tính hoặc IC nguồn trên mạch.
* **Sụt áp VBUS (*Brownout*):** Khi ESP32 #2 thực hiện xóa Flash hoặc khởi động Wi-Fi/RF, dòng tiêu thụ đỉnh đạt `300–500 mA`. Nếu dây cáp dài/lõi nhỏ hoặc nguồn `5V` yếu, điện áp đầu ESP32 #2 bị sụt xuống dưới `4.5V`, kích hoạt mạch bảo vệ **Brownout Detector** làm ESP32 #2 tự reset ngang giữa lúc đang nạp. Vì vậy cần nguồn tối thiểu `5V–2A`, cáp ngắn lõi to và đảm bảo áp tại ESP32 #2 luôn `> 4.75V`.

---

## 3. Kiến trúc phần mềm USB OTG trong ESP-IDF

### 3.1. Sơ đồ phân tầng phần mềm trên Node Mẹ (ESP32-S3 #1)

```mermaid
flowchart TD
    APP["Ứng dụng Node Mẹ: Task USB Host | Task Flasher | Task Tính năng 1"]
    FL["esp-serial-flasher (Giao thức SLIP / ESP ROM Bootloader)"]
    VCP["usb_host_vcp + usb_host_cdc_acm (Driver CP210x, CH34x, FTDI, CDC-ACM)"]
    HOST["ESP-IDF USB Host Library (Quản lý Enumeration, Endpoint, Transfer)"]
    HW["Phần cứng DWC2 USB 2.0 OTG (GPIO19/20 + DMA nội bộ)"]

    APP --> FL --> VCP --> HOST --> HW
```

### 3.2. Quá trình Enumeration và bẫy "Vòng lặp nạp lại vô hạn" (*Re-enumeration*)

1. **Enumeration là gì?** Ngay khi cắm ESP32 #2 vào cổng OTG, **USB Host Library** trên ESP32 #1 phát hiện thiết bị mới, reset bus USB, gán địa chỉ USB và đọc các bảng mô tả (**USB Descriptors**: `VID`, `PID`, loại thiết bị, các *Endpoint* truyền nhận). Dựa vào `VID`/`PID`, thư viện `usb_host_vcp` nạp đúng driver (`CP210x`, `CH34x`, `FTDI` hoặc `CDC-ACM`).
2. **Tại sao có thể xảy ra vòng lặp nạp lại vô hạn?**
   * Sau khi nạp xong và đối chiếu MD5, Node Mẹ gửi lệnh reset để ESP32 #2 thoát khỏi *Download Mode* và chạy chương trình **Tính năng 2**.
   * Nếu giao diện USB của ESP32 #2 ngắt kết nối rồi kết nối lại vào bus USB (**USB Re-enumeration**), Node Mẹ tưởng rằng vừa có một bo mạch mới tinh được cắm vào và lại tự động nạp lại từ đầu thành vòng lặp vô tận.
   * **Lưu ý phân biệt phần cứng mạch đích:**
     * Nếu ESP32 #2 dùng **chip cầu UART rời** (`CP2102`, `CH340`, `CH343`), bản thân chip cầu giữ nguồn USB liên tục nên **không** re-enumerate khi chip ESP32 #2 reset; chỉ cần giữ trạng thái đã nạp cho phiên cắm đó cho tới khi có sự kiện rút cáp vật lý.
     * Nếu ESP32 #2 dùng **USB-Serial/JTAG tích hợp** (như ESP32-S3/C3/C6 cắm cổng Native USB), khi ESP32 #2 reset sang App mới thì cổng USB sẽ ngắt và kết nối lại thật (**re-enumerate**). Lúc này cần lưu định danh duy nhất (như **địa chỉ MAC** của mạch đích hoặc chuỗi Serial Number ở USB Descriptor) vào RAM để bỏ qua cho đến khi rút cáp vật lý.

### 3.3. Virtual COM Port (`usb_host_vcp`) và xung kích `DTR`/`RTS` vào Download Mode

* **VCP (*Virtual COM Port*):** Là lớp giả lập cổng nối tiếp UART chạy trên nền USB. ESP32-S3 #1 dùng `usb_host_vcp` để gửi/nhận luồng byte nối tiếp với ESP32 #2 giống như cách PC giao tiếp qua cổng `COM`.
* **Kích hoạt Download Mode bằng `DTR` / `RTS`:** Trên hầu hết bo mạch ESP32 DevKit có mạch tự động nạp (*auto-reset circuit* dùng 2 transistor NPN) nối từ 2 đường tín hiệu điều khiển của VCP là **`DTR`** và **`RTS`** tới chân **`EN` (Reset)** và **`GPIO0` (Boot)**:
  * Mạch logic tổ hợp kéo `GPIO0` xuống mức `LOW` trong lúc nhả chân `EN` từ `LOW` lên `HIGH` → Chip ESP32 #2 khởi động vào **ROM Bootloader (Download Mode)** thay vì chạy Flash.
  * **Sai số do tụ điện chân `EN`:** Mỗi hãng sản xuất mạch ESP32 hàn giá trị tụ lọc RC trên chân `EN` khác nhau (thường `1 µF` đến `10 µF`). Nếu thời gian giữ xung `DTR`/`RTS` quá ngắn, chân `EN` chưa kịp xuống/lên đúng ngưỡng logic → lỗi **`ESP_LOADER_ERROR_TIMEOUT`**. Do đó cần tinh chỉnh độ rộng xung và số lần thử lại (`trials`).

### 3.4. Giới hạn phần cứng: Mô hình Chuỗi vs. Mô hình Sao (USB Hub)

* **Nghẽn mô hình Chuỗi (Mẹ → Con → Cháu):** Mỗi chip ESP32-S3 chỉ có **duy nhất 1 bộ điều khiển DWC2** (`GPIO19/20`). Tại một thời điểm, nó chỉ có thể làm Device (nhận nạp từ Mẹ) **hoặc** làm Host (nạp cho Cháu), không thể đồng thời vừa làm Device vừa làm Host trên cùng một cổng vật lý nếu không có IC chuyển mạch (*USB Mux*) hoặc thao tác rút-cắm tay. Ngoài ra, Node Mẹ phải gánh dồn firmware của mọi đời sau ("hiệu ứng búp bê Nga").
* **Mô hình Sao qua USB Hub 1 tầng:** Bộ DWC2 trên ESP32-S3 có **8 kênh Host (*Host Channels*)**, và USB Host Library của ESP-IDF hỗ trợ kết nối qua **1 tầng USB Hub** (không hỗ trợ Hub lồng Hub). Do đó Node Mẹ có thể cắm vào một **USB Hub có cấp nguồn ngoài** để kết nối và nạp cho **2–3 Node Con** theo mô hình hình sao mà không bị nghẽn nguồn hay nghẽn cổng OTG.

---

## 4. Cơ chế Bộ nhớ, Hiệu năng và Sai số gắn liền với USB OTG

### 4.1. Streaming (1–4 KB) và Phân bổ RAM / Flash

* **Cơ chế Streaming:** Thư viện `esp-serial-flasher` không cần tải toàn bộ file `.bin` (hàng MB) lên RAM. Nó chỉ đọc từng khối nhỏ (`1–4 KB`) từ Flash của ESP32 #1 và đẩy dần qua USB Host sang ESP32 #2.
* **Chi phí bộ nhớ:** Toàn bộ ngăn xếp USB Host + `esp-serial-flasher` chỉ tiêu tốn khoảng **`45–70 KB` SRAM nội** (trong tổng số `512 KB` SRAM của ESP32-S3), để lại gần như trọn vẹn `8 MB` PSRAM cho **Tính năng 1**.
* **Đa luồng FreeRTOS:** Tách 3 Task chạy độc lập:
  1. `Task USB Host`: Chạy vòng lặp xử lý sự kiện USB (`usb_host_lib_handle_events`), phát hiện cắm/rút thiết bị.
  2. `Task Flasher`: Nhận tín hiệu có mạch cắm vào, đọc `.bin` và điều phối quá trình nạp.
  3. `Task Tính năng 1`: Chạy nghiệp vụ chính của Node Mẹ.

### 4.2. DMA nội bộ vs. Double Buffering (Ping-Pong Buffer)

* Bộ USB OTG (`DWC2`) và bộ điều khiển SPI Flash của ESP32-S3 **đã dùng DMA ở tầng driver** — lập trình viên không tự bật DMA thủ công cho từng thanh ghi USB.
* Để tối ưu tốc độ truyền thực tế qua USB OTG, kỹ thuật cần cài đặt ở tầng ứng dụng là **Double Buffering (Ping-Pong Buffer)**:
  * Cấp phát **2 vùng đệm song song** nằm trong SRAM nội tương thích DMA bằng cờ `MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL` (không đặt buffer DMA trong PSRAM nếu driver yêu cầu RAM nội tốc độ cao).
  * **Cơ chế ống dẫn (*Pipeline*):** Trong lúc USB Host đang đẩy dữ liệu từ **Buffer A** sang ESP32 #2, Task đọc Flash đồng thời nạp khối kế tiếp vào **Buffer B**, sau đó tráo vai trò hai buffer cho nhau.
* **Tránh phân mảnh DMA Heap (`ESP_ERR_NO_MEM`):** Nếu mỗi lần cắm mạch mới lại `heap_caps_malloc()` và `free()` các khối DMA kích thước vài KB, vùng SRAM nội liên tục bị phân mảnh sau vài chục chu kỳ. Giải pháp là **cấp phát tĩnh (pre-allocate)** cặp Ping-Pong Buffer một lần duy nhất khi khởi động.

### 4.3. Khóa Cache SPI Flash trên hệ thống Dual-Core

* Trên ESP32-S3, cả **Core 0** và **Core 1** dùng chung một chip SPI Flash ngoài và chia sẻ hệ thống **Cache** để đọc mã lệnh thực thi.
* Khi **Core 1** (`Task Tính năng 1`) thực hiện thao tác **ghi hoặc xóa Flash** (ví dụ ghi NVS hoặc LittleFS), ESP-IDF bắt buộc phải **vô hiệu hóa tạm thời Cache Flash trên cả hai nhân** trong suốt thời gian chip Flash bận ghi/xóa.
* Hậu quả: Dù **Core 0** (`Task USB Host` + `Task Flasher`) nằm trên nhân khác, nó vẫn bị **treo chờ (stall)** trong khoảng thời gian khóa Cache đó → sinh ra độ trễ (**Jitter**) đột biến, có thể gây trễ phản hồi gói USB hoặc kích hoạt **Task Watchdog (`TWDT`)** nếu tác vụ Flash kéo dài.
* **Khắc phục:** Dùng Mutex / cờ trạng thái tạm hoãn các tác vụ ghi NVS/LittleFS của Tính năng 1 trong lúc đang truyền nạp qua USB OTG.

### 4.4. Ánh xạ bộ nhớ `MMU` / `DROM` (`EMBED_FILES`) vs. `esp_partition_read()`

* **`EMBED_FILES` (ánh xạ MMU/DROM):** Nhúng file `.bin` trực tiếp vào mảng `const` trong firmware Node Mẹ. Khi chạy, CPU truy cập dữ liệu qua cửa sổ ánh xạ **MMU (Memory Management Unit)** vào không gian địa chỉ ảo **DROM**. Nhược điểm là không gian địa chỉ ánh xạ DROM có giới hạn phần cứng (nhỏ hơn tổng Flash `16 MB`), nếu nhúng quá nhiều file `.bin` lớn có thể tràn giới hạn ánh xạ MMU hoặc phình file app chính.
* **`esp_partition_read()` (Raw Partition / LittleFS):** Lưu các file `.bin` của Node Con vào các phân vùng dữ liệu riêng trên Flash `16 MB` và đọc từng mảnh `1–4 KB` bằng API phân vùng hoặc hệ thống file `LittleFS`. Cách này không chiếm không gian ánh xạ DROM và dễ cập nhật độc lập từng firmware con.

### 4.5. Nén `zlib`, Kiểm tra `MD5` và Chế độ Flash đích (`DIO` `40 MHz`)

* **Nén `zlib` (`esp_loader_flash_deflate_*`):** Nén trước file `.bin` của ESP32 #2 bằng `zlib` giúp giảm `40–60%` dung lượng lưu trữ trên Node Mẹ và giảm tương ứng lượng dữ liệu phải truyền qua dây USB `12 Mbps`. ROM Bootloader của ESP32 #2 tự giải nén trực tiếp trong quá trình ghi Flash.
* **MD5 Checksum:** Sau khi ghi xong toàn bộ firmware, `esp-serial-flasher` yêu cầu ROM Bootloader của ESP32 #2 tính mã băm **MD5** trên vùng Flash vừa ghi và đối chiếu với MD5 gốc để phát hiện 100% lỗi rớt bit hoặc nhiễu vật lý trên dây USB.
* **Chế độ SPI Flash `DIO` `40 MHz`:** Một số mạch ESP32 #2 có chip Flash không hỗ trợ `QIO` (4 đường dữ liệu) hoặc đi dây mạch in kém ở xung `80 MHz`. Nếu biên dịch firmware đích ở `QIO` `80 MHz`, dù quá trình nạp qua USB khớp MD5 hoàn toàn nhưng ESP32 #2 vẫn có thể bị *bootloop*. Biên dịch ở **`DIO` `40 MHz`** là mức cấu hình tương thích an toàn nhất cho nhiều loại mạch đích khác nhau.

---

## 5. Bảng tra cứu nhanh thuật ngữ

| Thuật ngữ | Ý nghĩa ngắn gọn trong ngữ cảnh dự án |
| :--- | :--- |
| **USB OTG** | *On-The-Go*: Chuẩn cho phép thiết bị nhúng đóng vai USB Host thay cho PC khi kết nối với thiết bị USB khác. |
| **USB Host / Device** | Hai vai trò bất đối xứng của USB: Host (ESP32 #1) chủ động điều khiển và cấp nguồn; Device (ESP32 #2) thụ động nhận lệnh và dữ liệu. |
| **DWC2** | Bộ điều khiển phần cứng USB 2.0 OTG tích hợp bên trong chip ESP32-S3, nối ra `GPIO19 (D-)` và `GPIO20 (D+)`. |
| **`VBUS`** | Đường nguồn dương `+5V` trên cáp USB do Host cung cấp sang Device. |
| **`Rd = 5.1 kΩ`** | Điện trở kéo xuống trên chân `CC1`/`CC2` của cổng USB-C để báo hiệu thiết bị là Device; là lý do hai mạch DevKit không nối thẳng bằng cáp C-to-C được. |
| **Brownout** | Hiện tượng sụt áp nguồn dưới ngưỡng an toàn (dưới `4.5V` trên đường `5V` hoặc dưới ngưỡng nguồn lõi `3.3V`) khiến vi điều khiển tự reset ngang. |
| **Enumeration** | Quá trình USB Host nhận diện thiết bị mới cắm vào, đọc `VID`/`PID`, cấu hình Endpoint và gắn driver. |
| **Re-enumeration** | Thiết bị ngắt và kết nối lại trên bus USB (xảy ra khi reset mạch dùng Native USB), dễ gây vòng lặp nạp lại nếu không lọc bằng ID/MAC. |
| **VCP / CDC-ACM** | *Virtual COM Port / Communication Device Class*: Giao thức giả lập cổng UART qua USB để truyền dữ liệu nạp firmware. |
| **`DTR` / `RTS`** | Hai tín hiệu điều khiển luồng nối tiếp được mượn để kích mạch transistor đưa chân `EN` và `GPIO0` của ESP32 #2 vào *Download Mode*. |
| **DMA** | *Direct Memory Access*: Cơ chế phần cứng truyền dữ liệu thẳng giữa ngoại vi (USB/SPI) và RAM mà không bắt CPU copy từng byte. |
| **Ping-Pong Buffer** | Kỹ thuật dùng 2 buffer luân phiên (một buffer đọc Flash, một buffer truyền USB) để tránh thời gian chết giữa hai công đoạn. |
| **Cache Lock** | Hiện tượng khóa bộ nhớ đệm SPI Flash trên cả 2 nhân CPU khi có tác vụ ghi/xóa Flash, gây khựng tạm thời cho các luồng khác. |
| **MMU / DROM** | Bộ quản lý bộ nhớ ánh xạ nội dung Flash vào vùng địa chỉ đọc dữ liệu (`DROM`); bị giới hạn kích thước ánh xạ so với dung lượng Flash vật lý. |
| **TWDT** | *Task Watchdog Timer*: Bộ đếm giám sát; nếu một Task giữ CPU quá lâu không nhả (hoặc bị kẹt do khóa Cache), hệ thống sẽ báo lỗi hoặc reset. |
| **`DIO` / `QIO`** | Chế độ giao tiếp 2 dây (`Dual I/O`) hoặc 4 dây (`Quad I/O`) với chip SPI Flash; `DIO` `40 MHz` là chế độ an toàn chống *bootloop*. |
| **MD5 Checksum** | Mã kiểm tra toàn vẹn dữ liệu để xác nhận firmware ghi trên Flash của ESP32 #2 khớp 100% với file gốc ở ESP32 #1. |
| **Max Jitter** | Độ lệch/trễ tối đa của chu kỳ xử lý ở `Task Tính năng 1` khi chạy song song với quá trình nạp qua USB OTG. |
