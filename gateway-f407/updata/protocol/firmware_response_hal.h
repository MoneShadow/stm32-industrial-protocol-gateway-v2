#ifndef FIRMWARE_RESPONSE_HAL_H
#define FIRMWARE_RESPONSE_HAL_H

#include "stm32f4xx_hal.h"

#include "firmware_response.h"

#include <stdbool.h>

/*
 * ACK/NACK 的 HAL UART 发送接口。
 *
 * 本文件只负责编码并交给 HAL 发送，不判断分片是否完整、不计算分片 CRC。
 * 业务层根据 firmware_fragment_decode()/crc16_verify() 的结果选择调用
 * firmware_response_ack() 或 firmware_response_nack()。
 *
 * 与 uart_rx 一样，不硬编码 huart1，由调用者传入 UART 句柄。
 */

bool firmware_response_send(UART_HandleTypeDef *huart,
                            firmware_response_type_t type,
                            uint16_t seq,
                            uint8_t status);

bool firmware_response_ack(UART_HandleTypeDef *huart, uint16_t seq);

bool firmware_response_nack(UART_HandleTypeDef *huart,
                            uint16_t seq,
                            firmware_nack_reason_t reason);

#endif /* FIRMWARE_RESPONSE_HAL_H */
