#include "sht31.h"
#include "ch32v30x_i2c.h"
#include "ch32v30x_gpio.h"
#include "ch32v30x_rcc.h"
#include <stdio.h>

/* I2C超时时间 */
#define I2C_TIMEOUT  10000

/* 延时函数 */
static void delay_us(uint32_t us)
{
    uint32_t i;
    for(i = 0; i < us * 12; i++)  /* 假设系统时钟96MHz */
    {
        __NOP();
    }
}

static void delay_ms(uint32_t ms)
{
    while(ms--)
    {
        delay_us(1000);
    }
}

/* I2C等待事件 */
static uint8_t I2C_WaitEvent(I2C_TypeDef* I2Cx, uint32_t event)
{
    uint32_t timeout = I2C_TIMEOUT;
    while(!I2C_CheckEvent(I2Cx, event))
    {
        if(--timeout == 0)
        {
            return 0;  /* 超时 */
        }
    }
    return 1;  /* 成功 */
}

/* 初始化I2C1 (重映射到PB8=SCL, PB9=SDA) */
void SHT31_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure = {0};
    I2C_InitTypeDef I2C_InitStructure = {0};

    /* 使能AFIO、GPIOB和I2C1时钟 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO | RCC_APB2Periph_GPIOB, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C1, ENABLE);

    /* 配置I2C1引脚重映射: PB8(SCL), PB9(SDA) */
    GPIO_PinRemapConfig(GPIO_Remap_I2C1, ENABLE);

    /* 配置I2C1重映射引脚: PB8(SCL), PB9(SDA) */
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_8 | GPIO_Pin_9;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_OD;  /* 开漏复用输出 */
    GPIO_Init(GPIOB, &GPIO_InitStructure);

    /* 配置I2C1 */
    I2C_InitStructure.I2C_ClockSpeed = 100000;  /* 100kHz */
    I2C_InitStructure.I2C_Mode = I2C_Mode_I2C;
    I2C_InitStructure.I2C_DutyCycle = I2C_DutyCycle_2;
    I2C_InitStructure.I2C_OwnAddress1 = 0x00;
    I2C_InitStructure.I2C_Ack = I2C_Ack_Enable;
    I2C_InitStructure.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
    I2C_Init(I2C1, &I2C_InitStructure);

    /* 使能I2C1 */
    I2C_Cmd(I2C1, ENABLE);

    /* 延时等待I2C稳定 */
    delay_ms(50);

    /* 扫描I2C总线 */
    SHT31_ScanI2C();

    /* 软复位SHT31 */
    SHT31_SoftReset();

    printf("[SHT31] Initialized on I2C1-Remap (PB8=SCL, PB9=SDA)\r\n");
}

/* SHT31软复位 */
void SHT31_SoftReset(void)
{
    /* 发送START */
    I2C_GenerateSTART(I2C1, ENABLE);
    if(!I2C_WaitEvent(I2C1, I2C_EVENT_MASTER_MODE_SELECT))
    {
        printf("[SHT31] Reset: START timeout\r\n");
        return;
    }

    /* 发送设备地址(写) */
    I2C_Send7bitAddress(I2C1, SHT31_I2C_ADDR << 1, I2C_Direction_Transmitter);
    if(!I2C_WaitEvent(I2C1, I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED))
    {
        printf("[SHT31] Reset: ADDR timeout\r\n");
        I2C_GenerateSTOP(I2C1, ENABLE);
        return;
    }

    /* 发送复位命令高字节 */
    I2C_SendData(I2C1, (SHT31_CMD_SOFT_RESET >> 8) & 0xFF);
    if(!I2C_WaitEvent(I2C1, I2C_EVENT_MASTER_BYTE_TRANSMITTED))
    {
        printf("[SHT31] Reset: CMD_H timeout\r\n");
        I2C_GenerateSTOP(I2C1, ENABLE);
        return;
    }

    /* 发送复位命令低字节 */
    I2C_SendData(I2C1, SHT31_CMD_SOFT_RESET & 0xFF);
    if(!I2C_WaitEvent(I2C1, I2C_EVENT_MASTER_BYTE_TRANSMITTED))
    {
        printf("[SHT31] Reset: CMD_L timeout\r\n");
        I2C_GenerateSTOP(I2C1, ENABLE);
        return;
    }

    /* 发送STOP */
    I2C_GenerateSTOP(I2C1, ENABLE);

    /* 等待复位完成 */
    delay_ms(20);

    printf("[SHT31] Soft reset completed\r\n");
}

/* CRC8校验 (SHT31使用的多项式: 0x31) */
static uint8_t SHT31_CRC8(const uint8_t *data, uint8_t len)
{
    uint8_t crc = 0xFF;
    uint8_t i, j;

    for(i = 0; i < len; i++)
    {
        crc ^= data[i];
        for(j = 0; j < 8; j++)
        {
            if(crc & 0x80)
                crc = (crc << 1) ^ 0x31;
            else
                crc = crc << 1;
        }
    }
    return crc;
}

/* 读取温湿度数据 */
uint8_t SHT31_ReadData(float *temperature, float *humidity)
{
    uint8_t data[6];
    uint16_t temp_raw, humi_raw;

    /* 发送START */
    I2C_GenerateSTART(I2C1, ENABLE);
    if(!I2C_WaitEvent(I2C1, I2C_EVENT_MASTER_MODE_SELECT))
    {
        printf("[SHT31] Read: START timeout\r\n");
        return 0;
    }

    /* 发送设备地址(写) */
    I2C_Send7bitAddress(I2C1, SHT31_I2C_ADDR << 1, I2C_Direction_Transmitter);
    if(!I2C_WaitEvent(I2C1, I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED))
    {
        printf("[SHT31] Read: ADDR_W timeout\r\n");
        I2C_GenerateSTOP(I2C1, ENABLE);
        return 0;
    }

    /* 发送测量命令高字节 */
    I2C_SendData(I2C1, (SHT31_CMD_MEASURE_HIGH >> 8) & 0xFF);
    if(!I2C_WaitEvent(I2C1, I2C_EVENT_MASTER_BYTE_TRANSMITTED))
    {
        printf("[SHT31] Read: CMD_H timeout\r\n");
        I2C_GenerateSTOP(I2C1, ENABLE);
        return 0;
    }

    /* 发送测量命令低字节 */
    I2C_SendData(I2C1, SHT31_CMD_MEASURE_HIGH & 0xFF);
    if(!I2C_WaitEvent(I2C1, I2C_EVENT_MASTER_BYTE_TRANSMITTED))
    {
        printf("[SHT31] Read: CMD_L timeout\r\n");
        I2C_GenerateSTOP(I2C1, ENABLE);
        return 0;
    }

    /* 发送STOP */
    I2C_GenerateSTOP(I2C1, ENABLE);

    /* 等待测量完成 (高重复性测量需要约15ms) */
    delay_ms(20);

    /* 重新发送START读取数据 */
    I2C_GenerateSTART(I2C1, ENABLE);
    if(!I2C_WaitEvent(I2C1, I2C_EVENT_MASTER_MODE_SELECT))
    {
        printf("[SHT31] Read: START2 timeout\r\n");
        return 0;
    }

    /* 发送设备地址(读) */
    I2C_Send7bitAddress(I2C1, SHT31_I2C_ADDR << 1, I2C_Direction_Receiver);
    if(!I2C_WaitEvent(I2C1, I2C_EVENT_MASTER_RECEIVER_MODE_SELECTED))
    {
        printf("[SHT31] Read: ADDR_R timeout\r\n");
        I2C_GenerateSTOP(I2C1, ENABLE);
        return 0;
    }

    /* 读取6字节数据 (温度2字节+CRC1字节+湿度2字节+CRC1字节) */
    I2C_AcknowledgeConfig(I2C1, ENABLE);
    for(uint8_t i = 0; i < 6; i++)
    {
        if(i == 5)  /* 最后一个字节发送NACK */
        {
            I2C_AcknowledgeConfig(I2C1, DISABLE);
            I2C_GenerateSTOP(I2C1, ENABLE);
        }

        if(!I2C_WaitEvent(I2C1, I2C_EVENT_MASTER_BYTE_RECEIVED))
        {
            printf("[SHT31] Read: DATA[%d] timeout\r\n", i);
            I2C_GenerateSTOP(I2C1, ENABLE);
            return 0;
        }
        data[i] = I2C_ReceiveData(I2C1);
    }

    /* 校验温度CRC */
    if(SHT31_CRC8(&data[0], 2) != data[2])
    {
        printf("[SHT31] Temperature CRC error\r\n");
        return 0;
    }

    /* 校验湿度CRC */
    if(SHT31_CRC8(&data[3], 2) != data[5])
    {
        printf("[SHT31] Humidity CRC error\r\n");
        return 0;
    }

    /* 计算温度 */
    temp_raw = (data[0] << 8) | data[1];
    *temperature = -45.0f + 175.0f * ((float)temp_raw / 65535.0f);

    /* 计算湿度 */
    humi_raw = (data[3] << 8) | data[4];
    *humidity = 100.0f * ((float)humi_raw / 65535.0f);

    return 1;  /* 成功 */
}

/* I2C总线扫描 - 用于调试 */
void SHT31_ScanI2C(void)
{
    uint8_t addr;
    uint8_t found = 0;

    printf("\r\n[I2C] Scanning I2C bus...\r\n");

    for(addr = 1; addr < 128; addr++)
    {
        /* 发送START */
        I2C_GenerateSTART(I2C1, ENABLE);
        if(!I2C_WaitEvent(I2C1, I2C_EVENT_MASTER_MODE_SELECT))
        {
            continue;
        }

        /* 发送设备地址(写) */
        I2C_Send7bitAddress(I2C1, addr << 1, I2C_Direction_Transmitter);

        /* 等待一小段时间 */
        delay_us(100);

        /* 检查是否有ACK */
        if(I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED))
        {
            printf("[I2C] Found device at address: 0x%02X\r\n", addr);
            found++;
        }

        /* 发送STOP */
        I2C_GenerateSTOP(I2C1, ENABLE);
        delay_ms(1);
    }

    if(found == 0)
    {
        printf("[I2C] No devices found!\r\n");
    }
    else
    {
        printf("[I2C] Total %d device(s) found\r\n", found);
    }
}

