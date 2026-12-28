#ifndef CRC_32
#define CRC_32

#include <stdint.h>
#include <string.h>

/* ==========================================================
 * 参数定义 (以 CRC-32/MPEG-2 为例)
 * ========================================================== */
#define CRC32_POLY_NORMAL  0x04C11DB7u  // 正常表示的多项式
#define CRC32_INIT         0xFFFFFFFFu  // 初始值
#define CRC32_XOROUT       0x00000000u  // 结果异或值

uint32_t crc32_bitwise_update(uint32_t current_crc, const uint8_t *data, size_t len);
uint32_t crc32_bitwise_calc(const uint8_t *data, size_t len);

#endif
