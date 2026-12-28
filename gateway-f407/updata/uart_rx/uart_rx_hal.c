#include "uart_rx.h"

/*
 * 这个文件只做 HAL 弱回调到 uart_rx 模块的桥接。
 *
 * 如果 APP/bootloader 里已经有 HAL_UARTEx_RxEventCallback() 或
 * HAL_UART_ErrorCallback()，不要编译本文件，直接在已有回调里调用：
 *   uart_rx_on_rx_event(huart, Size);
 *   uart_rx_on_error(huart);
 */

/**
  * @brief  HAL UART 接收事件回调桥接
  * @param  huart 触发事件的 UART 句柄
  * @param  Size  本次收到的字节数
  * @retval void
  * @note   由 HAL 在 IDLE/TC/HT 事件时调用
  */
void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t Size)
{
    uart_rx_on_rx_event(huart, Size);
}

/**
  * @brief  HAL UART 接收错误回调桥接
  * @param  huart 触发错误的 UART 句柄
  * @retval void
  * @note   由 HAL 在帧错误/噪声/溢出/校验错误时调用
  */
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    uart_rx_on_error(huart);
}
