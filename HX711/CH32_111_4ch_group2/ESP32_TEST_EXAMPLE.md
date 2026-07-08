# ESP32S3 串口协议测试示例

本文档提供 ESP32S3 端的串口协议实现示例代码，用于与 CH32V307 上位机通信。

## 协议帧格式

```
帧头: 0xAA 0x55 (2字节)
类型: 1字节
长度: 2字节 (小端序，不包含帧头、类型、长度、校验和)
数据: N字节
校验: 1字节 (类型+长度+数据的异或校验)
```

## ESP32S3 Arduino 示例代码

### 1. 协议定义头文件 (ch32_protocol.h)

```cpp
#ifndef CH32_PROTOCOL_H
#define CH32_PROTOCOL_H

#include <Arduino.h>

// 协议帧头
#define CH32_FRAME_HEADER_0    0xAA
#define CH32_FRAME_HEADER_1    0x55

// 消息类型定义
enum CH32MsgType {
    CH32_MSG_HELLO             = 0x01,
    CH32_MSG_GOODBYE           = 0x02,
    CH32_MSG_HEARTBEAT         = 0x03,

    CH32_MSG_AUDIO_OPEN        = 0x10,
    CH32_MSG_AUDIO_CLOSE       = 0x11,
    CH32_MSG_AUDIO_DATA        = 0x12,

    CH32_MSG_WAKE_WORD         = 0x20,
    CH32_MSG_START_LISTEN      = 0x21,
    CH32_MSG_STOP_LISTEN       = 0x22,
    CH32_MSG_ABORT_SPEAK       = 0x23,

    CH32_MSG_TEXT              = 0x30,
    CH32_MSG_SENSOR_DATA       = 0x40,

    CH32_MSG_ACK               = 0xF0,
    CH32_MSG_NACK              = 0xF1,
    CH32_MSG_ERROR             = 0xF2,
};

// 接收状态机
enum CH32RxState {
    CH32_RX_IDLE,
    CH32_RX_HEADER_0,
    CH32_RX_HEADER_1,
    CH32_RX_TYPE,
    CH32_RX_LENGTH_L,
    CH32_RX_LENGTH_H,
    CH32_RX_DATA,
    CH32_RX_CHECKSUM,
};

class CH32Protocol {
private:
    HardwareSerial* serial_;
    CH32RxState rx_state_;
    uint8_t rx_type_;
    uint16_t rx_length_;
    uint16_t rx_data_index_;
    uint8_t rx_data_[512];
    uint8_t rx_checksum_;

    void (*message_callback_)(uint8_t type, const uint8_t* data, uint16_t len);

    uint8_t calculateChecksum(const uint8_t* data, uint16_t len);
    void processReceivedFrame();
    void resetRxState();

public:
    CH32Protocol(HardwareSerial* serial);
    void begin(unsigned long baud);
    void setMessageCallback(void (*callback)(uint8_t, const uint8_t*, uint16_t));
    void update();

    bool sendFrame(uint8_t type, const uint8_t* data, uint16_t len);
    bool sendHello();
    bool sendHeartbeat();
    bool sendWakeWord(const char* wake_word);
    bool sendStartListen(uint8_t mode);
    bool sendStopListen();
    bool sendText(const char* text);
    bool sendSensorDataRequest();
    bool sendAck();
    bool sendNack();
};

#endif
```

### 2. 协议实现文件 (ch32_protocol.cpp)

```cpp
#include "ch32_protocol.h"

CH32Protocol::CH32Protocol(HardwareSerial* serial)
    : serial_(serial), message_callback_(nullptr) {
    resetRxState();
}

void CH32Protocol::begin(unsigned long baud) {
    serial_->begin(baud);
    resetRxState();
}

void CH32Protocol::setMessageCallback(void (*callback)(uint8_t, const uint8_t*, uint16_t)) {
    message_callback_ = callback;
}

uint8_t CH32Protocol::calculateChecksum(const uint8_t* data, uint16_t len) {
    uint8_t checksum = 0;
    for (uint16_t i = 0; i < len; i++) {
        checksum ^= data[i];
    }
    return checksum;
}

void CH32Protocol::resetRxState() {
    rx_state_ = CH32_RX_IDLE;
    rx_data_index_ = 0;
}

void CH32Protocol::processReceivedFrame() {
    // 验证校验和
    uint8_t calc_checksum = rx_type_;
    calc_checksum ^= (rx_length_ & 0xFF);
    calc_checksum ^= (rx_length_ >> 8);
    calc_checksum ^= calculateChecksum(rx_data_, rx_length_);

    if (calc_checksum != rx_checksum_) {
        Serial.printf("[CH32] Checksum error: calc=0x%02X, recv=0x%02X\n",
                     calc_checksum, rx_checksum_);
        return;
    }

    // 调用回调函数
    if (message_callback_) {
        message_callback_(rx_type_, rx_data_, rx_length_);
    }
}

void CH32Protocol::update() {
    while (serial_->available()) {
        uint8_t byte = serial_->read();

        switch (rx_state_) {
            case CH32_RX_IDLE:
                if (byte == CH32_FRAME_HEADER_0) {
                    rx_state_ = CH32_RX_HEADER_0;
                }
                break;

            case CH32_RX_HEADER_0:
                if (byte == CH32_FRAME_HEADER_1) {
                    rx_state_ = CH32_RX_HEADER_1;
                } else {
                    resetRxState();
                }
                break;

            case CH32_RX_HEADER_1:
                rx_type_ = byte;
                rx_state_ = CH32_RX_TYPE;
                break;

            case CH32_RX_TYPE:
                rx_length_ = byte;
                rx_state_ = CH32_RX_LENGTH_L;
                break;

            case CH32_RX_LENGTH_L:
                rx_length_ |= (byte << 8);
                rx_data_index_ = 0;
                if (rx_length_ > 512) {
                    resetRxState();
                } else if (rx_length_ == 0) {
                    rx_state_ = CH32_RX_CHECKSUM;
                } else {
                    rx_state_ = CH32_RX_DATA;
                }
                break;

            case CH32_RX_DATA:
                rx_data_[rx_data_index_++] = byte;
                if (rx_data_index_ >= rx_length_) {
                    rx_state_ = CH32_RX_CHECKSUM;
                }
                break;

            case CH32_RX_CHECKSUM:
                rx_checksum_ = byte;
                processReceivedFrame();
                resetRxState();
                break;
        }
    }
}

bool CH32Protocol::sendFrame(uint8_t type, const uint8_t* data, uint16_t len) {
    if (len > 512) return false;

    // 发送帧头
    serial_->write(CH32_FRAME_HEADER_0);
    serial_->write(CH32_FRAME_HEADER_1);

    // 发送类型
    serial_->write(type);

    // 发送长度（小端序）
    serial_->write(len & 0xFF);
    serial_->write((len >> 8) & 0xFF);

    // 发送数据
    if (len > 0 && data != nullptr) {
        serial_->write(data, len);
    }

    // 计算并发送校验和
    uint8_t checksum = type;
    checksum ^= (len & 0xFF);
    checksum ^= (len >> 8);
    if (len > 0 && data != nullptr) {
        checksum ^= calculateChecksum(data, len);
    }
    serial_->write(checksum);

    return true;
}

bool CH32Protocol::sendHello() {
    const char* hello = "{\"type\":\"hello\",\"device\":\"ESP32S3\"}";
    return sendFrame(CH32_MSG_HELLO, (const uint8_t*)hello, strlen(hello));
}

bool CH32Protocol::sendHeartbeat() {
    return sendFrame(CH32_MSG_HEARTBEAT, nullptr, 0);
}

bool CH32Protocol::sendWakeWord(const char* wake_word) {
    char json[128];
    snprintf(json, sizeof(json), "{\"type\":\"wake_word\",\"text\":\"%s\"}", wake_word);
    return sendFrame(CH32_MSG_WAKE_WORD, (const uint8_t*)json, strlen(json));
}

bool CH32Protocol::sendStartListen(uint8_t mode) {
    const char* mode_str[] = {"auto", "manual", "realtime"};
    char json[128];
    snprintf(json, sizeof(json), "{\"type\":\"start_listen\",\"mode\":\"%s\"}",
             mode_str[mode % 3]);
    return sendFrame(CH32_MSG_START_LISTEN, (const uint8_t*)json, strlen(json));
}

bool CH32Protocol::sendStopListen() {
    const char* json = "{\"type\":\"stop_listen\"}";
    return sendFrame(CH32_MSG_STOP_LISTEN, (const uint8_t*)json, strlen(json));
}

bool CH32Protocol::sendText(const char* text) {
    return sendFrame(CH32_MSG_TEXT, (const uint8_t*)text, strlen(text));
}

bool CH32Protocol::sendSensorDataRequest() {
    return sendFrame(CH32_MSG_SENSOR_DATA, nullptr, 0);
}

bool CH32Protocol::sendAck() {
    return sendFrame(CH32_MSG_ACK, nullptr, 0);
}

bool CH32Protocol::sendNack() {
    return sendFrame(CH32_MSG_NACK, nullptr, 0);
}
```

### 3. Arduino 主程序示例 (main.ino)

```cpp
#include "ch32_protocol.h"

// 使用 UART2 与 CH32V307 通信
// ESP32S3: TX=GPIO17, RX=GPIO18
CH32Protocol ch32(&Serial2);

unsigned long lastHeartbeat = 0;
unsigned long lastSensorRequest = 0;

void onCH32Message(uint8_t type, const uint8_t* data, uint16_t len) {
    Serial.printf("[CH32] Message received: type=0x%02X, len=%d\n", type, len);

    switch (type) {
        case CH32_MSG_HELLO:
            Serial.println("[CH32] Hello received");
            if (len > 0) {
                Serial.printf("  Data: %.*s\n", len, data);
            }
            ch32.sendAck();
            break;

        case CH32_MSG_HEARTBEAT:
            Serial.println("[CH32] Heartbeat received");
            break;

        case CH32_MSG_SENSOR_DATA:
            Serial.println("[CH32] Sensor data received");
            if (len > 0) {
                Serial.printf("  JSON: %.*s\n", len, data);
                // 解析 JSON 数据
                // {"weight":123.45,"temperature":25.30,"humidity":60.50,"ad":8388608}
            }
            break;

        case CH32_MSG_ACK:
            Serial.println("[CH32] ACK received");
            break;

        case CH32_MSG_NACK:
            Serial.println("[CH32] NACK received");
            break;

        default:
            Serial.printf("[CH32] Unknown message type: 0x%02X\n", type);
            break;
    }
}

void setup() {
    Serial.begin(115200);
    delay(1000);

    Serial.println("ESP32S3 CH32 Protocol Test");
    Serial.println("===========================");

    // 初始化 CH32 协议（使用 UART2，波特率 115200）
    ch32.begin(115200);
    ch32.setMessageCallback(onCH32Message);

    // 发送 Hello 消息
    Serial.println("Sending Hello to CH32...");
    ch32.sendHello();
}

void loop() {
    // 处理接收到的消息
    ch32.update();

    unsigned long now = millis();

    // 每 5 秒发送一次心跳
    if (now - lastHeartbeat >= 5000) {
        lastHeartbeat = now;
        Serial.println("Sending heartbeat...");
        ch32.sendHeartbeat();
    }

    // 每 3 秒请求一次传感器数据
    if (now - lastSensorRequest >= 3000) {
        lastSensorRequest = now;
        Serial.println("Requesting sensor data...");
        ch32.sendSensorDataRequest();
    }

    delay(10);
}
```

## 测试步骤

### 1. 硬件连接

```
CH32V307 (USART3)  <-->  ESP32S3 (UART2)
    PB10 (TX)      <-->  GPIO18 (RX)
    PB11 (RX)      <-->  GPIO17 (TX)
    GND            <-->  GND
```

### 2. 编译和烧录

1. **CH32V307 端**：使用 MounRiver Studio 编译并烧录
2. **ESP32S3 端**：使用 Arduino IDE 编译并烧录

### 3. 测试命令

在 CH32V307 的串口终端（USART1，调试口）可以看到：

```
[esp32_protocol] Initialized
[app] Application initialized
[app] ESP32 protocol ready on USART3

[app] ESP32 message received: type=0x01, len=38
[ESP32] Hello message received
  Data: {"type":"hello","device":"ESP32S3"}
[ESP32] ACK sent

[app] ESP32 message received: type=0x03, len=0
[ESP32] Heartbeat received

[app] ESP32 message received: type=0x40, len=0
[ESP32] Sensor data request
[ESP32] Sensor data sent: {"weight":0.00,"temperature":25.30,"humidity":60.50,"ad":8388608}
```

## 协议扩展

如需添加新的消息类型，只需：

1. 在 `esp32_protocol.h` 中添加新的消息类型枚举
2. 在 `esp32_protocol.c` 中添加对应的发送函数
3. 在 `app.c` 的 `esp32_message_callback` 中添加处理逻辑
4. 在 ESP32 端的 `ch32_protocol.h` 和 `onCH32Message` 中添加对应处理

## 注意事项

1. **波特率匹配**：确保两端串口波特率一致（默认 115200）
2. **电平匹配**：CH32V307 和 ESP32S3 都是 3.3V 逻辑，可直接连接
3. **校验和**：协议使用异或校验，确保数据完整性
4. **帧长度限制**：最大数据长度 506 字节（512 - 6 字节帧头）
5. **并发处理**：CH32V307 端同时支持文本调试命令和二进制协议帧

## 调试技巧

1. 使用逻辑分析仪抓取串口数据，验证协议帧格式
2. 在 `esp32_protocol_receive_byte` 中添加调试输出，查看状态机转换
3. 检查校验和计算是否正确
4. 确认字节序（小端序）是否一致
