#ifndef CRC16_H
#define CRC16_H

#include <stddef.h>
#include <stdint.h>

/*
 * CRC-16/CCITT-FALSE：
 *   polynomial : 0x1021
 *   init       : 0xFFFF
 *   refin      : false
 *   refout     : false
 *   xorout     : 0x0000
 *   check      : "123456789" -> 0x29B1
 *
 * 上位机必须使用完全相同的参数，否则校验结果会不一致。
 *
 * 本模块只做纯计算/校验，不读 image_buffer、不碰 UART/Flash。
 * 由业务层读取一个完整的固件分片后，把分片指针、长度和上位机下发的
 * CRC16 一起传进来。
 */

typedef enum {
    CRC16_STATUS_OK = 0,
    CRC16_STATUS_MISMATCH,
    CRC16_STATUS_INVALID_ARGUMENT
} crc16_status_t;

uint16_t crc16_update(uint16_t current_crc, const uint8_t *data, size_t len);
uint16_t crc16_calc(const uint8_t *data, size_t len);
crc16_status_t crc16_verify(const uint8_t *data, size_t len, uint16_t expected_crc);

#endif /* CRC16_H */
