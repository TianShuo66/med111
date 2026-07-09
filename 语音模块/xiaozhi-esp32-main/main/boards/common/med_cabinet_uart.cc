/*
 * med_cabinet_uart.cc
 * 医疗柜 UART 通信层实现
 */
#include "med_cabinet_uart.h"
#include <esp_log.h>
#include <string.h>

static const char* TAG = "MedCabUart";

void MedCabinetUart::Initialize(uart_port_t port, int tx_pin, int rx_pin, int baud)
{
    port_ = port;

    uart_config_t cfg = {};
    cfg.baud_rate  = baud;
    cfg.data_bits  = UART_DATA_8_BITS;
    cfg.parity     = UART_PARITY_DISABLE;
    cfg.stop_bits  = UART_STOP_BITS_1;
    cfg.flow_ctrl  = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;

    ESP_ERROR_CHECK(uart_driver_install(port_, 512, 512, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(port_, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(port_, tx_pin, rx_pin,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    xTaskCreate(RxTask, "med_uart_rx", 2048, this, 5, &rx_task_);
    ESP_LOGI(TAG, "initialized uart%d tx=%d rx=%d baud=%d", port, tx_pin, rx_pin, baud);
}

void MedCabinetUart::SendFrame(uint8_t cmd, const uint8_t* data, uint8_t len)
{
    uint8_t buf[MED_FRAME_MAX_PAYLOAD + 5];
    uint8_t xor_val = cmd;
    uint8_t idx = 0;

    buf[idx++] = MED_FRAME_HEADER_0;
    buf[idx++] = MED_FRAME_HEADER_1;
    buf[idx++] = cmd;
    for (uint8_t i = 0; i < len && i < MED_FRAME_MAX_PAYLOAD; i++) {
        buf[idx++] = data[i];
        xor_val ^= data[i];
    }
    buf[idx++] = xor_val;
    buf[idx++] = MED_FRAME_TAIL;

    uart_write_bytes(port_, (const char*)buf, idx);
}

void MedCabinetUart::SendQueryDrug(const std::string& drug_name)
{
    uint8_t buf[MED_FRAME_MAX_PAYLOAD];
    uint8_t nl = (uint8_t)drug_name.size();
    if (nl > MED_FRAME_MAX_PAYLOAD - 1) nl = MED_FRAME_MAX_PAYLOAD - 1;
    buf[0] = nl;
    memcpy(&buf[1], drug_name.c_str(), nl);
    SendFrame(MED_CMD_QUERY_DRUG, buf, (uint8_t)(1 + nl));
    ESP_LOGI(TAG, "SendQueryDrug: %s", drug_name.c_str());
}

void MedCabinetUart::SendSessionClose()
{
    SendFrame(MED_CMD_SESSION_CLOSE, nullptr, 0);
    session_active_ = false;
    current_user_name_.clear();
    current_user_id_ = 0;
}

void MedCabinetUart::SendOpenCabinet(uint8_t cabinet_no)
{
    SendFrame(MED_CMD_OPEN_CABINET, &cabinet_no, 1);
}

void MedCabinetUart::SendQueryWeight()
{
    SendFrame(MED_CMD_QUERY_WEIGHT, nullptr, 0);
}

void MedCabinetUart::SendQueryRemain()
{
    SendFrame(MED_CMD_QUERY_REMAIN, nullptr, 0);
}

void MedCabinetUart::SendQueryEnv()
{
    SendFrame(MED_CMD_QUERY_ENV, nullptr, 0);
}

void MedCabinetUart::SendLockAll()
{
    SendFrame(MED_CMD_LOCK_ALL, nullptr, 0);
}

/* ---- 接收任务 ---- */
void MedCabinetUart::RxTask(void* arg)
{
    MedCabinetUart* self = static_cast<MedCabinetUart*>(arg);
    uint8_t byte;
    while (true) {
        int ret = uart_read_bytes(self->port_, &byte, 1, portMAX_DELAY);
        if (ret == 1) {
            self->ProcessByte(byte);
        }
    }
}

void MedCabinetUart::ProcessByte(uint8_t b)
{
    switch (rx_state_) {
    case RX_H0:
        if (b == MED_FRAME_HEADER_0) rx_state_ = RX_H1;
        break;
    case RX_H1:
        rx_state_ = (b == MED_FRAME_HEADER_1) ? RX_CMD : RX_H0;
        break;
    case RX_CMD:
        rx_cmd_ = b;
        rx_len_ = 0;
        rx_state_ = RX_DATA;
        break;
    case RX_DATA:
        if (b == MED_FRAME_TAIL) {
            /* 最后一个字节是 XOR，倒数第二是最后数据 */
            if (rx_len_ > 0) {
                uint8_t recv_xor = rx_buf_[rx_len_ - 1];
                rx_len_--;
                /* 校验 */
                uint8_t calc_xor = rx_cmd_;
                for (uint8_t i = 0; i < rx_len_; i++) calc_xor ^= rx_buf_[i];
                if (recv_xor == calc_xor) {
                    HandleFrame(rx_cmd_, rx_buf_, rx_len_);
                } else {
                    ESP_LOGW(TAG, "xor mismatch cmd=0x%02X", rx_cmd_);
                }
            }
            rx_state_ = RX_H0;
        } else {
            if (rx_len_ < (uint8_t)sizeof(rx_buf_)) {
                rx_buf_[rx_len_++] = b;
            } else {
                ESP_LOGW(TAG, "frame overflow, reset");
                rx_state_ = RX_H0;
            }
        }
        break;
    }
}

void MedCabinetUart::HandleFrame(uint8_t cmd, const uint8_t* data, uint8_t len)
{
    ESP_LOGI(TAG, "rx cmd=0x%02X len=%d", cmd, len);

    switch (cmd) {
    case MED_CMD_AUTH_GREET: {
        /* [uid_h][uid_l][name_len][name...] */
        if (len < 3) break;
        uint16_t uid = (uint16_t)((data[0] << 8) | data[1]);
        uint8_t  nl  = data[2];
        if (nl > len - 3) nl = len - 3;
        std::string name((const char*)&data[3], nl);

        current_user_id_   = uid;
        current_user_name_ = name;
        session_active_    = true;

        ESP_LOGI(TAG, "AUTH_GREET uid=%d name=%s", uid, name.c_str());
        if (cb_auth_greet_) {
            MedAuthGreetEvent ev;
            ev.user_id   = uid;
            ev.user_name = name;
            cb_auth_greet_(ev);
        }
        break;
    }
    case MED_CMD_DRUG_LOC: {
        /* [ch][row][col][name_len][name...] */
        if (len < 4) break;
        uint8_t ch  = data[0];
        uint8_t row = data[1];
        uint8_t col = data[2];
        uint8_t nl  = data[3];
        if (nl > len - 4) nl = len - 4;
        std::string name((const char*)&data[4], nl);

        ESP_LOGI(TAG, "DRUG_LOC ch=%d row=%d col=%d name=%s", ch, row, col, name.c_str());
        if (cb_drug_loc_) {
            MedDrugLocEvent ev;
            ev.ch   = ch;
            ev.row  = row;
            ev.col  = col;
            ev.name = name;
            cb_drug_loc_(ev);
        }
        break;
    }
    case MED_CMD_SESSION_END:
        ESP_LOGI(TAG, "SESSION_END");
        session_active_    = false;
        current_user_name_.clear();
        current_user_id_   = 0;
        if (cb_session_end_) cb_session_end_();
        break;

    default:
        ESP_LOGD(TAG, "unhandled cmd=0x%02X", cmd);
        break;
    }
}
