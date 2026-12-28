#include "firmware_fragment.h"

#include "crc16.h"

#define FIRMWARE_FRAGMENT_MIN_LEN \
    (FIRMWARE_FRAGMENT_HEADER_SIZE + FIRMWARE_FRAGMENT_CRC_SIZE)

/**
  * @brief  解码一个完整的固件包分片，并校验 CRC16
  * @param  data     指向分片起始地址（seq + length + payload + crc16）
  * @param  len      当前可读取的总字节数
  * @param  fragment 解码结果输出
  * @retval firmware_fragment_status_t
  *         FIRMWARE_FRAGMENT_STATUS_OK                解码和 CRC 校验通过
  *         FIRMWARE_FRAGMENT_STATUS_INVALID_ARGUMENT  参数为空
  *         FIRMWARE_FRAGMENT_STATUS_TOO_SHORT         数据不足一个完整分片
  *         FIRMWARE_FRAGMENT_STATUS_PAYLOAD_TOO_LARGE payload 长度超过上限
  *         FIRMWARE_FRAGMENT_STATUS_CRC_MISMATCH      CRC16 不一致
  * @note   payload 指针指向 data 内部，不会拷贝数据；
  *         如果 len 大于 frame_len，多余字节被忽略，调用者用 fragment->frame_len
  *         作为本分片实际消费的长度；
  *         即使后续检查失败，只要 len >= 2，fragment->seq 也会被填充，
  *         方便业务层在 NACK 时带回序号。
  */
firmware_fragment_status_t firmware_fragment_decode(
    const uint8_t *data,
    size_t len,
    firmware_fragment_t *fragment)
{
    if (data == NULL || fragment == NULL) {
        return FIRMWARE_FRAGMENT_STATUS_INVALID_ARGUMENT;
    }

    /* 先清空输出，避免调用者读到旧值。 */
    fragment->seq = 0U;
    fragment->payload = NULL;
    fragment->payload_len = 0U;
    fragment->crc16 = 0U;
    fragment->frame_len = 0U;

    /* 只要收到 2 字节 seq 就先填上，后续 NACK 可以用它带回序号。 */
    if (len >= FIRMWARE_FRAGMENT_SEQ_SIZE) {
        fragment->seq =
            (uint16_t)((uint16_t)data[0] |
                       ((uint16_t)data[1] << 8));
    }

    if (len < FIRMWARE_FRAGMENT_MIN_LEN) {
        return FIRMWARE_FRAGMENT_STATUS_TOO_SHORT;
    }

    const uint16_t seq = fragment->seq;

    /* 4 字节 length，little-endian */
    const uint32_t payload_len =
        (uint32_t)data[2] |
        ((uint32_t)data[3] << 8) |
        ((uint32_t)data[4] << 16) |
        ((uint32_t)data[5] << 24);

    if (payload_len > (uint32_t)FIRMWARE_FRAGMENT_MAX_PAYLOAD) {
        return FIRMWARE_FRAGMENT_STATUS_PAYLOAD_TOO_LARGE;
    }

    const uint32_t frame_len =
        (uint32_t)FIRMWARE_FRAGMENT_HEADER_SIZE +
        payload_len +
        (uint32_t)FIRMWARE_FRAGMENT_CRC_SIZE;

    if ((size_t)frame_len > len) {
        return FIRMWARE_FRAGMENT_STATUS_TOO_SHORT;
    }

    const size_t crc_offset = (size_t)FIRMWARE_FRAGMENT_HEADER_SIZE + payload_len;
    const uint16_t expected_crc =
        (uint16_t)((uint16_t)data[crc_offset] |
                   ((uint16_t)data[crc_offset + 1U] << 8));

#if FIRMWARE_FRAGMENT_CRC_INCLUDE_HEADER
    const crc16_status_t crc_status =
        crc16_verify(data,
                     (size_t)FIRMWARE_FRAGMENT_HEADER_SIZE + payload_len,
                     expected_crc);
#else
    const crc16_status_t crc_status =
        crc16_verify(data + FIRMWARE_FRAGMENT_HEADER_SIZE,
                     payload_len,
                     expected_crc);
#endif

    if (crc_status == CRC16_STATUS_INVALID_ARGUMENT) {
        return FIRMWARE_FRAGMENT_STATUS_INVALID_ARGUMENT;
    }
    if (crc_status != CRC16_STATUS_OK) {
        return FIRMWARE_FRAGMENT_STATUS_CRC_MISMATCH;
    }

    fragment->seq = seq;
    fragment->payload = data + FIRMWARE_FRAGMENT_HEADER_SIZE;
    fragment->payload_len = payload_len;
    fragment->crc16 = expected_crc;
    fragment->frame_len = frame_len;

    return FIRMWARE_FRAGMENT_STATUS_OK;
}
