#include "hx711.h"
#include "debug.h"

#if HX711_SIMULATION_MODE
static uint32_t sim_weight_base = 5000;
static int32_t sim_weight_delta = 0;
#endif

static int32_t g_offset = HX711_OFFSET;
static float g_scale = HX711_SCALE;

static HX711_State_t hx711_state = HX711_STATE_IDLE;
static uint8_t bit_count = 0;
static uint32_t raw_value = 0;

static uint32_t filter_buffer[HX711_FILTER_SIZE] = {0};
static uint8_t filter_index = 0;
static uint8_t filter_count = 0;
static uint32_t filter_sum = 0;
static uint32_t filtered_value = 0;
static uint8_t data_ready_flag = 0;

static void HX711_Delay(uint32_t del) { while(del--); }

#define HX711_READ_ONE(SCK_HIGH, SCK_LOW, DOUT_READ, VAL) do { \
    uint8_t _bit;                                               \
    (VAL) = 0;                                                  \
    SCK_LOW();                                                  \
    while(DOUT_READ());                                         \
    for(_bit = 0; _bit < 24; _bit++)                            \
    {                                                           \
        SCK_HIGH(); HX711_Delay(5);                             \
        (VAL) = ((VAL) << 1) | (DOUT_READ() ? 1U : 0U);         \
        SCK_LOW();  HX711_Delay(5);                             \
    }                                                           \
    SCK_HIGH(); HX711_Delay(5);                                 \
    SCK_LOW();  HX711_Delay(5);                                 \
} while(0)

/**
 * @brief  HX711 GPIO初始化（4 路采集节点）
 *         A: SCK=PA1 DOUT=PA2
 *         B: SCK=PA3 DOUT=PA4
 *         C: SCK=PA5 DOUT=PA6
 *         D: SCK=PA7 DOUT=PB0
 */
void HX711_Init(void)
{
#if !HX711_SIMULATION_MODE
    GPIO_InitTypeDef GPIO_InitStructure = {0};
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB, ENABLE);

    /* SCK A~D: PA1/PA3/PA5/PA7, 推挽输出 */
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_1 | GPIO_Pin_3 | GPIO_Pin_5 | GPIO_Pin_7;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init(GPIOA, &GPIO_InitStructure);

    /* DOUT A~C: PA2/PA4/PA6, 上拉输入 */
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_2 | GPIO_Pin_4 | GPIO_Pin_6;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(GPIOA, &GPIO_InitStructure);

    /* DOUT D: PB0, 上拉输入 */
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_0;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(GPIOB, &GPIO_InitStructure);

    HX711_A_SCK_LOW();
    HX711_B_SCK_LOW();
    HX711_C_SCK_LOW();
    HX711_D_SCK_LOW();
#endif
    hx711_state = HX711_STATE_IDLE;
    bit_count = 0;
    raw_value = 0;
    filter_index = 0;
    filter_count = 0;
    filter_sum = 0;
    data_ready_flag = 0;
}

void HX711_StateMachine(void)
{
#if HX711_SIMULATION_MODE
    static uint32_t sim_counter = 0;
    sim_counter++;
    if(sim_counter >= 100)
    {
        sim_counter = 0;
        int32_t noise = (filter_index * 17) % 100 - 50;
        uint32_t sv = sim_weight_base + sim_weight_delta + noise;
        if(filter_count < HX711_FILTER_SIZE)
        { filter_sum += sv; filter_buffer[filter_index] = sv; filter_count++; }
        else
        { filter_sum -= filter_buffer[filter_index]; filter_sum += sv; filter_buffer[filter_index] = sv; }
        filter_index++;
        if(filter_index >= HX711_FILTER_SIZE) filter_index = 0;
        if(filter_count > 0) { filtered_value = filter_sum / filter_count; data_ready_flag = 1; }
        sim_weight_delta += 100;
        if(sim_weight_delta > 2000) sim_weight_delta = 0;
    }
#else
    switch(hx711_state)
    {
        case HX711_STATE_IDLE:
            if(HX711_A_DOUT_READ() == 0)
            { hx711_state = HX711_STATE_READING; bit_count = 0; raw_value = 0; HX711_SCK_LOW(); }
            break;
        case HX711_STATE_READING:
            if(bit_count < 24)
            {
                HX711_SCK_HIGH(); HX711_Delay(5);
                raw_value = raw_value << 1;
                HX711_SCK_LOW(); HX711_Delay(5);
                if(HX711_A_DOUT_READ()) raw_value++;
                bit_count++;
            }
            else if(bit_count == 24)
            {
                HX711_SCK_HIGH(); HX711_Delay(5);
                HX711_SCK_LOW(); HX711_Delay(5);
                bit_count++; hx711_state = HX711_STATE_DONE;
            }
            break;
        case HX711_STATE_DONE:
        {
            uint32_t ad = raw_value >> 8;
            if(ad > 100)
            {
                if(filter_count < HX711_FILTER_SIZE)
                { filter_sum += ad; filter_buffer[filter_index] = ad; filter_count++; }
                else
                { filter_sum -= filter_buffer[filter_index]; filter_sum += ad; filter_buffer[filter_index] = ad; }
                filter_index++;
                if(filter_index >= HX711_FILTER_SIZE) filter_index = 0;
                if(filter_count > 0) { filtered_value = filter_sum / filter_count; data_ready_flag = 1; }
            }
            hx711_state = HX711_STATE_IDLE;
            break;
        }
        default: hx711_state = HX711_STATE_IDLE; break;
    }
#endif
}

uint8_t  HX711_IsDataReady(void)      { return data_ready_flag; }
uint32_t HX711_GetFilteredValue(void) { return filtered_value; }
void     HX711_ClearDataReadyFlag(void) { data_ready_flag = 0; }
int32_t  HX711_GetOffset(void)        { return g_offset; }
float    HX711_GetScale(void)         { return g_scale; }

/**
 * @brief  双路独立读取（阻塞）
 *         为兼容旧接口保留，依次读取 A/B 两路
 * @param  raw_a  输出：通道A AD值（24bit右移8位，取高16位）
 * @param  raw_b  输出：通道B AD值（24bit右移8位，取高16位）
 */
void HX711_ReadDual(uint32_t *raw_a, uint32_t *raw_b)
{
#if HX711_SIMULATION_MODE
    static uint32_t cnt = 0;
    cnt++;
    *raw_a = 5000 + (cnt * 13) % 200;
    *raw_b = 4800 + (cnt * 17) % 300;
#else
    uint32_t va = 0, vb = 0;
    HX711_READ_ONE(HX711_A_SCK_HIGH, HX711_A_SCK_LOW, HX711_A_DOUT_READ, va);
    HX711_READ_ONE(HX711_B_SCK_HIGH, HX711_B_SCK_LOW, HX711_B_DOUT_READ, vb);
    *raw_a = va;
    *raw_b = vb;
#endif
}

/**
 * @brief  兼容保留函数名，当前为 4 路独立读取
 *         逻辑通道 A..D 对应物理 E..H，按 A->D 顺序读取
 * @param  raw  输出数组，raw[0..3] 对应逻辑通道 A..D
 */
void HX711_Read8ch(uint32_t raw[HX711_CH_NUM])
{
#if HX711_SIMULATION_MODE
    uint8_t k;
    static uint32_t cnt = 0;
    cnt++;
    for(k = 0; k < HX711_CH_NUM; k++)
        raw[k] = 8000000 + k * 100000 + (cnt * (k+1) * 13) % 500;
#else
    uint32_t v[HX711_CH_NUM] = {0};
    uint8_t i;

    HX711_READ_ONE(HX711_A_SCK_HIGH, HX711_A_SCK_LOW, HX711_A_DOUT_READ, v[0]);
    HX711_READ_ONE(HX711_B_SCK_HIGH, HX711_B_SCK_LOW, HX711_B_DOUT_READ, v[1]);
    HX711_READ_ONE(HX711_C_SCK_HIGH, HX711_C_SCK_LOW, HX711_C_DOUT_READ, v[2]);
    HX711_READ_ONE(HX711_D_SCK_HIGH, HX711_D_SCK_LOW, HX711_D_DOUT_READ, v[3]);

    for(i = 0; i < HX711_CH_NUM; i++)
    {
        raw[i] = v[i];
    }
#endif
}

uint32_t HX711_ReadCount(void)
{
#if HX711_SIMULATION_MODE
    static uint32_t call_count = 0; call_count++;
    int32_t noise = (call_count * 17) % 100 - 50;
    return sim_weight_base + sim_weight_delta + noise;
#else
    uint32_t count = 0; uint8_t i;
    HX711_SCK_LOW();
    while(HX711_A_DOUT_READ());
    for(i = 0; i < 24; i++)
    {
        HX711_SCK_HIGH(); HX711_Delay(5);
        count = (count << 1) | (HX711_A_DOUT_READ() ? 1 : 0);
        HX711_SCK_LOW(); HX711_Delay(5);
    }
    HX711_SCK_HIGH(); HX711_Delay(5);
    HX711_SCK_LOW(); HX711_Delay(5);
    return count;
#endif
}

uint32_t HX711_Weighing(void)
{
#if HX711_SIMULATION_MODE
    uint32_t sum = 0; uint8_t i;
    for(i = 0; i < 5; i++) sum += HX711_ReadCount();
    sim_weight_delta += 100;
    if(sim_weight_delta > 2000) sim_weight_delta = 0;
    return (sum / 5);
#else
    uint16_t buf[30]; uint16_t tmp = 0;
    uint32_t sum = 0; uint8_t cnt = 0, t, t1;
    do
    {
        uint32_t v = HX711_ReadCount();
        if(v > 100) { buf[cnt] = v; cnt++; }
    } while(cnt < 30);
    do
    {
        t1 = 0;
        for(t = 0; t < cnt - 1; t++)
        {
            if(buf[t] > buf[t+1])
            { tmp = buf[t+1]; buf[t+1] = buf[t]; buf[t] = tmp; t1 = 1; }
        }
    } while(t1);
    sum = 0;
    for(cnt = 10; cnt < 20; cnt++) sum += buf[cnt];
    return (sum / 10);
#endif
}

void HX711_Tare(void)
{
    g_offset = HX711_GetFilteredValue();
    printf("[HX711] Tare completed, offset=%ld\r\n", g_offset);
}

void HX711_Calibrate(float known_weight)
{
    int32_t delta = (int32_t)HX711_GetFilteredValue() - g_offset;
    if(delta > 0 && known_weight > 0)
    { g_scale = (float)delta / known_weight;
      printf("[HX711] Calibration done, scale=%.2f\r\n", g_scale); }
    else
    { printf("[HX711] Calibration failed!\r\n"); }
}

float HX711_GetWeight(void)
{
    int32_t delta = (int32_t)HX711_Weighing() - g_offset;
    if(g_scale < 0.01f) return (float)delta;
    float w = (float)delta / g_scale;
    return (w < 0) ? 0 : w;
}
