# Med-Vortex 医疗SPD智能柜 操作文档

## 一、系统概述

Med-Vortex 是基于 ESP32-S3-N32R16V 的纯离线医疗SPD语音智能柜控制器。

**核心能力：**
- 离线语音识别（MultiNet6 中文命令词，15条命令）
- 离线语音合成（ESP Chinese TTS，中文播报）
- UART 与 CH32 下位机双向通信
- SSD1306 OLED 128x32 状态显示
- 三级音频优先级抢占（P0紧急 > P1业务 > P2普通）

---

## 二、硬件接线

### 2.1 GPIO 分配总表

| 功能 | GPIO | 说明 |
|------|------|------|
| **INMP441 麦克风** | | |
| MIC_WS | GPIO4 | 字选择 |
| MIC_SCK | GPIO5 | 位时钟 |
| MIC_DIN | GPIO6 | 数据输入 |
| **MAX98357A 功放** | | |
| SPK_DOUT | GPIO7 | 数据输出 |
| SPK_BCLK | GPIO15 | 位时钟 |
| SPK_LRCK | GPIO16 | 左右声道时钟 |
| **UART1 (CH32通信)** | | |
| UART_TX | GPIO17 | ESP32→CH32 |
| UART_RX | GPIO18 | CH32→ESP32 |
| **OLED SSD1306** | | |
| I2C_SDA | GPIO41 | |
| I2C_SCL | GPIO42 | |
| **其他** | | |
| BOOT按键 | GPIO0 | 短按切换状态/长按重启 |
| WS2812 LED | GPIO48 | 状态指示灯 |
| Console TX | GPIO43 | 调试串口（勿占用） |
| Console RX | GPIO44 | 调试串口（勿占用） |

### 2.2 UART1 接线（与CH32下位机）

```
ESP32-S3          CH32
─────────         ─────
GPIO17 (TX) ───→  RX
GPIO18 (RX) ←───  TX
GND         ────  GND
```

参数：115200 bps, 8N1, 无流控

---

## 三、UART 通信协议

### 3.1 帧格式

```
┌──────┬──────┬──────┬────────────┬──────┬──────┐
│ 0x55 │ 0xAA │ CMD  │ DATA[0..n] │ XOR  │ 0xBB │
│ 帧头 │ 帧头 │ 命令 │   载荷     │ 校验 │ 帧尾 │
└──────┴──────┴──────┴────────────┴──────┴──────┘
```

- **帧头**: 固定 `0x55 0xAA`
- **CMD**: 1字节命令码
- **DATA**: 0~64字节可变载荷
- **XOR**: `CMD ^ DATA[0] ^ DATA[1] ^ ... ^ DATA[n]`
- **帧尾**: 固定 `0xBB`

### 3.2 ESP32 → CH32（下行命令）

| CMD | DATA | 长度 | 含义 | 语音触发词 |
|-----|------|------|------|-----------|
| `0x01` | `0x01` | 1 | 请求开1号柜 | "打开一号柜门" / "开一号柜" |
| `0x01` | `0x02` | 1 | 请求开2号柜 | "打开二号柜门" / "开二号柜" |
| `0x01` | `0x03` | 1 | 请求开3号柜(管制) | "打开三号柜门" / "开三号柜" |
| `0x0F` | `0xFF` | 1 | 全部锁门 | "操作完成锁门" / "锁门" |
| `0x02` | `0x00` | 1 | 查询重量 | "查询实时重量" / "查重量" |
| `0x03` | `0x00` | 1 | 查询耗材余量 | "查询耗材余量" / "查余量" |
| `0x04` | `0x00` | 1 | 查询温湿度 | "查询环境数值" / "查温度" |

**下行帧构造示例（开1号柜）：**

```
字节:  55  AA  01  01  00  BB
含义:  帧头    CMD DATA XOR 帧尾
XOR = 0x01 ^ 0x01 = 0x00
```

**下行帧构造示例（查重量）：**

```
字节:  55  AA  02  00  02  BB
XOR = 0x02 ^ 0x00 = 0x02
```

### 3.3 CH32 → ESP32（上行回传）

#### 3.3.1 鉴权结果 (CMD=0x62)

```
DATA: [user_id_高][user_id_低][auth_result]
auth_result: 1=通过, 0=失败
```

| 场景 | 帧数据 | ESP32 行为 |
|------|--------|-----------|
| 工号1001鉴权通过 | `55 AA 62 03 E9 01 89 BB` | TTS播报"XXX，权限确认请取药"，OLED显示姓名 |
| 工号1002鉴权失败 | `55 AA 62 03 EA 00 8B BB` | P0告警"警告，XXX权限不足"，OLED闪烁告警 |

说明：`0x03E9`=1001, `0x03EA`=1002

#### 3.3.2 管制品RFID异常 (CMD=0x65)

```
DATA: [0x01]  (异常标志)
```

- 仅3号柜(管制柜)时触发
- 触发P0最高优先级告警
- 循环播报3次"检测到物料异常"
- OLED显示"RFID异常"

帧示例：`55 AA 65 01 64 BB`

#### 3.3.3 重量回传 (CMD=0xB1)

```
DATA: [weight_高][weight_低]    (单位: 克, 大端序)
```

帧示例（1500克）：`55 AA B1 05 DC 68 BB`
- `0x05DC` = 1500
- XOR = `0xB1 ^ 0x05 ^ 0xDC` = `0x68`
- ESP32 TTS播报"当前重量为一千五百克" 或 "当前重量为一点五公斤"

#### 3.3.4 温湿度回传 (CMD=0xB2)

```
DATA: [temp_高][temp_低][humi_高][humi_低]
      温度x10          湿度x10        (大端序, 有符号)
```

帧示例（25.6℃, 65.0%）：`55 AA B2 01 00 02 8A 3B BB`
- 温度: `0x0100` = 256 → 25.6℃
- 湿度: `0x028A` = 650 → 65.0%

#### 3.3.5 耗材余量回传 (CMD=0xB4)

```
DATA: [remain_高][remain_低]    (数量, 大端序)
```

帧示例（剩余42个）：`55 AA B4 00 2A 9E BB`
- `0x002A` = 42

#### 3.3.6 余量预警 (CMD=0x51)

```
DATA: [0x01]
```

- P1强制插播"余量不足，请及时补货"
- OLED显示"预警：余量不足"

帧示例：`55 AA 51 01 50 BB`

#### 3.3.7 结算清单 (CMD=0x66)

```
DATA: [item_count][id1_高][id1_低][id2_高][id2_低]...
```

帧示例（2件耗材，ID=1和ID=2）：
```
55 AA 66 02 00 01 00 02 67 BB
```

#### 3.3.8 位置查询 (CMD=0xB0)

```
DATA: [item_id_高][item_id_低][cabinet_num]
```

帧示例（耗材1在3号柜）：`55 AA B0 00 01 03 B2 BB`

---

## 四、语音命令词表

### 4.1 支持的命令（15条，含别名）

| 命令ID | 主命令词(拼音) | 中文 | 别名 |
|--------|---------------|------|------|
| 0 | da kai yi hao gui men | 打开一号柜门 | 开一号柜 |
| 1 | da kai er hao gui men | 打开二号柜门 | 开二号柜 |
| 2 | da kai san hao gui men | 打开三号柜门 | 开三号柜 |
| 3 | cao zuo wan cheng suo men | 操作完成锁门 | 锁门 |
| 4 | cha xun shi shi zhong liang | 查询实时重量 | 查重量 |
| 5 | cha xun hao cai yu liang | 查询耗材余量 | 查余量 |
| 6 | cha xun huan jing shu zhi | 查询环境数值 | 查温度 |
| 7 | chong qi yu yin zhu li | 重启语音助理 | — |

### 4.2 识别模式

- **无唤醒词**，上电即进入连续识别
- 识别窗口 6 秒，超时自动重置继续监听
- TTS 播报期间暂停识别，播完自动恢复
- 单麦克风 + AFE 降噪（WebRTC VAD + NS）

---

## 五、业务流程

### 5.1 开柜流程

```
用户说"打开一号柜门"
    │
    ├─ ESP32 发送 UART: 55 AA 01 01 00 BB
    ├─ TTS 播报: "请刷权限卡"
    ├─ OLED 显示: "一号柜 / 请刷权限卡"
    ├─ 状态 → WAIT_AUTH, 启动10秒超时
    │
    ├─ CH32 回传鉴权 (CMD=0x62):
    │   ├─ 通过(auth=1): TTS "XXX，权限确认请取药"
    │   └─ 失败(auth=0): P0告警 "警告，XXX权限不足"
    │
    └─ 超时(10秒无响应): TTS "操作超时" → 复位待机
```

### 5.2 3号柜(管制柜)特殊流程

```
用户说"打开三号柜门"
    │
    ├─ 同上鉴权流程...
    ├─ 状态 → WAIT_AUTH_65 (额外监控0x65帧)
    │
    └─ CH32 上报 RFID 异常 (CMD=0x65):
        ├─ P0 最高优先级抢占
        ├─ 临时提升任务优先级
        ├─ 循环播报3次 "检测到物料异常"
        ├─ OLED 告警闪烁
        └─ 恢复后回到 IDLE
```

### 5.3 查询流程

```
用户说"查询实时重量"
    │
    ├─ TTS 播报: "正在查询中，请稍后"
    ├─ ESP32 发送 UART: 55 AA 02 00 02 BB
    ├─ 状态 → WAIT_REPLY, 启动5秒超时
    │
    ├─ CH32 回传 (CMD=0xB1):
    │   └─ TTS 播报实际数值, OLED 显示
    │
    └─ 超时: TTS "操作超时" → 复位待机
```

### 5.4 状态机

```
IDLE ──语音命令──→ WAIT_AUTH ──鉴权通过──→ IDLE
  │                    │
  │                    ├──鉴权失败──→ ALARM → IDLE
  │                    └──超时────→ IDLE
  │
  ├──语音命令──→ WAIT_AUTH_65 ──同上 + 0x65监控
  │
  ├──语音命令──→ WAIT_REPLY ──回传数据──→ IDLE
  │                  └──超时────→ IDLE
  │
  └──TTS播报──→ SPEAKING → IDLE
```

---

## 六、音频优先级

| 级别 | 场景 | 行为 |
|------|------|------|
| P0 (紧急) | 鉴权失败、RFID异常 | 立即停止当前TTS，抢占播报 |
| P1 (业务) | 余量预警 (0x51) | 强制插播 |
| P2 (普通) | 查询结果、开柜提示等 | 正常播报，不抢占 |

---

## 七、串口测试模式

不接 CH32 时，可通过 USB-TTL 在电脑上模拟全部业务流程。

### 7.1 开启方法

修改 `med_vortex_task.c` 第16行：

```c
#define MED_VORTEX_TEST_MODE  1    // 0=正常模式, 1=串口测试
```

重新编译烧录后，用 USB-TTL 连接 GPIO17(TX)/GPIO18(RX)，打开串口终端（115200 8N1）。

### 7.2 测试命令一览

#### 模拟语音命令（替代ASR）

| 命令 | 等效语音 |
|------|---------|
| `open1` | 打开一号柜门 |
| `open2` | 打开二号柜门 |
| `open3` | 打开三号柜门(管制) |
| `lock` | 操作完成锁门 |
| `weight` | 查询实时重量 |
| `stock` | 查询耗材余量 |
| `env` | 查询环境数值 |
| `reboot` | 重启语音助理 |

#### 模拟CH32回传

| 命令 | 说明 | 示例 |
|------|------|------|
| `auth OK <工号>` | 鉴权通过 | `auth OK 1001` |
| `auth FAIL <工号>` | 鉴权失败 | `auth FAIL 1002` |
| `rfid` | RFID异常(仅3号柜) | `rfid` |
| `warn` | 余量预警 | `warn` |
| `w <克数>` | 重量回传 | `w 1500` |
| `temp <温x10> <湿x10>` | 温湿度回传 | `temp 256 650` → 25.6℃ 65.0% |
| `remain <数量>` | 余量回传 | `remain 42` |
| `locate <耗材ID> <柜号>` | 位置回传 | `locate 1 3` |

#### 调试命令

| 命令 | 说明 |
|------|------|
| `help` | 显示帮助 |
| `heap` | 打印内存信息 |
| `state` | 查看当前状态和柜号 |
| `reset` | 手动复位到待机 |
| `tts <数字>` | 测试数字转中文 |
| `oled <模式>` | 切换OLED显示 (standby/listen/auth/alarm/info) |
| `dict <ID>` | 查耗材字典 |
| `user <ID>` | 查用户字典 |

### 7.3 完整测试流程示例

```
> open1                          ← 模拟"打开一号柜门"
[ASR] 模拟: 打开一号柜门
  → UART 发送 55 AA 01 01 00 BB
  → TTS 播报 "请刷权限卡"
  → OLED "一号柜 / 请刷权限卡"

> auth OK 1001                   ← 模拟CH32鉴权通过
[CH32] 模拟鉴权: user=1001 auth=OK
  → TTS 播报 "张三，权限确认请取药"
  → OLED "张三 / 权限确认"

> weight                         ← 模拟"查询实时重量"
[ASR] 模拟: 查询实时重量

> w 1500                         ← 模拟CH32重量回传
[CH32] 模拟重量回传: 1500 克
  → TTS 播报 "当前重量为一点五公斤"
  → OLED "重量 / 1500 g"

> open3                          ← 模拟"打开三号柜门"（管制）
> auth OK 1001                   ← 鉴权通过
> rfid                           ← 模拟RFID异常
[CH32] 模拟: RFID管制品异常
  → P0 最高优先级告警
  → 循环3次 "检测到物料异常"

> lock                           ← 模拟"操作完成锁门"
  → TTS "操作结束"
  → 全柜锁定 → 复位待机
```

---

## 八、CH32 下位机对接指南

### 8.1 CH32 需要实现的功能

1. **接收并解析 ESP32 下行帧**（帧头55AA + CMD + DATA + XOR + 帧尾BB）
2. **根据 CMD 执行动作**：
   - `0x01 + 柜号`: 控制电磁锁开柜，等待刷卡鉴权
   - `0x0F + 0xFF`: 关闭所有电磁锁
   - `0x02`: 读取称重传感器
   - `0x03`: 查询耗材RFID库存
   - `0x04`: 读取温湿度传感器
3. **回传结果帧**：按上述协议构造帧发回 ESP32

### 8.2 CH32 帧发送代码参考（C语言）

```c
// 发送一帧数据到 ESP32
void send_frame_to_esp32(uint8_t cmd, uint8_t *data, uint8_t data_len)
{
    uint8_t buf[64 + 5];
    uint8_t idx = 0;

    buf[idx++] = 0x55;          // 帧头
    buf[idx++] = 0xAA;
    buf[idx++] = cmd;           // 命令

    uint8_t xor_val = cmd;
    for (uint8_t i = 0; i < data_len; i++) {
        buf[idx++] = data[i];   // 载荷
        xor_val ^= data[i];
    }
    buf[idx++] = xor_val;       // XOR 校验
    buf[idx++] = 0xBB;          // 帧尾

    uart_send(buf, idx);        // 发送（替换为你的串口发送函数）
}

// 示例: 鉴权通过, 工号1001
void reply_auth_ok(uint16_t user_id)
{
    uint8_t data[3];
    data[0] = (user_id >> 8) & 0xFF;   // 高字节
    data[1] = user_id & 0xFF;          // 低字节
    data[2] = 0x01;                    // 1=通过
    send_frame_to_esp32(0x62, data, 3);
}

// 示例: 回传重量 1500g
void reply_weight(uint16_t grams)
{
    uint8_t data[2];
    data[0] = (grams >> 8) & 0xFF;
    data[1] = grams & 0xFF;
    send_frame_to_esp32(0xB1, data, 2);
}

// 示例: 回传温湿度 25.6℃, 65.0%
void reply_temp_humi(int16_t temp_x10, int16_t humi_x10)
{
    uint8_t data[4];
    data[0] = (temp_x10 >> 8) & 0xFF;
    data[1] = temp_x10 & 0xFF;
    data[2] = (humi_x10 >> 8) & 0xFF;
    data[3] = humi_x10 & 0xFF;
    send_frame_to_esp32(0xB2, data, 4);
}
```

### 8.3 CH32 帧接收解析参考

```c
#define WAIT_HEAD1  0
#define WAIT_HEAD2  1
#define RECV_DATA   2

static uint8_t state = WAIT_HEAD1;
static uint8_t buf[68];
static uint8_t buf_len = 0;

void on_byte_received(uint8_t byte)
{
    switch (state) {
    case WAIT_HEAD1:
        if (byte == 0x55) state = WAIT_HEAD2;
        break;
    case WAIT_HEAD2:
        if (byte == 0xAA) { state = RECV_DATA; buf_len = 0; }
        else state = WAIT_HEAD1;
        break;
    case RECV_DATA:
        if (byte == 0xBB) {
            // 帧接收完毕, buf[0]=CMD, buf[1..n-2]=DATA, buf[n-1]=XOR
            uint8_t xor_calc = 0;
            for (uint8_t i = 0; i < buf_len - 1; i++)
                xor_calc ^= buf[i];

            if (xor_calc == buf[buf_len - 1]) {
                // 校验通过
                uint8_t cmd = buf[0];
                uint8_t *data = &buf[1];
                uint8_t data_len = buf_len - 2;
                process_command(cmd, data, data_len);
            }
            state = WAIT_HEAD1;
        } else if (buf_len < sizeof(buf)) {
            buf[buf_len++] = byte;
        } else {
            state = WAIT_HEAD1;  // 溢出丢弃
        }
        break;
    }
}

void process_command(uint8_t cmd, uint8_t *data, uint8_t len)
{
    switch (cmd) {
    case 0x01:  // 开柜请求
        if (len >= 1) open_cabinet(data[0]);  // data[0]=柜号
        break;
    case 0x0F:  // 全部锁门
        lock_all_cabinets();
        break;
    case 0x02:  // 查询重量
        reply_weight(read_weight_sensor());
        break;
    case 0x03:  // 查询余量
        reply_remain(read_rfid_stock());
        break;
    case 0x04:  // 查询温湿度
        reply_temp_humi(read_temperature(), read_humidity());
        break;
    }
}
```

---

## 九、Flash 分区表

```
名称          类型    偏移        大小     用途
──────────────────────────────────────────────────
nvsfactory    NVS     自动        200K    工厂NVS
nvs           NVS     自动        840K    用户NVS
otadata       OTA     自动        8K      OTA元数据
phy_init      PHY     自动        4K      物理层校准
ota_0         APP     0x200000    6M      主固件
ota_1         APP     0x800000    6M      备份固件(OTA)
voice_data    FAT     0xE00000    6M      TTS语音库(mmap)
model         SPIFFS  0x1400000   4M      SR语音识别模型(mmap)
assets        SPIFFS  0x1800000   8M      框架资源
──────────────────────────────────────────────────
总计: 32MB
```

---

## 十、编译与烧录

### 10.1 首次编译

```bash
cd D:\esp111\xiaozhi-esp32-main
idf.py set-target esp32s3
idf.py build
```

### 10.2 首次烧录（或分区表变更后）

```bash
idf.py -p COMx erase-flash      # 擦除整个Flash
idf.py -p COMx flash             # 烧录全部(固件+分区表+模型+语音库)
```

### 10.3 日常开发烧录

```bash
idf.py -p COMx flash             # 只更新变化的部分
idf.py -p COMx monitor           # 查看串口日志
```

### 10.4 查看日志

```bash
idf.py -p COMx monitor
```

正常启动应看到：
```
MODEL_LOADER: Successfully load srmodels         ← SR模型加载成功
MedASR: AFE 初始化完成 (单麦降噪, 无唤醒词)      ← AFE就绪
MedASR: 使用 MultiNet 模型: mn6_cn               ← MultiNet6中文
15 active speech commands:                        ← 15条命令注册成功
MedASR: === ASR 初始化完成, 连续识别已启动 ===    ← ASR就绪
tts_parser: unicode:0x7cfb -> xi4                ← TTS正确解析"系"
MedTask: Med-Vortex 系统初始化完成               ← 系统就绪
```

---

## 十一、常见问题

### Q: 日志报 "Can not find model in partition table"
分区表中缺少名为 `model` 的分区。检查 `partitions/v2/32m_med_vortex.csv`。

### Q: 日志报 "i2s_channel_read: The channel is not enabled"
I2S 通道未启用。确认 `med_vortex_board.cc` 中桥接函数有调用 `ensure_input_enabled()`。

### Q: TTS 播报所有字都读成 "yiqian1"
voice_data 分区未烧录语音数据。执行 `idf.py erase-flash` 后重新 `idf.py flash`。

### Q: 内存不足警告 "内部SRAM不足200KB"
正常现象。MultiNet6 模型占用较多内存，系统仍可正常运行。关键关注 PSRAM 余量。

### Q: ASR 识别率低
- 确保麦克风正确接线且 L/R 引脚接 GND（左声道）
- 说命令时语速适中，距麦克风 20-50cm
- 环境噪声会影响识别，注意避开强噪声源
