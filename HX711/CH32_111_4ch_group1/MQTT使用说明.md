# MQTT应用层集成说明

## 📁 文件结构

### 新增文件
```
111/app/
├── app_mqtt.h          # MQTT应用层头文件（新增）
├── app_mqtt.c          # MQTT应用层实现（新增）
├── app_tasks.h         # 任务声明（已修改）
├── app_tasks.c         # 任务实现（已修改）
├── app_scheduler.c     # 任务调度器（已修改）
├── app.c              # 应用初始化（已修改）
└── app.h              # 应用头文件（未修改）

111/User/
└── main.c             # 主程序（已修改）
```

---

## 🔧 配置参数

### 网络配置（app_mqtt.c）

```c
/* 单片机IP配置 */
#define DEVICE_IP_0             192
#define DEVICE_IP_1             168
#define DEVICE_IP_2             1
#define DEVICE_IP_3             100

/* 网关配置 */
#define GATEWAY_IP_0            192
#define GATEWAY_IP_1            168
#define GATEWAY_IP_2            1
#define GATEWAY_IP_3            1

/* 子网掩码 */
#define SUBNET_MASK_0           255
#define SUBNET_MASK_1           255
#define SUBNET_MASK_2           255
#define SUBNET_MASK_3           0
```

### MQTT服务器配置（app_mqtt.h）

```c
/* MQTT服务器IP */
#define MQTT_SERVER_IP_0        192
#define MQTT_SERVER_IP_1        168
#define MQTT_SERVER_IP_2        1
#define MQTT_SERVER_IP_3        1

/* MQTT端口 */
#define MQTT_SERVER_PORT        1883
#define MQTT_CLIENT_PORT        4200

/* MQTT认证（留空表示匿名） */
#define MQTT_USERNAME           ""
#define MQTT_PASSWORD           ""
#define MQTT_CLIENT_ID          "ch32v307_mcu"

/* MQTT主题 */
#define MQTT_SUB_TOPIC          "topic/1"
#define MQTT_PUB_TOPIC          "topic/1"
#define MQTT_QOS                0
```

---

## 📊 任务调度配置

### 调度器任务列表（app_scheduler.c）

```c
static app_task_t scheduler_task[] =
{
    {app_task_mqtt_process, 1, 0},      /* MQTT网络处理，1ms周期 */
    {app_task_heartbeat, 10, 0},        /* 心跳任务，10ms周期 */
    {app_task_telemetry, 5000, 0},      /* 遥测任务，5秒周期 */
};
```

**说明：**
- `app_task_mqtt_process`: 每1ms执行一次，处理MQTT网络收发
- `app_task_heartbeat`: 每10ms执行一次，预留给LED、按键等
- `app_task_telemetry`: 每5秒执行一次，发送遥测数据

---

## 🚀 API接口

### 初始化
```c
void app_mqtt_init(void);           // 初始化MQTT（自动在app_init中调用）
void app_mqtt_deinit(void);         // 反初始化MQTT
```

### 状态查询
```c
mqtt_state_t app_mqtt_get_state(void);    // 获取MQTT状态
uint8_t app_mqtt_is_connected(void);      // 检查是否已连接
```

### 发布消息
```c
void app_mqtt_publish(const char *topic, const char *payload);
void app_mqtt_publish_qos(const char *topic, const char *payload, int qos);
```

**使用示例：**
```c
if(app_mqtt_is_connected())
{
    app_mqtt_publish("sensor/temp", "25.5");
}
```

### 订阅主题
```c
void app_mqtt_subscribe(const char *topic, int qos);
void app_mqtt_unsubscribe(const char *topic);
```

### 消息回调
```c
typedef void (*mqtt_msg_callback_t)(const char *topic, const uint8_t *payload, uint32_t len);
void app_mqtt_register_callback(mqtt_msg_callback_t callback);
```

**回调函数示例（app.c）：**
```c
static void mqtt_message_callback(const char *topic, const uint8_t *payload, uint32_t len)
{
    printf("[app] MQTT message received:\r\n");
    printf("  Topic: %s\r\n", topic);
    printf("  Payload: ");
    for(uint32_t i = 0; i < len; i++)
    {
        printf("%c", payload[i]);
    }
    printf("\r\n");
}
```

---

## 🎯 使用流程

### 1. 编译工程
确保工程包含以下库文件：
- WCHNET网络库
- MQTT Packet库（来自原MQTT例程）

### 2. 配置网络参数
修改 `app_mqtt.c` 和 `app_mqtt.h` 中的IP地址配置

### 3. 烧录程序
使用WCH开发工具烧录到CH32V307

### 4. 查看UART输出
波特率：115200

**预期输出：**
```
=================================
  CH32V307 MQTT Application
=================================
SystemClk: 96000000 Hz
ChipID: 30700568

[mqtt] Initializing...
[mqtt] MAC: 54:14:a7:9d:3b:3d
[mqtt] Network init success
[mqtt] IP: 192.168.1.100
[mqtt] Connecting to 192.168.1.1:1883
[mqtt] Init done
[app] Application initialized
[main] Entering main loop

[mqtt] TCP connected
[mqtt] CONNECT sent
[mqtt] CONNACK received
[mqtt] Subscribing to 'topic/1'
[mqtt] SUBACK received
[app] tick=5000 ms
[mqtt] Published to 'topic/1': tick=5000
```

---

## 🌐 Web控制面板测试

### 1. 启动Mosquitto
```cmd
mosquitto -v
```

### 2. 启动Node.js Web服务器
```cmd
cd D:\mqtt-web-project
node server.js
```

### 3. 打开浏览器
访问：`http://192.168.1.1:3000` 或 `http://localhost:3000`

### 4. 测试通信
- **Web → 单片机**：在Web页面输入消息，点击发送
- **单片机 → Web**：每5秒自动发送遥测数据到Web页面

---

## 🔧 自定义扩展

### 修改遥测周期
编辑 `app_scheduler.c`:
```c
{app_task_telemetry, 5000, 0},  // 修改5000为其他值（单位：毫秒）
```

### 修改遥测内容
编辑 `app_tasks.c` 的 `app_task_telemetry()` 函数

### 添加新的MQTT主题
```c
// 在任何地方调用
app_mqtt_publish("custom/topic", "your message");
```

### 添加传感器数据发送
```c
void app_task_telemetry(void)
{
    if(app_mqtt_is_connected())
    {
        char msg[128];
        float temperature = read_sensor();  // 你的传感器读取函数
        snprintf(msg, sizeof(msg), "{\"temp\":%.2f}", temperature);
        app_mqtt_publish("sensor/data", msg);
    }
}
```

---

## ⚠️ 注意事项

1. **确保网络连通**：单片机和电脑必须在同一网段
2. **Mosquitto必须运行**：否则MQTT连接失败
3. **不要阻塞调度器**：任务函数内不要使用长延时
4. **缓冲区大小**：默认1024字节，如需更大消息，修改 `MQTT_RECV_BUF_SIZE`
5. **MQTT库依赖**：确保工程包含MQTT Packet相关源文件

---

## 📝 故障排查

| 现象 | 原因 | 解决方案 |
|------|------|--------|
| TCP Timeout | 网络不通或服务器IP错误 | 检查IP配置，ping测试 |
| CONNACK不出现 | Mosquitto未启动 | 启动Mosquitto |
| 编译错误 | 缺少MQTT库文件 | 复制原MQTT例程的库文件 |
| 无法发送消息 | MQTT未连接 | 检查UART输出状态 |

---

## 📚 相关文件

- **MQTT原例程**：`D:\陈怡豪\嵌赛\CH32V307EVT\EVT\EXAM\ETH\MQTT`
- **Web工程**：`D:\mqtt-web-project`
- **本工程**：`D:\陈怡豪\嵌赛\domo1\111`

---

**作者**：Claude Code
**日期**：2025-04-15
**版本**：v1.0
