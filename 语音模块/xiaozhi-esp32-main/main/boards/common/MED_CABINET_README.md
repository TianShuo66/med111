# 医疗柜语音集成使用说明

## 系统架构

```
[RFID读卡器] → CH32H417主控 → USART2 → ESP32-S3(小智) → 云端大模型
                    ↑                         ↓
               [HX711称重]           MCP工具: med.query_drug_location
                    ↑                         ↓
               [WS2812B LED]    ← USART2 ← ESP32-S3
```

## 工作流程

1. **平时待机**：ESP32-S3 小智处于 Idle 状态，不开启语音监听
2. **刷卡鉴权**：用户刷 RFID 卡，CH32H417 查表验证身份
3. **语音激活**：CH32H417 向 ESP32-S3 发送 `0x63 AUTH_GREET` 帧（含用户姓名）
4. **播报姓名**：ESP32-S3 收到帧后触发 `StartListening`，大模型以"XX，您好！请问需要什么药品？"响应
5. **询问药品**：用户说出药品名，大模型调用 `med.query_drug_location`
6. **位置回复**：MCP 工具通过 UART 发 `0x05 QUERY_DRUG` 给 CH32H417
7. **LED 指引**：CH32H417 查配置表，驱动对应格子的 LED 蓝色快闪（约 6 秒）
8. **语音播报**："纱布在第 1 排第 1 个"
9. **会话结束**：60 秒超时或用户说"好了"触发 `med.close_session`

---

## 集成步骤

### 1. 在你的板卡类里初始化 MedCabinetMcp

在你的具体板卡文件（例如 `boards/my-med-board/my_med_board.cc`）里：

```cpp
#include "med_cabinet_mcp.h"

class MyMedBoard : public WifiBoard {
private:
    MedCabinetMcp med_cabinet_mcp_;

public:
    MyMedBoard() {
        // ... 其他初始化 ...

        // 初始化医疗柜通信
        // 参数：UART 端口号, TX GPIO, RX GPIO
        // ESP32-S3 的 UART1 默认引脚可以重新映射，这里举例用 GPIO16/17
        // 对应 CH32H417 的 USART2 (PD5 TX / PD6 RX)
        med_cabinet_mcp_.Initialize(UART_NUM_1, 16, 17);
    }
};
```

### 2. UART 接线

```
ESP32-S3 GPIO16 (UART1 TX)  →  CH32H417 PD6 (USART2 RX)
ESP32-S3 GPIO17 (UART1 RX)  ←  CH32H417 PD5 (USART2 TX)
GND                          ←→  GND
```
> 注：CH32H417 的 USART2 在原代码中是 `PD5(TX)/PD6(RX)`，与小智 ESP32 直连即可。

### 3. 服务端 System Prompt 配置

在小智服务端的 system prompt 中加入以下说明，让大模型理解上下文：

```
你是医疗耗材柜的语音助手。
当用户刷卡进入后，你会收到激活信号并开始监听。
你的职责：
1. 询问用户需要哪种药品
2. 调用 med.query_drug_location 工具查询位置
3. 告知用户药品位置（大模型会收到"XX在第N排第M个"的工具返回值）
4. 用户说"好了"或"没了"时调用 med.close_session
可查询的药品：纱布、棉签、绷带、注射器、口罩、手套、导尿管、留置针
```

---

## CH32H417 配置说明

### 物品位置配置（main.c）

按照实际物理摆放修改 `s_item_cfg` 表：

```c
static const item_cfg_t s_item_cfg[ITEM_CH_NUM] = {
    {5,   "纱布",   1, 1},   /* ch0：第1排第1个 */
    {10,  "棉签",   1, 2},   /* ch1：第1排第2个 */
    {50,  "绷带",   1, 3},   /* ch2：第1排第3个 */
    {20,  "注射器", 1, 4},   /* ch3：第1排第4个 */
    {5,   "口罩",   2, 1},   /* ch4：第2排第1个 */
    {10,  "手套",   2, 2},   /* ch5：第2排第2个 */
    {100, "导尿管", 2, 3},   /* ch6：第2排第3个 */
    {50,  "留置针", 2, 4},   /* ch7：第2排第4个 */
};
```

### 授权卡表配置（main.c）

填入实际卡号（用 RFID 读卡器读取后填入 `card_id` 字段）：

```c
static const auth_card_t s_auth_cards[] = {
    {{0xAB, 0xCD, 0xEF, 0x01}, 1001, "张伟", 2},  /* auth_level 2=管制药品 */
    {{0x12, 0x34, 0x56, 0x78}, 1002, "李芳", 2},
    {{0xC1, 0x14, 0xAE, 0x0A}, 1003, "王磊", 1},  /* auth_level 1=普通 */
    {{0x00, 0x00, 0x00, 0x00}, 1004, "刘洋", 1},
};
```

---

## 新增协议说明

### CH32H417 → ESP32-S3

| 命令 | 字节 | 数据格式 | 说明 |
|------|------|---------|------|
| AUTH_GREET | 0x63 | [uid_h][uid_l][name_len][name...] | 刷卡成功，含用户姓名 |
| DRUG_LOC   | 0x64 | [ch][row][col][name_len][name...] | 药品位置回复 |
| SESSION_END| 0x65 | 无 | 会话结束（超时/锁定） |

### ESP32-S3 → CH32H417

| 命令 | 字节 | 数据格式 | 说明 |
|------|------|---------|------|
| QUERY_DRUG     | 0x05 | [name_len][name...] | 查询药品位置 |
| SESSION_CLOSE  | 0x06 | 无 | 主动结束会话 |

---

## 操作日志

CH32H417 内部维护一个 64 条的循环内存日志，每次事件自动记录：

| action 值 | 含义 |
|-----------|------|
| 1 | 刷卡进入（鉴权成功） |
| 2 | 查询药品位置 |
| 3 | 拣选完成（称重变化触发） |
| 4 | 鉴权失败 |

日志通过串口 printf 实时输出，格式：
```
[LOG] t=12345ms uid=1003 name=王磊 drug=纱布 act=2 ch=0
```
日志也随 `net_push_data` 中的 JSON 上报到联网模块（预留扩展）。

---

## LED 状态说明

| 模式 | 颜色 | 含义 |
|------|------|------|
| LED_GREEN_DIM  | 绿色常亮  | 库存正常 |
| LED_RED_BREATH | 红色呼吸  | 库存低（< 100g 触发） |
| LED_BLUE_PICK  | 蓝色常亮  | 拣选中（由屏幕/Web触发） |
| LED_BLUE_GUIDE | 蓝色快闪  | 语音询问后 6 秒指引 |
