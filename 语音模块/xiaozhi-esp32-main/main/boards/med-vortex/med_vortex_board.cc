/*============================================================================
 * Med-Vortex Board 实现
 * ESP32-S3-N32R16V  |  纯离线医疗SPD智能柜控制器
 *
 * 硬件:
 *   - INMP441 数字麦克风 (I2S Simplex 输入)
 *   - MAX98357A 数字功放  (I2S Simplex 输出)
 *   - UART1 与 CH32 下位机通信
 *   - BOOT 按键
 *============================================================================*/

#include "wifi_board.h"
#include "codecs/no_audio_codec.h"
#include "display/display.h"
#include "application.h"
#include "button.h"
#include "config.h"
#include "led/single_led.h"

#include <esp_log.h>
#include <esp_heap_caps.h>

/* Med-Vortex C 模块 */
extern "C" {
#include "med_vortex_task.h"
#include "voice_dict.h"
}

#include <driver/i2s_std.h>

#define TAG "MedVortexBoard"

/*============================================================================
 * ASR / TTS 桥接接口
 *============================================================================*/

static void ensure_input_enabled(AudioCodec *codec)
{
    if (!codec->input_enabled()) {
        codec->EnableInput(true);
        ESP_LOGI(TAG, "I2S RX 通道已启用");
    }
}

static void ensure_output_enabled(AudioCodec *codec)
{
    if (!codec->output_enabled()) {
        codec->EnableOutput(true);
        ESP_LOGI(TAG, "I2S TX 通道已启用");
    }
}

extern "C" bool med_asr_read_audio(int16_t *buf, int samples)
{
    auto codec = Board::GetInstance().GetAudioCodec();
    if (!codec) return false;
    ensure_input_enabled(codec);
    std::vector<int16_t> data(samples);
    bool ok = codec->InputData(data);
    if (ok && data.size() > 0) {
        for (int i = 0; i < samples; i++) {
            int32_t v = (int32_t)data[i] * 16;
            if (v >  32767) v =  32767;
            if (v < -32768) v = -32768;
            buf[i] = (int16_t)v;
        }
        return true;
    }
    return false;
}

extern "C" void med_voice_output_pcm(const int16_t *data, int samples)
{
    auto codec = Board::GetInstance().GetAudioCodec();
    if (!codec || samples <= 0) return;
    ensure_output_enabled(codec);
    std::vector<int16_t> pcm_data(data, data + samples);
    codec->OutputData(pcm_data);
}

/*============================================================================
 * MedVortexBoard 类定义
 *============================================================================*/
class MedVortexBoard : public WifiBoard {
private:
    Button boot_button_;

    void InitializeButtons() {
        boot_button_.OnClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                return;
            }
            app.ToggleChatState();
        });

        boot_button_.OnLongPress([this]() {
            ESP_LOGW(TAG, "长按触发重启");
            vTaskDelay(pdMS_TO_TICKS(200));
            esp_restart();
        });
    }

    void InitializeMedVortex() {
        ESP_LOGI(TAG, "初始化 Med-Vortex 医疗SPD子系统...");
        med_vortex_init();
    }

public:
    MedVortexBoard() : boot_button_(BOOT_BUTTON_GPIO) {
        ESP_LOGI(TAG, "Med-Vortex Board 初始化 (INMP441 + MAX98357A / 纯离线)");
        InitializeButtons();
        InitializeMedVortex();

        size_t internal_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        ESP_LOGI(TAG, "初始化完成, 内部SRAM剩余: %u KB", internal_free / 1024);
        if (internal_free < 200 * 1024) {
            ESP_LOGW(TAG, "!! 内部SRAM不足200KB !!");
        }
    }

    virtual Led* GetLed() override {
        static SingleLed led(BUILTIN_LED_GPIO);
        return &led;
    }

    virtual AudioCodec* GetAudioCodec() override {
        static NoAudioCodecSimplex audio_codec(
            AUDIO_INPUT_SAMPLE_RATE,
            AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_SPK_GPIO_BCLK,
            AUDIO_I2S_SPK_GPIO_LRCK,
            AUDIO_I2S_SPK_GPIO_DOUT,
            AUDIO_I2S_MIC_GPIO_SCK,
            AUDIO_I2S_MIC_GPIO_WS,
            AUDIO_I2S_MIC_GPIO_DIN);

        static bool volume_set = false;
        if (!volume_set) {
            audio_codec.SetOutputVolume(100);
            audio_codec.SetInputGain(1.0);
            ESP_LOGI(TAG, "音量已设置为最大 (100)");
            volume_set = true;
        }
        return &audio_codec;
    }

    virtual Display* GetDisplay() override {
        static NoDisplay display;
        return &display;
    }

    virtual void StartNetwork() override {
        ESP_LOGI(TAG, "纯离线模式: 跳过网络初始化");
    }

    virtual const char* GetNetworkStateIcon() override {
        return "";
    }

    virtual std::string GetDeviceStatusJson() override {
        return "{\"status\":\"offline\",\"board\":\"med-vortex\"}";
    }

    virtual std::string GetBoardJson() override {
        return "{\"type\":\"med-vortex\",\"network\":\"none\"}";
    }
};

DECLARE_BOARD(MedVortexBoard);
