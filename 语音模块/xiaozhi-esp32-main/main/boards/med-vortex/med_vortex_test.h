#ifndef _MED_VORTEX_TEST_H_
#define _MED_VORTEX_TEST_H_

#ifdef __cplusplus
extern "C" {
#endif

/*============================================================================
 * Med-Vortex 串口测试模块
 *
 * 通过 MED_UART (GPIO17 TX / GPIO18 RX) 接 USB-TTL,
 * 在电脑串口终端输入文本命令来测试所有子系统。
 *
 * 波特率: 115200, 8N1, 发送时加换行符(\n)
 *
 * 可用命令:
 *   help                  - 显示帮助
 *   open1                 - 模拟ASR "打开一号柜门"
 *   open2                 - 模拟ASR "打开二号柜门"
 *   open3                 - 模拟ASR "打开三号柜门"
 *   lock                  - 模拟ASR "操作完成锁门"
 *   weight                - 模拟ASR "查询实时重量"
 *   stock                 - 模拟ASR "查询耗材余量"
 *   env                   - 模拟ASR "查询环境数值"
 *   reboot                - 模拟ASR "重启语音助理"
 *
 *   auth OK <id>          - 模拟鉴权通过  (如: auth OK 1001)
 *   auth FAIL <id>        - 模拟鉴权失败  (如: auth FAIL 1002)
 *   rfid                  - 模拟0x65管制品RFID异常
 *   warn                  - 模拟0x51余量预警
 *
 *   weight <克数>         - 模拟重量回传   (如: w 1500)
 *   temp <温度> <湿度>    - 模拟温湿度回传 (如: temp 256 650 → 25.6℃ 65.0%)
 *   remain <余量>         - 模拟余量回传   (如: remain 42)
 *   locate <id> <柜号>    - 模拟位置回传   (如: locate 1 3)
 *
 *   tts <数字>            - 测试TTS数字转换 (如: tts 105)
 *   oled <模式>           - 切换OLED显示   (如: oled standby/alarm/auth)
 *   heap                  - 打印堆内存信息
 *   state                 - 打印当前系统状态
 *============================================================================*/

/**
 * @brief 初始化串口测试模块
 *        复用 MED_UART, 启动命令解析任务
 */
void med_test_init(void);

#ifdef __cplusplus
}
#endif

#endif /* _MED_VORTEX_TEST_H_ */
