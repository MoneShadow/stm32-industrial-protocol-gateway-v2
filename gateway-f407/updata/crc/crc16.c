#include "crc16.h"

#define CRC16_POLY    0x1021U
#define CRC16_INIT    0xFFFFU
#define CRC16_XOROUT  0x0000U

/**
  * @brief  增量更新 CRC-16/CCITT-FALSE 的中间值
  * @param  current_crc 上一轮的 CRC 中间值；第一次调用传 CRC16_INIT (0xFFFF)
  * @param  data        当前分片数据指针
  * @param  len         当前分片长度
  * @retval uint16_t    更新后的 CRC 中间值（未做最终 XOROUT）
  * @note   适用于分多次拿到同一段数据的场景；一次拿到完整分片可直接用 crc16_calc()
  */
uint16_t crc16_update(uint16_t current_crc, const uint8_t *data, size_t len)
{
    uint16_t crc = current_crc;

    if (data == NULL || len == 0U) {
        return crc;
    }

    for (size_t i = 0U; i < len; ++i) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);

        for (uint8_t bit = 0U; bit < 8U; ++bit) {
            if ((crc & 0x8000U) != 0U) {
                crc = (uint16_t)((crc << 1) ^ CRC16_POLY);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }

    return crc;
}

/**
  * @brief  计算一段数据的 CRC-16/CCITT-FALSE
  * @param  data 数据指针
  * @param  len  数据长度
  * @retval uint16_t 最终 CRC16 值（已做 XOROUT）
  * @note   空数据返回 CRC16_INIT ^ CRC16_XOROUT = 0xFFFF
  */
uint16_t crc16_calc(const uint8_t *data, size_t len)
{
    return (uint16_t)(crc16_update(CRC16_INIT, data, len) ^ CRC16_XOROUT);
}

/**
  * @brief  校验一个固件分片的 CRC16
  * @param  data         固件分片指针（由业务层从缓存读出后传入）
  * @param  len          固件分片长度
  * @param  expected_crc 上位机下发的 CRC16
  * @retval crc16_status_t
  *         CRC16_STATUS_OK               校验通过
  *         CRC16_STATUS_MISMATCH         校验失败
  *         CRC16_STATUS_INVALID_ARGUMENT 参数非法（data 为空但 len 非 0）
  * @note   本函数不读 image_buffer，不依赖 UART/Flash，由调用者传入数据
  */
crc16_status_t crc16_verify(const uint8_t *data, size_t len, uint16_t expected_crc)
{
    if (data == NULL && len != 0U) {
        return CRC16_STATUS_INVALID_ARGUMENT;
    }

    return (crc16_calc(data, len) == expected_crc) ? CRC16_STATUS_OK
                                                   : CRC16_STATUS_MISMATCH;
}
