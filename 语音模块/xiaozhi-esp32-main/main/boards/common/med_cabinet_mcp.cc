/*
 * med_cabinet_mcp.cc
 * 医疗柜 MCP 工具集成实现
 */
#include "med_cabinet_mcp.h"
#include "application.h"
#include <esp_log.h>
#include <freertos/semphr.h>
#include <string>

static const char* TAG = "MedCabMcp";

/* DRUG_LOC 回复等待超时（毫秒） */
#define DRUG_LOC_TIMEOUT_MS  3000

void MedCabinetMcp::Initialize(uart_port_t uart_port, int tx_pin, int rx_pin)
{
    drug_sem_ = xSemaphoreCreateBinary();

    auto& uart = MedCabinetUart::GetInstance();
    uart.Initialize(uart_port, tx_pin, rx_pin);

    uart.SetAuthGreetCallback([this](const MedAuthGreetEvent& ev) {
        OnAuthGreet(ev);
    });
    uart.SetDrugLocCallback([this](const MedDrugLocEvent& ev) {
        OnDrugLoc(ev);
    });
    uart.SetSessionEndCallback([this]() {
        OnSessionEnd();
    });

    RegisterTools();
    ESP_LOGI(TAG, "MedCabinetMcp initialized");
}

void MedCabinetMcp::RegisterTools()
{
    auto& mcp = McpServer::GetInstance();

    /*
     * med.query_drug_location
     * 大模型调用此工具查询药品在医疗柜中的位置。
     * 参数：drug_name（字符串，如"纱布"）
     * 返回：位置描述字符串，如"纱布在第1排第1个"
     *       若未找到，返回"未找到该药品"
     */
    mcp.AddTool("med.query_drug_location",
        "查询指定药品在医疗柜中的位置。返回药品所在的排号和序号，"
        "同时医疗柜对应格子的LED灯会闪烁蓝光进行指引。\n"
        "只有在用户已完成RFID刷卡鉴权（会话激活）时才能使用此工具。\n"
        "参数：\n"
        "  drug_name: 药品名称，如'纱布'、'棉签'、'绷带'等",
        PropertyList({
            Property("drug_name", kPropertyTypeString)
        }),
        [this](const PropertyList& props) -> ReturnValue {
            auto& uart = MedCabinetUart::GetInstance();

            if (!uart.IsSessionActive()) {
                return std::string("当前没有激活的鉴权会话，请先刷卡确认身份。");
            }

            auto drug_name = props["drug_name"].value<std::string>();
            ESP_LOGI(TAG, "query_drug_location: %s", drug_name.c_str());

            /* 重置等待状态 */
            drug_reply_ready_ = false;
            pending_drug_reply_.clear();

            /* 发送查询命令给 CH32H417 */
            uart.SendQueryDrug(drug_name);

            /* 等待 DRUG_LOC 回复，最多 3 秒 */
            if (xSemaphoreTake(drug_sem_, pdMS_TO_TICKS(DRUG_LOC_TIMEOUT_MS)) == pdTRUE) {
                return pending_drug_reply_;
            } else {
                ESP_LOGW(TAG, "DRUG_LOC reply timeout for: %s", drug_name.c_str());
                return std::string("查询超时，请检查医疗柜连接状态。");
            }
        });

    /*
     * med.close_session
     * 用户明确结束本次操作时调用，关闭会话并通知医疗柜。
     */
    mcp.AddTool("med.close_session",
        "结束当前的医疗柜操作会话。用户说完毕或不再需要拿药时调用。",
        PropertyList(),
        [](const PropertyList&) -> ReturnValue {
            MedCabinetUart::GetInstance().SendSessionClose();
            ESP_LOGI(TAG, "session closed by AI");
            return std::string("好的，操作已结束。");
        });
}

void MedCabinetMcp::OnAuthGreet(const MedAuthGreetEvent& ev)
{
    ESP_LOGI(TAG, "OnAuthGreet uid=%d name=%s", ev.user_id, ev.user_name.c_str());

    /*
     * 在主线程中激活语音监听。
     * Application::Schedule 将 lambda 投递到主事件循环执行，确保线程安全。
     * 同时通过 protocol_->SendStartListening 触发 LLM 进入对话。
     * 这里使用 StartListening（相当于按下按键触发一次对话）。
     *
     * 语音模块会先播放 TTS "XX，您好！请问您需要什么？"，
     * 大模型收到该 system prompt 后知道当前用户已鉴权，直接等待询问。
     */
    auto& app = Application::GetInstance();
    std::string user_name = ev.user_name; /* 拷贝，避免悬空引用 */

    app.Schedule([&app, user_name]() {
        /* 构造一条 system 提示注入给对话，让大模型知道当前用户 */
        /* 这里直接启动监听，TTS 打招呼由服务端 system prompt 完成 */
        ESP_LOGI(TAG, "activating voice for user: %s", user_name.c_str());
        app.StartListening();
    });
}

void MedCabinetMcp::OnDrugLoc(const MedDrugLocEvent& ev)
{
    ESP_LOGI(TAG, "OnDrugLoc ch=%d row=%d col=%d name=%s",
             ev.ch, ev.row, ev.col, ev.name.c_str());

    if (ev.ch == 0xFF || (ev.row == 0 && ev.col == 0)) {
        /* 未找到 */
        pending_drug_reply_ = "未找到药品：" + ev.name +
                              "，请确认药品名称是否正确。";
    } else {
        char buf[128];
        snprintf(buf, sizeof(buf),
                 "%s 在第 %d 排第 %d 个，对应格子的蓝灯正在闪烁指引。",
                 ev.name.c_str(), (int)ev.row, (int)ev.col);
        pending_drug_reply_ = std::string(buf);
    }

    drug_reply_ready_ = true;
    xSemaphoreGive(drug_sem_);
}

void MedCabinetMcp::OnSessionEnd()
{
    ESP_LOGI(TAG, "OnSessionEnd: session ended by CH32");

    /* 通知应用回到待机状态 */
    auto& app = Application::GetInstance();
    app.Schedule([&app]() {
        app.StopListening();
    });
}
