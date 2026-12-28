#ifndef UART_RX_H
#define UART_RX_H

#include "stm32f4xx_hal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * 空闲中断 + DMA 的 UART 接收模块。
 *
 * 该模块只负责接收字节块，不解析协议、不操作 Flash。
 * 收到的数据块通过 uart_rx_set_data_handler() 注册的数据处理器交给上层；
 * 例如 APP 可以注册 firmware_package_feed()，由它负责识别 AA55/固件大小
 * 并写入 image_buffer。
 *
 * 使用步骤：
 *   1. 注册处理器，例如 uart_rx_set_data_handler(firmware_package_feed)；
 *   2. MX_DMA_Init() / MX_USARTx_UART_Init() 之后调用 uart_rx_init(&huartx)；
 *   3. 在 HAL_UARTEx_RxEventCallback() 中调用 uart_rx_on_rx_event()；
 *   4. 在 HAL_UART_ErrorCallback() 中调用 uart_rx_on_error()；
 *   5. 主循环调用 uart_rx_poll() 做异常恢复。
 *
 * 如果工程里已经有 HAL_UARTEx_RxEventCallback()/HAL_UART_ErrorCallback()，
 * 不要再编译 uart_rx_hal.c，直接在已有回调里转发到本模块即可。
 *
 * 各函数的详细说明见 uart_rx.c。
 */

#ifndef UART_RX_DMA_BUFFER_SIZE
/*
 * 最大 OTA 分片帧为 6 + 1024 + 2 = 1032 字节。
 * DMA 缓冲区必须大于一帧，避免在一个分片中间触发 DMA 传输完成并重装；
 * 之前使用 512 字节时，1024 字节分片会在 DMA 边界后丢失尾字节。
 */
#define UART_RX_DMA_BUFFER_SIZE 2048U
#endif

typedef void (*uart_rx_data_handler_t)(const uint8_t *data, size_t len);

/* Public API */
void uart_rx_set_data_handler(uart_rx_data_handler_t handler);

bool uart_rx_init(UART_HandleTypeDef *huart);
bool uart_rx_start(void);
void uart_rx_poll(void);

void uart_rx_on_rx_event(UART_HandleTypeDef *huart, uint16_t size);
void uart_rx_on_error(UART_HandleTypeDef *huart);

void uart_rx_abort(void);
void uart_rx_deinit(void);

uint32_t uart_rx_error_count(void);
uint32_t uart_rx_last_error_code(void);
uint32_t uart_rx_error_flags(void);
bool uart_rx_is_active(void);

#endif /* UART_RX_H */
