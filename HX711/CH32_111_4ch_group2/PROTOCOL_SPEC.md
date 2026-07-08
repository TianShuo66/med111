# CH32V307 与 ESP32S3 串口通信协议文档

## 概述

本协议用于 CH32V307 上位机与 ESP32S3 语音交互模块之间的串口通信。协议设计参考了 xiaozhi-esp32 项目的二进制协议格式，采用简洁的帧结构和异或校验，确保数据传输的可靠性。

## 协议特点

- ✅ **简洁高效**：帧头仅 2 字节，开销小
- ✅ **可靠传输**：异或校验确保数据完整性
- ✅ **状态机解析**：抗干扰能力强
- ✅ **双向通信**：支持请求-响应模式
- ✅ **扩展性强**：消息类型可灵活扩展
- ✅ **兼容并存**：与文本调试命令共存，互不干扰

## 协议帧格式

```
+--------+--------+------+--------+--------+---------+----------+
| 帧头0  | 帧头1  | 类型 | 长度L  | 长度H  |  数据   |  校验和  |
+--------+--------+------+--------+--------+---------+----------+
|  0xAA  |  0x55  | 1字节| 1字节  | 1字节  | N字节   |  1字节   |
+--------+--------+------+--------+--------+---------+----------+
```

### 字段说明

| 字段 | 长度 | 说明 |
|------|------|------|
| 帧头 | 2字节 | 固定为 `0xAA 0x55`，用于帧同步 |
| 类型 | 1字节 | 消息类型，见下表 |
| 长度 | 2字节 | 数据长度（小端序），不包含帧头、类型、长度、校验和 |
| 数据 | N字节 | 消息负载，可以是 JSON 字符串或二进制数据 |
| 校验 | 1字节 | 异或校验：`类型 ^ 长度L ^ 长度H ^ 数据[0] ^ ... ^ 数据[N-1]` |

### 帧长度限制

- **最小帧长度**：6 字节（无数据时）
- **最大帧长度**：518 字节（512 字节数据 + 6 字节帧头）
- **最大数据长度**：512 字节

## 消息类型定义

### 控制消息 (0x01 - 0x0F)

| 类型 | 值 | 方向 | 说明 | 数据格式 |
|------|-----|------|------|----------|
| HELLO | 0x01 | 双向 | 握手消息 | JSON: `{"type":"hello","device":"xxx"}` |
| GOODBYE | 0x02 | 双向 | 断开消息 | 无数据 |
| HEARTBEAT | 0x03 | 双向 | 心跳消息 | 无数据 |

### 音频通道控制 (0x10 - 0x1F)

| 类型 | 值 | 方向 | 说明 | 数据格式 |
|------|-----|------|------|----------|
| AUDIO_OPEN | 0x10 | ESP32→CH32 | 打开音频通道 | JSON: 音频参数 |
| AUDIO_CLOSE | 0x11 | ESP32→CH32 | 关闭音频通道 | 无数据 |
| AUDIO_DATA | 0x12 | 双向 | 音频数据 | 二进制：OPUS 编码数据 |

### 语音交互控制 (0x20 - 0x2F)

| 类型 | 值 | 方向 | 说明 | 数据格式 |
|------|-----|------|------|----------|
| WAKE_WORD | 0x20 | ESP32→CH32 | 唤醒词检测 | JSON: `{"type":"wake_word","text":"小智"}` |
| START_LISTEN | 0x21 | ESP32→CH32 | 开始监听 | JSON: `{"type":"start_listen","mode":"auto"}` |
| STOP_LISTEN | 0x22 | ESP32→CH32 | 停止监听 | JSON: `{"type":"stop_listen"}` |
| ABORT_SPEAK | 0x23 | ESP32→CH32 | 中止说话 | JSON: `{"type":"abort_speak","reason":"wake_word_detected"}` |

### 数据消息 (0x30 - 0x3F)

| 类型 | 值 | 方向 | 说明 | 数据格式 |
|------|-----|------|------|----------|
| TEXT | 0x30 | 双向 | 文本消息 | 字符串 |

### 传感器数据 (0x40 - 0x4F)

| 类型 | 值 | 方向 | 说明 | 数据格式 |
|------|-----|------|------|----------|
| SENSOR_DATA | 0x40 | ESP32→CH32（请求）<br>CH32→ESP32（响应） | 传感器数据 | JSON: `{"weight":123.45,"temperature":25.30,"humidity":60.50,"ad":8388608}` |

### 响应消息 (0xF0 - 0xFF)

| 类型 | 值 | 方向 | 说明 | 数据格式 |
|------|-----|------|------|----------|
| ACK | 0xF0 | 双向 | 确认消息 | 无数据 |
| NACK | 0xF1 | 双向 | 否定确认 | 无数据 |
| ERROR | 0xF2 | 双向 | 错误消息 | 字符串：错误描述 |

## 通信流程

### 1. 初始化握手

```
ESP32S3                          CH32V307
   |                                |
   |-------- HELLO (0x01) --------->|
   |                                |
   |<------- ACK (0xF0) ------------|
   |                                |
```

### 2. 心跳保活

```
ESP32S3                          CH32V307
   |                                |
   |------ HEARTBEAT (0x03) ------->|
   |                                |
   |<----- HEARTBEAT (0x03) --------|
   |                                |
```

### 3. 传感器数据查询

```
ESP32S3                          CH32V307
   |                                |
   |--- SENSOR_DATA (0x40, 空) ---->|
   |                                |
   |<-- SENSOR_DATA (0x40, JSON) ---|
   |                                |
```

### 4. 唤醒词检测通知

```
ESP32S3                          CH32V307
   |                                |
   |---- WAKE_WORD (0x20, JSON) --->|
   |                                |
   |<------- ACK (0xF0) ------------|
   |                                |
```

## 实现细节

### CH32V307 端

#### 文件结构

```
app/
├── esp32_protocol.h      # 协议头文件
├── esp32_protocol.c      # 协议实现
├── app.c                 # 应用层集成
└── app.h                 # 应用层头文件

User/
└── ch32v30x_it.c         # 中断处理（USART3）
```

#### 关键函数

```c
// 初始化协议
void esp32_protocol_init(void);

// 注册消息回调
void esp32_protocol_register_callback(esp32_msg_callback_t callback);

// 接收字节（在中断中调用）
void esp32_protocol_receive_byte(uint8_t byte);

// 发送协议帧
int esp32_protocol_send_frame(uint8_t type, const uint8_t *data, uint16_t len);

// 便捷发送函数
int esp32_protocol_send_hello(void);
int esp32_protocol_send_heartbeat(void);
int esp32_protocol_send_sensor_data(const char *json_str);
int esp32_protocol_send_ack(void);
```

#### 接收状态机

```
IDLE --> HEADER_0 --> HEADER_1 --> TYPE --> LENGTH_L --> LENGTH_H
                                                              |
                                                              v
                                                            DATA
                                                              |
                                                              v
                                                          CHECKSUM
                                                              |
                                                              v
                                                      处理完整帧 --> IDLE
```

### ESP32S3 端

#### Arduino 库结构

```
ch32_protocol.h           # 协议类定义
ch32_protocol.cpp         # 协议类实现
main.ino                  # 主程序
```

#### 关键类方法

```cpp
class CH32Protocol {
public:
    CH32Protocol(HardwareSerial* serial);
    void begin(unsigned long baud);
    void setMessageCallback(void (*callback)(uint8_t, const uint8_t*, uint16_t));
    void update();  // 在 loop() 中调用

    bool sendFrame(uint8_t type, const uint8_t* data, uint16_t len);
    bool sendHello();
    bool sendHeartbeat();
    bool sendSensorDataRequest();
    bool sendAck();
};
```

## 硬件连接

### 引脚定义

| CH32V307 | 功能 | ESP32S3 | 功能 |
|----------|------|---------|------|
| PB10 | USART3 TX | GPIO18 | UART2 RX |
| PB11 | USART3 RX | GPIO17 | UART2 TX |
| GND | 地 | GND | 地 |

### 电气特性

- **电压**：3.3V（两端均为 3.3V 逻辑，可直接连接）
- **波特率**：115200 bps（可配置）
- **数据位**：8
- **停止位**：1
- **校验位**：无

## 使用示例

### CH32V307 端发送传感器数据

```c
// 读取传感器
float weight = HX711_GetWeight();
float temperature, humidity;
SHT31_ReadData(&temperature, &humidity);

// 构造 JSON
char json[256];
snprintf(json, sizeof(json),
         "{\"weight\":%.2f,\"temperature\":%.2f,\"humidity\":%.2f}",
         weight, temperature, humidity);

// 发送
esp32_protocol_send_sensor_data(json);
```

### ESP32S3 端请求传感器数据

```cpp
void loop() {
    ch32.update();  // 处理接收

    if (millis() - lastRequest >= 3000) {
        lastRequest = millis();
        ch32.sendSensorDataRequest();  // 请求数据
    }
}

void onCH32Message(uint8_t type, const uint8_t* data, uint16_t len) {
    if (type == CH32_MSG_SENSOR_DATA) {
        Serial.printf("Sensor data: %.*s\n", len, data);
        // 解析 JSON 并使用数据
    }
}
```

## 调试方法

### 1. 串口监视器

CH32V307 的 USART1（调试口）会输出详细日志：

```
[esp32_protocol] Initialized
[app] ESP32 protocol ready on USART3

[app] ESP32 message received: type=0x01, len=38
[ESP32] Hello message received
  Data: {"type":"hello","device":"ESP32S3"}

[app] ESP32 message received: type=0x40, len=0
[ESP32] Sensor data request
[ESP32] Sensor data sent: {"weight":123.45,"temperature":25.30,"humidity":60.50}
```

### 2. 逻辑分析仪

使用逻辑分析仪抓取 USART3 的 TX/RX 信号，验证协议帧格式：

```
TX: AA 55 01 00 26 7B 22 74 79 70 65 22 3A 22 68 65 6C 6C 6F 22 2C 22 64 65 76 69 63 65 22 3A 22 43 48 33 32 56 33 30 37 22 7D 5C
    |帧头| |类型| |长度| |-------------------------- JSON 数据 --------------------------| |校验|
```

### 3. 校验和计算验证

```python
# Python 脚本验证校验和
def calc_checksum(data):
    checksum = 0
    for byte in data:
        checksum ^= byte
    return checksum

# 示例：type=0x01, length=0x0026, data="{"type":"hello",...}"
type_byte = 0x01
length_l = 0x26
length_h = 0x00
data = b'{"type":"hello","device":"CH32V307"}'

checksum = type_byte ^ length_l ^ length_h
for byte in data:
    checksum ^= byte

print(f"Checksum: 0x{checksum:02X}")  # 应该输出 0x5C
```

## 错误处理

### 校验和错误

```c
// CH32V307 端
if (calc_checksum != rx_buffer.checksum) {
    rx_error_count++;
    printf("[esp32_protocol] Checksum error: calc=0x%02X, recv=0x%02X\r\n",
           calc_checksum, rx_buffer.checksum);
    return;  // 丢弃该帧
}
```

### 长度超限

```c
// 检查长度是否合法
if (rx_buffer.length > ESP32_FRAME_DATA_MAX) {
    rx_error_count++;
    reset_rx_state();  // 重置状态机
}
```

### 超时处理

建议在应用层实现超时机制：

```c
// 示例：5 秒未收到心跳则认为连接断开
if (millis() - last_heartbeat_time > 5000) {
    printf("[ESP32] Connection timeout\r\n");
    // 重新初始化或报警
}
```

## 性能指标

- **帧开销**：6 字节（帧头 2 + 类型 1 + 长度 2 + 校验 1）
- **最大吞吐量**：约 11.5 KB/s（115200 bps，考虑起始位和停止位）
- **延迟**：< 1 ms（单帧传输时间）
- **可靠性**：异或校验可检测单比特错误

## 扩展建议

### 1. 添加序列号

在帧头后添加 2 字节序列号，用于检测丢包和重复包：

```
+--------+--------+--------+--------+------+--------+--------+---------+----------+
| 帧头0  | 帧头1  | 序列号L | 序列号H | 类型 | 长度L  | 长度H  |  数据   |  校验和  |
+--------+--------+--------+--------+------+--------+--------+---------+----------+
```

### 2. 添加 CRC16 校验

将异或校验升级为 CRC16，提高错误检测能力：

```c
uint16_t crc16_ccitt(const uint8_t *data, uint16_t len) {
    uint16_t crc = 0xFFFF;
    for (uint16_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (uint8_t j = 0; j < 8; j++) {
            if (crc & 0x8000)
                crc = (crc << 1) ^ 0x1021;
            else
                crc <<= 1;
        }
    }
    return crc;
}
```

### 3. 添加压缩

对于大量 JSON 数据，可以使用 zlib 或 LZ4 压缩：

```c
// 发送前压缩
uint8_t compressed[512];
uint16_t compressed_len = lz4_compress(json_data, json_len, compressed, sizeof(compressed));
esp32_protocol_send_frame(ESP32_MSG_SENSOR_DATA | 0x80, compressed, compressed_len);
// 最高位表示已压缩
```

## 常见问题

### Q1: 为什么同时支持文本命令和二进制协议？

A: 文本命令用于调试和手动测试，二进制协议用于高效的机器间通信。两者通过帧头区分，互不干扰。

### Q2: 如何确保两端字节序一致？

A: 协议明确规定使用小端序（Little-Endian），在发送和接收时都需要注意字节序转换。

### Q3: 如果 ESP32 和 CH32 同时发送会怎样？

A: 串口是半双工通信，同时发送会导致数据冲突。建议使用请求-响应模式，或者实现 CSMA/CD 机制。

### Q4: 协议支持多从机吗？

A: 当前协议是点对点的。如需支持多从机，需要添加地址字段和总线仲裁机制。

## 参考资料

- [xiaozhi-esp32 项目](https://github.com/78/xiaozhi-esp32)
- [CH32V307 数据手册](https://www.wch.cn/products/CH32V307.html)
- [ESP32S3 技术参考手册](https://www.espressif.com/sites/default/files/documentation/esp32-s3_technical_reference_manual_cn.pdf)

## 版本历史

- **v1.0** (2025-05-06): 初始版本，实现基本的双向通信和传感器数据查询

---

**作者**: CH32V307 开发团队
**日期**: 2025-05-06
**许可**: MIT License
