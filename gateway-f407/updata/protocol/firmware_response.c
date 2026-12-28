#include "firmware_response.h"

#include "crc16.h"

/**
  * @brief  编码一个 ACK/NACK 响应帧
  * @param  type       FIRMWARE_RESPONSE_TYPE_ACK 或 FIRMWARE_RESPONSE_TYPE_NACK
  * @param  seq        分片序号，原样写入响应帧
  * @param  status     ACK 填 0；NACK 填 firmware_nack_reason_t
  * @param  frame      输出缓冲区
  * @param  frame_size 输出缓冲区大小，至少 FIRMWARE_RESPONSE_FRAME_SIZE
  * @retval size_t 成功返回 8；参数非法返回 0
  * @note   本函数只编码，不判断接收是否成功，也不发送数据
  */
size_t firmware_response_encode(firmware_response_type_t type,
                                uint16_t seq,
                                uint8_t status,
                                uint8_t *frame,
                                size_t frame_size)
{
    if (frame == NULL || frame_size < FIRMWARE_RESPONSE_FRAME_SIZE) {
        return 0U;
    }
    if (type != FIRMWARE_RESPONSE_TYPE_ACK &&
        type != FIRMWARE_RESPONSE_TYPE_NACK) {
        return 0U;
    }

    frame[0] = 0xAAU;
    frame[1] = 0x55U;
    frame[2] = (uint8_t)type;
    frame[3] = (uint8_t)(seq & 0xFFU);
    frame[4] = (uint8_t)((seq >> 8) & 0xFFU);
    frame[5] = status;

    /* CRC 覆盖 type + seq_lo + seq_hi + status，共 4 字节 */
    const uint16_t crc = crc16_calc(&frame[2], 4U);
    frame[6] = (uint8_t)(crc & 0xFFU);
    frame[7] = (uint8_t)((crc >> 8) & 0xFFU);

    return FIRMWARE_RESPONSE_FRAME_SIZE;
}
