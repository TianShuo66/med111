#ifndef MED_CABINET_MCP_H
#define MED_CABINET_MCP_H

/*
 * med_cabinet_mcp.h
 * 医疗柜 MCP 工具集成
 *
 * 功能：
 *  1. 平时处于待机状态，不开启语音监听
 *  2. CH32H417 检测到 RFID 刷卡成功后，通过 UART 发送 AUTH_GREET 帧
 *  3. 收到 AUTH_GREET 后：
 *     a) 语音模块播报"XX，您好！请问需要什么药品？"
 *     b) 激活语音监听（调用 Application::StartListening）
 *  4. 大模型识别到药品查询意图，调用 MCP 工具 med.query_drug_location
 *  5. 工具通过 UART 发送 QUERY_DRUG 给 CH32H417
 *  6. CH32H417 回复 DRUG_LOC（位置+药品名），同时驱动对应 LED 快闪
 *  7. 语音模块播报"XX 在第 N 排第 M 个"
 *  8. 会话结束（60 秒超时或用户明确关闭）
 */

#include "mcp_server.h"
#include "med_cabinet_uart.h"

class MedCabinetMcp {
public:
    /**
     * 初始化：
     *   - 调用 MedCabinetUart::Initialize
     *   - 注册 AUTH_GREET / DRUG_LOC / SESSION_END 回调
     *   - 向 McpServer 注册工具
     *
     * @param uart_port  ESP-IDF uart_port_t
     * @param tx_pin     GPIO TX（连接 CH32H417 RX）
     * @param rx_pin     GPIO RX（连接 CH32H417 TX）
     */
    void Initialize(uart_port_t uart_port, int tx_pin, int rx_pin);

private:
    /* 注册 MCP 工具到 McpServer */
    void RegisterTools();

    /* UART 事件回调 */
    void OnAuthGreet(const MedAuthGreetEvent& ev);
    void OnDrugLoc(const MedDrugLocEvent& ev);
    void OnSessionEnd();

    /* 最近一次 DRUG_LOC 回复（供 MCP 工具返回给大模型） */
    std::string pending_drug_reply_;
    bool        drug_reply_ready_ = false;

    /* 简单的 FreeRTOS 同步：等待 DRUG_LOC 回复 */
    SemaphoreHandle_t drug_sem_ = nullptr;
};

#endif // MED_CABINET_MCP_H
