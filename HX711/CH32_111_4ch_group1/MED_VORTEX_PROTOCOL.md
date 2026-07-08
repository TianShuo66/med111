# CH32V307 与 ESP32S3 Med-Vortex 串口协议实现

## 协议格式

基于你的 ESP32 Med-Vortex 项目的实际协议：

```
帧格式: 55 AA [CMD] [DATA...] [XOR] BB

- 帧头: 0x55 0xAA (2字节)
- CMD:  命令字节 (1字节)
- DATA: 可变长度数据 (0-64字节)
- XOR:  CMD^DATA[0]^...^DATA[n] 异或校验 (1字节)
- 帧尾: 0xBB (1字节)
```

## 命令定义

### ESP32 → CH32 (查询命令)

| 命令 | 值 | 数据 | 说明 |
|------|-----|------|------|
| OPEN_CABINET | 0x01 | 柜号(0x01/0x02/0x03) | 打开柜门 |
| QUERY_WEIGHT | 0x02 | 无 | 查询重量 |
| QUERY_REMAIN | 0x03 | 无 | 查询耗材余量 |
| QUERY_ENV | 0x04 | 无 | 查询环境数据(温湿度) |
| LOCK_ALL | 0x0F | 0xFF | 全柜锁定 |

### CH32 → ESP32 (回传命令)

| 命令 | 值 | 数据格式 | 说明 |
|------|-----|----------|------|
| WEIGHT_REPLY | 0xB1 | [weight_h][weight_l] | 重量回传(克，大端) |
| ENV_REPLY | 0xB2 | [temp_h][temp_l][humi_h][humi_l] | 环境回传(x10，大端) |
| REMAIN_REPLY | 0xB4 | [remain_h][remain_l] | 余量回传(大端) |
| AUTH_RESULT | 0x62 | [user_id_h][user_id_l][auth_result] | 鉴权结果(1=通过) |
| RFID_ANOMALY | 0x65 | 0x01 | RFID异常告警 |
| LOW_STOCK_WARN | 0x51 | 无 | 余量预警 |
| CHECKOUT_LIST | 0x66 | [count][id1_h][id1_l]... | 结算清单 |

## 硬件连接

```
CH32V307 (USART3)  <-->  ESP32S3 (UART1)
    PB10 (TX)      <-->  GPIO18 (RX)
    PB11 (RX)      <-->  GPIO17 (TX)
    GND            <-->  GND
```

波特率: 115200 bps

## 使用示例

### CH32V307 端

#### 发送重量回传

```c
// 读取HX711重量
uint32_t ad = HX711_GetFilteredValue();
float weight_val = (float)(ad - HX711_GetOffset()) / HX711_GetScale();
uint16_t weight_g = (uint16_t)weight_val;

// 发送重量回传 (大端序)
esp32_protocol_send_weight(weight_g);
```

#### 发送环境数据回传

```c
// 读取SHT31温湿度
float temperature, humidity;
SHT31_ReadData(&temperature, &humidity);

// 发送环境数据回传 (x10，大端序)
esp32_protocol_send_env(temperature, humidity);
```

#### 发送鉴权结果

```c
// 鉴权通过
esp32_protocol_send_auth_result(1001, 1);  // user_id=1001, result=1(通过)

// 鉴权失败
esp32_protocol_send_auth_result(1002, 0);  // user_id=1002, result=0(失败)
```

#### 发送RFID异常告警

```c
esp32_protocol_send_rfid_anomaly();
```

### ESP32S3 端

你的 ESP32 代码已经在 `med_vortex_uart.c` 中实现了完整的协议处理。

#### 发送查询命令

```c
// 查询重量
med_uart_send_cmd(0x02, 0x00);

// 查询环境数据
med_uart_send_cmd(0x04, 0x00);

// 打开一号柜门
med_uart_send_cmd(0x01, 0x01);

// 全柜锁定
med_uart_send_cmd(0x0F, 0xFF);
```

## 协议帧示例

### 查询重量 (ESP32 → CH32)

```
55 AA 02 00 02 BB
|帧头| |CMD| |XOR| |帧尾|

CMD = 0x02 (QUERY_WEIGHT)
DATA = 无
XOR = 0x02 ^ 0x00 = 0x02
```

### 重量回传 (CH32 → ESP32)

```
55 AA B1 01 F4 44 BB
|帧头| |CMD| |DATA| |XOR| |帧尾|

CMD = 0xB1 (WEIGHT_REPLY)
DATA = 0x01 0xF4 (500克，大端序)
XOR = 0xB1 ^ 0x01 ^ 0xF4 = 0x44
```

### 环境数据回传 (CH32 → ESP32)

```
55 AA B2 00 FA 02 58 A9 BB
|帧头| |CMD| |温度| |湿度| |XOR| |帧尾|

CMD = 0xB2 (ENV_REPLY)
DATA = 0x00FA (25.0°C x10 = 250)
       0x0258 (60.0% x10 = 600)
XOR = 0xB2 ^ 0x00 ^ 0xFA ^ 0x02 ^ 0x58 = 0xA9
```

## 调试输出

CH32V307 的 USART1 (调试口) 会输出详细日志：

```
[esp32_protocol] Initialized (Med-Vortex protocol)
[app] ESP32 protocol ready on USART3

[app] ESP32 CMD received: cmd=0x02, len=0
[ESP32] 查询重量
[ESP32] 重量回传: 500 g

[app] ESP32 CMD received: cmd=0x04, len=0
[ESP32] 查询环境数据
[ESP32] 环境回传: T=25.0°C, H=60.0%
```

## 注意事项

1. **字节序**: 所有多字节数据使用**大端序**(Big-Endian)
2. **温湿度**: 发送时需要 x10，例如 25.3°C 发送为 253
3. **XOR校验**: 包含 CMD 和所有 DATA 字节
4. **帧尾检测**: 接收时遇到 0xBB 表示帧结束，前一个字节是 XOR
5. **并发处理**: CH32V307 端同时支持文本调试命令和二进制协议帧

## 文件清单

- `app/esp32_protocol.h` - 协议头文件
- `app/esp32_protocol.c` - 协议实现
- `app/app.c` - 应用层集成
- `User/ch32v30x_it.c` - 中断处理

## 测试方法

1. 编译并烧录 CH32V307 代码
2. ESP32 端使用你的 med-vortex 代码
3. 连接硬件（TX-RX交叉，GND共地）
4. 打开 CH32V307 的串口监视器（USART1，115200）
5. ESP32 发送查询命令，观察 CH32 的回传

## 协议对比

| 项目 | 原设计 | Med-Vortex 实际 |
|------|--------|-----------------|
| 帧头 | 0xAA 0x55 | 0x55 0xAA |
| 帧尾 | 无 | 0xBB |
| 长度字段 | 有(2字节) | 无(通过帧尾检测) |
| 校验 | 类型+长度+数据 | CMD+数据 |
| 最大数据 | 512字节 | 64字节 |

Med-Vortex 协议更简洁，适合嵌入式实时通信。

---

**版本**: v1.0 (基于 Med-Vortex 实际协议)
**日期**: 2025-05-06
