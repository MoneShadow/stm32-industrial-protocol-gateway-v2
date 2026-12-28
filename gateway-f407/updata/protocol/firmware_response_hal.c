#include "firmware_response_hal.h"

#define FIRMWARE_RESPONSE_TX_TIMEOUT_MS 100U

/**
  * @brief  编码并发送一个 ACK/NACK 响应帧
  * @param  huart  UART 句柄
  * @param  type   ACK 或 NACK
  * @param  seq    分片序号
  * @param  status ACK 填 0；NACK 填错误原因
  * @retval bool true: 发送成功; false: 参数非法或 UART 发送失败
  * @note   本函数只负责编码/发送，不判断接收和 CRC 是否正确
  */
bool firmware_response_send(UART_HandleTypeDef *huart,
                            firmware_response_type_t type,
                            uint16_t seq,
                            uint8_t status)
{
    if (huart == NULL) {
        return false;
    }

    uint8_t frame[FIRMWARE_RESPONSE_FRAME_SIZE];
    const size_t frame_len = firmware_response_encode(type,
                                                       seq,
                                                       status,
                                                       frame,
                                                       sizeof(frame));
    if (frame_len != FIRMWARE_RESPONSE_FRAME_SIZE) {
        return false;
    }

    return (HAL_UART_Transmit(huart,
                              frame,
                              (uint16_t)frame_len,
                              FIRMWARE_RESPONSE_TX_TIMEOUT_MS) == HAL_OK);
}

/**
  * @brief  发送 ACK 响应
  * @param  huart UART 句柄
  * @param  seq   分片序号
  * @retval bool true: 发送成功; false: 发送失败
  * @note   ACK 的 status 固定为 0
  */
bool firmware_response_ack(UART_HandleTypeDef *huart, uint16_t seq)
{
    return firmware_response_send(huart,
                                  FIRMWARE_RESPONSE_TYPE_ACK,
                                  seq,
                                  (uint8_t)FIRMWARE_NACK_REASON_NONE);
}

/**
  * @brief  发送 NACK 响应
  * @param  huart  UART 句柄
  * @param  seq    分片序号
  * @param  reason 错误原因
  * @retval bool true: 发送成功; false: 发送失败
  */
bool firmware_response_nack(UART_HandleTypeDef *huart,
                            uint16_t seq,
                            firmware_nack_reason_t reason)
{
    return firmware_response_send(huart,
                                  FIRMWARE_RESPONSE_TYPE_NACK,
                                  seq,
                                  (uint8_t)reason);
}
