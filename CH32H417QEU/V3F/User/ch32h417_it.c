#include "ch32h417_it.h"
#include "ch32h417.h"

void NMI_Handler(void)      __attribute__((interrupt("WCH-Interrupt-fast")));
void HardFault_Handler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void USART2_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void USART3_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void USART5_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void USART6_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));

extern void voice_rx_isr_byte(uint8_t b);
extern void weight_rx_isr_byte(uint8_t b);
extern void rfid_rx_isr_byte(uint8_t b);
extern void screen_rx_isr_byte(uint8_t b);

void NMI_Handler(void)       { while(1) {} }
void HardFault_Handler(void) { NVIC_SystemReset(); while(1) {} }

void USART2_IRQHandler(void) {
    if(USART_GetITStatus(USART2, USART_IT_RXNE) != RESET)
        voice_rx_isr_byte((uint8_t)USART_ReceiveData(USART2));
}
void USART3_IRQHandler(void) {
    if(USART_GetITStatus(USART3, USART_IT_RXNE) != RESET)
        weight_rx_isr_byte((uint8_t)USART_ReceiveData(USART3));
}
void USART5_IRQHandler(void) {
    if(USART_GetITStatus(USART5, USART_IT_RXNE) != RESET)
        rfid_rx_isr_byte((uint8_t)USART_ReceiveData(USART5));
}
void USART6_IRQHandler(void) {
    if(USART_GetITStatus(USART6, USART_IT_RXNE) != RESET)
        screen_rx_isr_byte((uint8_t)USART_ReceiveData(USART6));
}