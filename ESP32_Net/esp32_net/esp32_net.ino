/*
 * esp32_net.ino — ESP32-S3 MQTT 联网固件
 *
 * 【硬件接线】
 *   ESP32-S3 GPIO17 (RX2) ← CH32H417 PC10 (TX)
 *   ESP32-S3 GPIO16 (TX2) → CH32H417 PC11 (RX)
 *   波特率: 115200
 *
 * 【MQTT Broker】
 *   Host   : s3b8bf11.ala.cn-shenzhen.emqxsl.cn
 *   Port   : 8883 (MQTT over TLS)
 *   User   : divice001
 *   Pass   : 12345678
 *   CID    : esp32s3_net_001
 *
 * 【Topics】
 *   发布 (retained) : med/cabinet/data
 *   订阅 (命令)     : med/cabinet/cmd
 *
 * 【WiFi 配置】修改下方 WIFI_SSID / WIFI_PASS
 *
 * 【TLS 说明】
 *   当前使用 setInsecure() 跳过证书验证（适合调试）。
 *   生产环境请改为：
 *     espClient.setCACert(ca_cert);  // 填入 EMQX 服务器 CA 证书 PEM
 *
 * 【依赖库】
 *   PubSubClient  >= 2.8
 *   ArduinoJson   >= 6.x
 */

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>

// ============================================================
// 用户配置区 — 按需修改
// ============================================================
#define WIFI_SSID       "VIVOx5Play"
#define WIFI_PASS       "66669999"

#define MQTT_HOST       "s3b8bf11.ala.cn-shenzhen.emqxsl.cn"
#define MQTT_PORT       8883
#define MQTT_USER       "divice001"
#define MQTT_PASS       "12345678"
#define MQTT_CLIENT_ID  "esp32s3_net_001"

#define TOPIC_PUB       "med/cabinet/data"
#define TOPIC_SUB       "med/cabinet/cmd"

// UART2 引脚
#define CH32_RX_PIN     17
#define CH32_TX_PIN     16
#define CH32_BAUD       115200

// MQTT 重连最小间隔（ms）
#define MQTT_RECONNECT_INTERVAL  5000

// ============================================================
// 环形缓冲 — 接收 CH32 UART 行数据
// ============================================================
#define RX_BUF_SIZE  512

static char  rxBuf[RX_BUF_SIZE];
static int   rxHead = 0;
static int   rxTail = 0;

static inline void rbWrite(char c) {
  int next = (rxHead + 1) % RX_BUF_SIZE;
  if (next != rxTail) { rxBuf[rxHead] = c; rxHead = next; }
}

static inline bool rbRead(char &c) {
  if (rxHead == rxTail) return false;
  c = rxBuf[rxTail];
  rxTail = (rxTail + 1) % RX_BUF_SIZE;
  return true;
}

// ============================================================
// 行解析缓冲 — 从环形缓冲提取一行（\n 结尾）
// ============================================================
#define LINE_BUF_SIZE  256
static char  lineBuf[LINE_BUF_SIZE];
static int   linePos = 0;

// 返回 true 表示收到完整一行（lineBuf 已以 '\0' 结尾）
static bool readLine() {
  char c;
  while (rbRead(c)) {
    if (c == '\r') continue;
    if (c == '\n') {
      lineBuf[linePos] = '\0';
      linePos = 0;
      return true;
    }
    if (linePos < LINE_BUF_SIZE - 1) lineBuf[linePos++] = c;
  }
  return false;
}

// ============================================================
// WiFi / MQTT 对象
// ============================================================
WiFiClientSecure espClient;
PubSubClient     mqttClient(espClient);

static unsigned long lastReconnectAttempt = 0;

// ============================================================
// MQTT 回调 — 收到命令原文转发给 CH32
// ============================================================
void mqttCallback(char *topic, byte *payload, unsigned int len) {
  Serial2.write(payload, len);
  // 补一个换行，方便 CH32 识别帧边界
  Serial2.write('\n');
}

// ============================================================
// WiFi 连接（阻塞，仅在 setup 调用一次）
// ============================================================
void connectWiFi() {
  Serial.printf("[WiFi] 连接 %s ...\n", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print('.');
  }
  Serial.printf("\n[WiFi] 已连接，IP: %s\n", WiFi.localIP().toString().c_str());
}

// ============================================================
// MQTT 非阻塞重连
// ============================================================
bool mqttReconnect() {
  unsigned long now = millis();
  if (now - lastReconnectAttempt < MQTT_RECONNECT_INTERVAL) return false;
  lastReconnectAttempt = now;

  Serial.printf("[MQTT] 尝试连接 %s:%d ...\n", MQTT_HOST, MQTT_PORT);
  if (mqttClient.connect(MQTT_CLIENT_ID, MQTT_USER, MQTT_PASS)) {
    Serial.println("[MQTT] 已连接");
    mqttClient.subscribe(TOPIC_SUB);
    Serial.printf("[MQTT] 已订阅 %s\n", TOPIC_SUB);
    return true;
  }
  Serial.printf("[MQTT] 连接失败，rc=%d，%lums 后重试\n",
                mqttClient.state(), (unsigned long)MQTT_RECONNECT_INTERVAL);
  return false;
}

// ============================================================
// 处理一行数据，发布到 MQTT
// ============================================================
void handleLine(const char *line) {
  // LOG: 前缀 → 发布到操作日志 topic
  if (strncmp(line, "LOG:", 4) == 0) {
    const char *payload = line + 4;
    bool ok = mqttClient.publish("med/cabinet/log", payload, false);
    Serial.printf("[LOG] %s | %s\n", ok ? "OK" : "FAIL", payload);
    return;
  }

  // 普通 JSON 数据 → 发布到遥测 topic
  StaticJsonDocument<256> doc;
  DeserializationError err = deserializeJson(doc, line);
  if (err) {
    Serial.printf("[JSON] 解析失败: %s | 原文: %s\n", err.c_str(), line);
    return;
  }

  bool ok = mqttClient.publish(TOPIC_PUB, line, true);
  if (ok) {
    Serial.printf("[PUB] OK | %s\n", line);
  } else {
    Serial.printf("[PUB] FAIL | %s\n", line);
  }
}

// ============================================================
// setup
// ============================================================
void setup() {
  Serial.begin(115200);   // 调试串口
  Serial2.begin(CH32_BAUD, SERIAL_8N1, CH32_RX_PIN, CH32_TX_PIN);

  connectWiFi();

  // TLS：跳过证书验证（调试用）
  // 生产环境改为：espClient.setCACert(ca_cert);
  espClient.setInsecure();

  mqttClient.setServer(MQTT_HOST, MQTT_PORT);
  mqttClient.setCallback(mqttCallback);
  mqttClient.setKeepAlive(30);
  mqttClient.setBufferSize(512);  // 保证 payload 足够大

  mqttReconnect();
}

// ============================================================
// loop
// ============================================================
void loop() {
  // 1. 维持 MQTT 连接
  if (!mqttClient.connected()) {
    mqttReconnect();
  } else {
    mqttClient.loop();
  }

  // 2. 把 Serial2 收到的字节写入环形缓冲
  while (Serial2.available()) {
    rbWrite((char)Serial2.read());
  }

  // 3. 从环形缓冲提取完整行并发布
  if (mqttClient.connected()) {
    if (readLine()) {
      if (lineBuf[0] != '\0') {   // 忽略空行
        handleLine(lineBuf);
      }
    }
  }
}
