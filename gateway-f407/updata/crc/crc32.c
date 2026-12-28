#include <stdio.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "crc32.h"

/**
  * @brief  流式/增量更新 CRC32（逐位实现）
  * @note   用于分片接收场景。内部不进行最终的 XorOut 处理，需在接收完所有数据后单独异或。
  * @param  current_crc 上一轮的 CRC 状态。如果是第一次调用，请传入 CRC32_INIT (0xFFFFFFFF)
  * @param  data 指向当前接收到的数据分片缓冲区的指针
  * @param  len  当前数据分片的长度（字节数）
  * @retval 更新后的 CRC 寄存器状态（未做最终 XorOut 处理的原始值）
  */
uint32_t crc32_bitwise_update(uint32_t current_crc, const uint8_t *data, size_t len)
{
    uint32_t crc = current_crc;

    for (size_t i = 0; i < len; i++) {
        // 1. 把新字节空投到最高位
        crc ^= (uint32_t)data[i] << 24; 

        // 2. 针对这 8 个 bit，依次进行长除法运算
        for (int bit = 0; bit < 8; bit++) {
            if (crc & 0x80000000u) {    // 判断最高位是否为 1
                crc = (crc << 1) ^ CRC32_POLY_NORMAL;
            } else {
                crc <<= 1;
            }
        }
    }
    return crc;
}

/**
  * @brief  一次性计算连续数据的 CRC32（逐位实现）
  * @note   适用于内存中已有完整数据流的情况。内部已包含最终的 XorOut 处理。
  * @param  data 指向完整数据缓冲区的指针
  * @param  len  数据总长度（字节数）
  * @retval 最终计算完毕的 CRC32 校验值
  */
uint32_t crc32_bitwise_calc(const uint8_t *data, size_t len)
{
    uint32_t crc = crc32_bitwise_update(CRC32_INIT, data, len);
    return crc ^ CRC32_XOROUT;
}