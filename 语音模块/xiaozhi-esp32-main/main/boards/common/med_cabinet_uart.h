#ifndef MED_CABINET_UART_H
#define MED_CABINET_UART_H

/*
 * med_cabinet_uart.h
 * 医疗柜 UART 通信层
 *
 * ESP32-S3 ↔ CH32H417 协议（55 AA CMD DATA... XOR BB）
 *
 * CH32 → ESP32 命令：
 *   0x62 AUTH_RESULT   [uid_h][uid_l][ok]
 *   0x63 AUTH_GREET    [uid_h][uid_l][name_len][name...]  刷卡成功，播报姓名
 *   0x64 DRUG_LOC      [ch][row][col][name_len][name...]  药品位置回复
 *   0x65 SESSION_END   无数据，会话结束
 *   0xB1 WEIGHT_REPLY  [w_h][w_l]
 *   0xB2 ENV_REPLY     [t_h][t_l][h_h][h_l]
 *   0xB4 REMAIN_REPLY  [r_h][r_l]
 *
 * ESP32 → CH32 命令：
 *   0x01 OPEN_CABINET  [cabinet_no]
 *   0x02 QUERY_WEIGHT
 *   0x03 QUERY_REMAIN
 *   0x04 QUERY_ENV
 *   0x05 QUERY_DRUG    [name_len][name...]   查询药品位置
 *   0x06 SESSION_CLOSE 关闭当前会话
 *   0x0F LOCK_ALL
 */

#include <stdint.h>
#include <functional>
#include <string>
#include <driver/uart.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

/* ---- 命令字节定义 ---- */
#define MED_CMD_OPEN_CABINET    0x01
#define MED_CMD_QUERY_WEIGHT    0x02
#define MED_CMD_QUERY_REMAIN    0x03
#define MED_CMD_QUERY_ENV       0x04
#define MED_CMD_QUERY_DRUG      0x05
#define MED_CMD_SESSION_CLOSE   0x06
#define MED_CMD_LOCK_ALL        0x0F

#define MED_CMD_AUTH_RESULT     0x62
#define MED_CMD_AUTH_GREET      0x63
#define MED_CMD_DRUG_LOC        0x64
#define MED_CMD_SESSION_END     0x65
#define MED_CMD_WEIGHT_REPLY    0xB1
#define MED_CMD_ENV_REPLY       0xB2
#define MED_CMD_REMAIN_REPLY    0xB4

#define MED_FRAME_HEADER_0      0x55
#define MED_FRAME_HEADER_1      0xAA
#define MED_FRAME_TAIL          0xBB
#define MED_FRAME_MAX_PAYLOAD   64

/* ---- 解析出来的帧事件结构 ---- */
struct MedDrugLocEvent {
    uint8_t     ch;         /* 通道号，0xFF 表示未找到 */
    uint8_t     row;        /* 排号（从1开始） */
    uint8_t     col;        /* 列号（从1开始） */
    std::string name;       /* 药品名称 */
};

struct MedAuthGreetEvent {
    uint16_t    user_id;
    std::string user_name;  /* 已鉴权的用户姓名 */
};

/* ---- 事件回调类型 ---- */
using MedAuthGreetCallback  = std::function<void(const MedAuthGreetEvent&)>;
using MedDrugLocCallback    = std::function<void(const MedDrugLocEvent&)>;
using MedSessionEndCallback = std::function<void()>;

/**
 * MedCabinetUart
 * 单例，管理与 CH32H417 之间的 UART 帧收发。
 *
 * 用法：
 *   MedCabinetUart::GetInstance().Initialize(UART_NUM_1, TX_PIN, RX_PIN);
 *   MedCabinetUart::GetInstance().SetAuthGreetCallback([](const MedAuthGreetEvent& e){...});
 *   MedCabinetUart::GetInstance().SendQueryDrug("纱布");
 */
class MedCabinetUart {
public:
    static MedCabinetUart& GetInstance() {
        static MedCabinetUart instance;
        return instance;
    }

    /**
     * 初始化 UART，启动接收任务
     * @param port     ESP-IDF uart_port_t（UART_NUM_1 / UART_NUM_2）
     * @param tx_pin   GPIO TX
     * @param rx_pin   GPIO RX
     * @param baud     波特率，默认 115200
     */
    void Initialize(uart_port_t port, int tx_pin, int rx_pin, int baud = 115200);

    /* ---- 注册回调 ---- */
    void SetAuthGreetCallback(MedAuthGreetCallback cb)   { cb_auth_greet_   = cb; }
    void SetDrugLocCallback(MedDrugLocCallback cb)       { cb_drug_loc_      = cb; }
    void SetSessionEndCallback(MedSessionEndCallback cb) { cb_session_end_   = cb; }

    /* ---- 发送命令 ---- */
    void SendQueryDrug(const std::string& drug_name);
    void SendSessionClose();
    void SendOpenCabinet(uint8_t cabinet_no);
    void SendQueryWeight();
    void SendQueryRemain();
    void SendQueryEnv();
    void SendLockAll();

    /* 是否当前处于鉴权会话中（刷卡成功→会话结束） */
    bool IsSessionActive() const { return session_active_; }
    const std::string& CurrentUserName() const { return current_user_name_; }
    uint16_t CurrentUserId() const { return current_user_id_; }

private:
    MedCabinetUart() = default;
    ~MedCabinetUart() = default;
    MedCabinetUart(const MedCabinetUart&) = delete;

    void SendFrame(uint8_t cmd, const uint8_t* data, uint8_t len);
    static void RxTask(void* arg);
    void ProcessByte(uint8_t b);
    void HandleFrame(uint8_t cmd, const uint8_t* data, uint8_t len);

    /* UART */
    uart_port_t port_     = UART_NUM_1;
    TaskHandle_t rx_task_ = nullptr;

    /* 接收状态机 */
    enum RxState { RX_H0, RX_H1, RX_CMD, RX_DATA };
    RxState   rx_state_  = RX_H0;
    uint8_t   rx_cmd_    = 0;
    uint8_t   rx_buf_[MED_FRAME_MAX_PAYLOAD + 2]; /* data + xor + tail */
    uint8_t   rx_len_    = 0;

    /* 会话状态 */
    bool        session_active_    = false;
    uint16_t    current_user_id_   = 0;
    std::string current_user_name_;

    /* 回调 */
    MedAuthGreetCallback  cb_auth_greet_;
    MedDrugLocCallback    cb_drug_loc_;
    MedSessionEndCallback cb_session_end_;
};

#endif // MED_CABINET_UART_H
