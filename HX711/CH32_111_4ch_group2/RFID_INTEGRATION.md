# RFID R2000 读写器移植说明

## 硬件连接

### RFID 读写器 → CH32V307

| RFID 模块 | CH32V307 | 说明 |
|-----------|----------|------|
| VCC | 5V | 电源（5V） |
| GND | GND | 地 |
| TXD | PA3 (USART2 RX) | 数据发送（读写器→单片机） |
| RXD | PA2 (USART2 TX) | 数据接收（单片机→读写器） |

**注意**:
- RFID 读写器工作在 **自动读卡模式**，读到卡后自动发送 12 字节数据包
- 波特率: **9600 bps**
- 数据格式: 8N1（8数据位，无校验，1停止位）

## 协议格式

### 数据包结构（12字节）

```
字节索引  | 0    | 1    | 2    | 3    | 4      | 5-6  | 7-10      | 11
内容      | 0x04 | 0x0C | 0x02 | 0x30 | Status | 保留 | 卡号(4字节) | 校验和
说明      | 帧头 | 长度 | 命令 | 参数 | 状态   | --   | Card ID   | XOR取反
```

### 示例数据包

```
04 0C 02 30 00 04 00 5E 64 51 6D C7
|帧头 | |命令| |状态| |保留| |卡号(4字节)| |校验|

卡号: 0x5E 0x64 0x51 0x6D
```

### 校验和计算

```c
checksum = 0;
for(i = 0; i < 11; i++)
{
    checksum ^= data[i];
}
checksum = ~checksum;  // 取反
```

## 文件说明

### 新增文件

1. **[rfid_r2000.h](app/rfid_r2000.h)** - RFID 模块头文件
   - 数据结构定义
   - API 函数声明
   - 配置参数

2. **[rfid_r2000.c](app/rfid_r2000.c)** - RFID 模块实现
   - USART2 初始化
   - 数据包解析
   - 校验和验证
   - 回调机制

### 修改文件

1. **[ch32v30x_it.c](User/ch32v30x_it.c:105)** - 添加 USART2 中断处理
2. **[app.c](app/app.c:311)** - 集成 RFID 模块和鉴权逻辑

## 使用方法

### 1. 配置授权卡号

在 [app.c](app/app.c:23) 中修改授权卡号列表：

```c
static const authorized_card_t authorized_cards[] = {
    /* 卡号(4字节)          用户ID  用户名 */
    {{0x5E, 0x64, 0x51, 0x6D}, 1001, "张三"},
    {{0xAA, 0xBB, 0xCC, 0xDD}, 1002, "李四"},  // 替换为实际卡号
    {{0x11, 0x22, 0x33, 0x44}, 1003, "王五"},  // 替换为实际卡号
    /* 添加更多授权卡号... */
};
```

### 2. 获取卡号

**方法1**: 查看串口输出

刷卡后，串口会输出：

```
[RFID] Card detected: 5E 64 51 6D
```

**方法2**: 使用轮询方式

```c
uint8_t card_id[4];
if(RFID_ReadCardId(card_id))
{
    printf("Card: %02X %02X %02X %02X\n",
           card_id[0], card_id[1], card_id[2], card_id[3]);
}
```

**方法3**: 使用回调方式（已实现）

```c
void my_card_callback(const uint8_t *card_id)
{
    printf("Card detected: %02X %02X %02X %02X\n",
           card_id[0], card_id[1], card_id[2], card_id[3]);
}

RFID_RegisterCallback(my_card_callback);
```

### 3. 鉴权流程

```
1. 用户刷卡
   ↓
2. RFID 读写器自动读取卡号
   ↓
3. 读写器通过 USART2 发送 12 字节数据包
   ↓
4. CH32V307 接收并解析数据包
   ↓
5. 提取 4 字节卡号
   ↓
6. 在授权列表中查找
   ↓
7. 发送鉴权结果到 ESP32
   - 通过: 0x62 [user_id_h] [user_id_l] 0x01
   - 失败: 0x62 0xFF 0xFF 0x00
```

## API 参考

### 初始化

```c
void RFID_Init(void);
```

初始化 RFID 模块（USART2，PA2/PA3，9600bps）

### 注册回调

```c
void RFID_RegisterCallback(rfid_card_callback_t callback);
```

注册卡号读取回调函数，刷卡后自动调用。

### 读取卡号

```c
bool RFID_ReadCardId(uint8_t *card_id);
```

轮询方式读取卡号，返回 true 表示有新卡号。

### 检查新卡

```c
bool RFID_HasNewCard(void);
```

检查是否有新卡号（不清除标志）。

### 获取最新卡号

```c
bool RFID_GetLastCardId(uint8_t *card_id);
```

获取最新的卡号（不清除标志）。

### 清除标志

```c
void RFID_ClearNewCardFlag(void);
```

手动清除新卡标志。

### 统计信息

```c
void RFID_GetStats(uint32_t *total_cards, uint32_t *error_count);
```

获取总读卡次数和错误次数。

## 调试输出

### 正常读卡

```
[RFID] Initialized on USART2 (PA2/PA3, 9600bps)
[RFID] Card detected: 5E 64 51 6D
[app] RFID card detected: 5E 64 51 6D
[app] 鉴权通过: 张三 (ID=1001)
[ESP32] 发送鉴权结果: 55 AA 62 03 E9 01 A9 BB
```

### 未授权卡

```
[RFID] Card detected: AA BB CC DD
[app] RFID card detected: AA BB CC DD
[app] 鉴权失败: 未授权卡号
[ESP32] 发送鉴权结果: 55 AA 62 FF FF 00 9C BB
```

### 校验错误

```
[RFID] Invalid packet
```

## 测试步骤

### 1. 硬件连接

- 连接 RFID 读写器到 CH32V307 的 PA2/PA3
- 连接 5V 电源和 GND

### 2. 编译烧录

- 编译项目
- 烧录到 CH32V307

### 3. 打开串口监视器

- 波特率: 115200
- 端口: USART1（调试口）

### 4. 刷卡测试

- 将 IC 卡靠近 RFID 读写器
- 观察串口输出的卡号
- 记录卡号并添加到授权列表

### 5. 验证鉴权

- 修改 `authorized_cards` 数组
- 重新编译烧录
- 刷授权卡，应该看到"鉴权通过"
- 刷未授权卡，应该看到"鉴权失败"

## 注意事项

1. **电源**: RFID 读写器需要 5V 电源，确保供电充足
2. **波特率**: RFID 模块固定 9600bps，不要修改
3. **卡号格式**: 卡号是 4 字节十六进制，注意字节序
4. **中断优先级**: USART2 中断已自动配置，无需手动设置
5. **并发处理**: RFID 和 ESP32 协议独立运行，互不干扰
6. **读卡距离**: 一般 3-5cm，根据读写器型号不同

## 常见问题

### Q1: 刷卡无反应？

A: 检查：
- 硬件连接是否正确（TX-RX 交叉）
- 电源是否充足（5V）
- 波特率是否为 9600
- USART2 中断是否启用

### Q2: 卡号显示错误？

A: 检查：
- 校验和是否通过
- 数据包长度是否为 12 字节
- 帧头是否为 `04 0C 02 30`

### Q3: 如何添加更多授权卡？

A: 在 `authorized_cards` 数组中添加：

```c
{{0xXX, 0xXX, 0xXX, 0xXX}, user_id, "姓名"},
```

### Q4: 如何修改读卡模式？

A: 当前使用自动读卡模式，读写器自动发送数据。如需其他模式，需要向读写器发送配置命令（参考 R2000 手册）。

## 引脚总结

| 功能 | 引脚 | 说明 |
|------|------|------|
| RFID TX | PA3 (USART2 RX) | RFID → CH32 |
| RFID RX | PA2 (USART2 TX) | CH32 → RFID |
| ESP32 TX | PB11 (USART3 RX) | ESP32 → CH32 |
| ESP32 RX | PB10 (USART3 TX) | CH32 → ESP32 |
| 调试口 TX | PA9 (USART1 TX) | CH32 → PC |
| 调试口 RX | PA10 (USART1 RX) | PC → CH32 |

## 完整示例

```c
/* 在 app.c 中 */

// 1. 定义授权卡号
static const authorized_card_t authorized_cards[] = {
    {{0x5E, 0x64, 0x51, 0x6D}, 1001, "张三"},
    {{0x12, 0x34, 0x56, 0x78}, 1002, "李四"},
};

// 2. 实现回调函数
static void rfid_card_callback(const uint8_t *card_id)
{
    uint16_t user_id;
    const char *name;

    if(check_card_authorization(card_id, &user_id, &name))
    {
        printf("鉴权通过: %s\n", name);
        esp32_protocol_send_auth_result(user_id, 1);
    }
    else
    {
        printf("鉴权失败\n");
        esp32_protocol_send_auth_result(0xFFFF, 0);
    }
}

// 3. 初始化
void app_init(void)
{
    RFID_Init();
    RFID_RegisterCallback(rfid_card_callback);
    // ...
}
```

---

**版本**: v1.0
**日期**: 2025-05-06
**作者**: CH32V307 开发团队
