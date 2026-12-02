ARG IDF_VERSION=v5.4
FROM espressif/idf:${IDF_VERSION}

# Cài đặt thêm công cụ tiện ích tối thiểu phục vụ build, nén, kiểm tra USB và virtualenv cho PlatformIO
RUN apt-get update && apt-get install -y --no-install-recommends \
    usbutils \
    nano \
    ca-certificates \
    python3-venv \
    && rm -rf /var/lib/apt/lists/*

# Cài PlatformIO CLI vào virtualenv tách biệt để không xung đột với môi trường Python của ESP-IDF
RUN python3 -m venv /opt/pio-venv \
    && /opt/pio-venv/bin/pip install --no-cache-dir --upgrade pip \
    && /opt/pio-venv/bin/pip install --no-cache-dir platformio \
    && ln -sf /opt/pio-venv/bin/pio /usr/local/bin/pio \
    && ln -sf /opt/pio-venv/bin/platformio /usr/local/bin/platformio

# Cấu hình cache để tăng tốc biên dịch lại và không phải tải lại component/toolchain
ENV IDF_CCACHE_ENABLE=1 \
    CCACHE_DIR=/cache/ccache \
    IDF_COMPONENT_CACHE_PATH=/cache/idf-components \
    PLATFORMIO_CORE_DIR=/cache/platformio

RUN mkdir -p /cache/ccache /cache/idf-components /cache/platformio /workspace

WORKDIR /workspace

# Giữ nguyên entrypoint của espressif/idf để tự động nạp export.sh (idf.py, esptool.py, parttool.py)
ENTRYPOINT ["/opt/esp/entrypoint.sh"]
CMD ["/bin/bash"]
