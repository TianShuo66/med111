# CH32V307 与 ESP32S3 串口通信实现

## 项目概述

本项目实现了 CH32V307 上位机与 ESP32S3 语音交互模块之间的串口通信协议。协议设计参考了 [xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) 项目，采用简洁的二进制帧格式，支持传感器数据上报、语音交互控制等功能。

## 主要特性

✅ **简洁高效的协议帧**：帧头 2 字节 + 类型 1 字节 + 长度 2 字节 + 数据 N 字节 + 校验 1 字节
✅ **可靠的数据传输**：异或校验确保数据完整性
✅ **状态机解析**：抗干扰能力强，适合嘈杂环境
✅ **双向通信**：支持请求-响应模式
✅ **灵活扩展**：消息类型可自由扩展
✅ **兼容并存**：与文本调试命令共存，互不干扰

## 文件结构

```
app/
├── esp32_protocol.h          # 协议头文件（消息类型、函数声明）
├── esp32_protocol.c          # 协议实现（状态机、收发函数）
├── app.c                     # 应用层集成（消息处理回调）
└── app.h                     # 应用层头文件

User/
└── ch32v30x_it.c             # 中断处理（USART3 接收中断）

文档/
├── PROTOCOL_SPEC.md          # 协议详细规范
└── ESP32_TEST_EXAMPLE.md     # ESP32 端测试代码示例
```

## 快速开始

### 1. 硬件连接

```
CH32V307 (USART3)  <-->  ESP32S3 (UART2)
    PB10 (TX)      <-->  GPIO18 (RX)
    PB11 (RX)      <-->  GPIO17 (TX)
    GND            <-->  GND
```

### 2. CH32V307 端编译

使用 MounRiver Studio 打开项目，编译并烧录到 CH32V307。

### 3. ESP32S3 端测试

参考 [ESP32_TEST_EXAMPLE.md](ESP32_TEST_EXAMPLE.md) 中的 Arduino 示例代码。

### 4. 验证通信

打开 CH32V307 的串口终端（USART1，115200 bps），应该看到：

```
[esp32_protocol] Initialized
[app] ESP32 protocol ready on USART3

[app] ESP32 message received: type=0x01, len=38
[ESP32] Hello message received
  Data: {"type":"hello","device":"ESP32S3"}
```

## 协议帧格式

```
+--------+--------+------+--------+--------+---------+----------+
| 帧头0  | 帧头1  | 类型 | 长度L  | 长度H  |  数据   |  校验和  |
+--------+--------+------+--------+--------+---------+----------+
|  0xAA  |  0x55  | 1字节| 1字节  | 1字节  | N字节   |  1字节   |
+--------+--------+------+--------+--------+---------+----------+
```

## 支持的消息类型

| 类型 | 值 | 说明 |
|------|-----|------|
| HELLO | 0x01 | 握手消息 |
| HEARTBEAT | 0x03 | 心跳消息 |
| WAKE_WORD | 0x20 | 唤醒词检测 |
| START_LISTEN | 0x21 | 开始监听 |
| STOP_LISTEN | 0x22 | 停止监听 |
| TEXT | 0x30 | 文本消息 |
| SENSOR_DATA | 0x40 | 传感器数据 |
| ACK | 0xF0 | 确认消息 |
| NACK | 0xF1 | 否定确认 |
| ERROR | 0xF2 | 错误消息 |

完整消息类型定义见 [PROTOCOL_SPEC.md](PROTOCOL_SPEC.md)。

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
// 发送请求
ch32.sendSensorDataRequest();

// 接收响应
void onCH32Message(uint8_t type, const uint8_t* data, uint16_t len) {
    if (type == CH32_MSG_SENSOR_DATA) {
        Serial.printf("Sensor data: %.*s\n", len, data);
        // 解析 JSON: {"weight":123.45,"temperature":25.30,"humidity":60.50}
    }
}
```

## API 参考

### CH32V307 端

#### 初始化

```c
void esp32_protocol_init(void);
void esp32_protocol_register_callback(esp32_msg_callback_t callback);
```

#### 发送函数

```c
int esp32_protocol_send_frame(uint8_t type, const uint8_t *data, uint16_t len);
int esp32_protocol_send_hello(void);
int esp32_protocol_send_heartbeat(void);
int esp32_protocol_send_wake_word(const char *wake_word);
int esp32_protocol_send_start_listen(esp32_listen_mode_t mode);
int esp32_protocol_send_stop_listen(void);
int esp32_protocol_send_text(const char *text);
int esp32_protocol_send_sensor_data(const char *json_str);
int esp32_protocol_send_ack(void);
int esp32_protocol_send_nack(void);
```

#### 接收处理

```c
// 在 USART3 中断中调用
void esp32_protocol_receive_byte(uint8_t byte);

// 消息回调函数类型
typedef void (*esp32_msg_callback_t)(uint8_t type, const uint8_t *data, uint16_t len);
```

### ESP32S3 端

参考 [ESP32_TEST_EXAMPLE.md](ESP32_TEST_EXAMPLE.md) 中的完整 Arduino 库实现。

## 调试技巧

1. **串口监视器**：CH32V307 的 USART1 会输出详细的协议日志
2. **逻辑分析仪**：抓取 USART3 的 TX/RX 信号，验证帧格式
3. **校验和验证**：使用 Python 脚本验证校验和计算是否正确
4. **帧格式检查**：确认字节序（小端序）是否一致

详细调试方法见 [PROTOCOL_SPEC.md](PROTOCOL_SPEC.md#调试方法)。

## 性能指标

- **帧开销**：6 字节
- **最大吞吐量**：约 11.5 KB/s（115200 bps）
- **延迟**：< 1 ms（单帧传输时间）
- **最大数据长度**：512 字节

## 扩展建议

- 添加序列号字段，检测丢包和重复包
- 升级为 CRC16 校验，提高错误检测能力
- 添加数据压缩（LZ4/zlib），提高传输效率
- 实现多从机支持（添加地址字段）

详细扩展方案见 [PROTOCOL_SPEC.md](PROTOCOL_SPEC.md#扩展建议)。

## 常见问题

**Q: 为什么同时支持文本命令和二进制协议？**
A: 文本命令用于调试和手动测试，二进制协议用于高效的机器间通信。两者通过帧头区分（文本命令不会以 0xAA 0x55 开头），互不干扰。

**Q: 如何确保两端字节序一致？**
A: 协议明确规定使用小端序（Little-Endian），在发送和接收时都需要注意字节序转换。

**Q: 协议支持多从机吗？**
A: 当前协议是点对点的。如需支持多从机，需要添加地址字段和总线仲裁机制。

更多问题见 [PROTOCOL_SPEC.md](PROTOCOL_SPEC.md#常见问题)。

## 参考资料

- [xiaozhi-esp32 项目](https://github.com/78/xiaozhi-esp32) - 语音交互模块参考实现
- [CH32V307 数据手册](https://www.wch.cn/products/CH32V307.html)
- [ESP32S3 技术参考手册](https://www.espressif.com/sites/default/files/documentation/esp32-s3_technical_reference_manual_cn.pdf)

## 版本历史

- **v1.0** (2025-05-06): 初始版本
  - 实现基本的双向通信
  - 支持传感器数据查询
  - 支持语音交互控制消息
  - 完整的文档和测试示例

## 许可证

MIT License

## 作者

CH32V307 开发团队

---

**注意**：本实现基于 xiaozhi-esp32 项目的协议设计，感谢原作者的开源贡献。
