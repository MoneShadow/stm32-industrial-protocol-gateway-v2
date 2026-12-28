#ifndef FIRMWARE_RESPONSE_H
#define FIRMWARE_RESPONSE_H

#include <stddef.h>
#include <stdint.h>

/*
 * 固件分片响应帧（ACK/NACK）格式，固定 8 字节，小端：
 *
 *   +------+------+------+--------+--------+--------+--------+--------+
 *   | 0xAA | 0x55 | type | seq_lo | seq_hi | status | crc_lo | crc_hi |
 *   +------+------+------+--------+--------+--------+--------+--------+
 *
 * type   : 0x06 = ACK, 0x15 = NACK（ASCII ACK/NAK 控制码）
 * seq    : 16 位分片序号，原样带回，便于上位机匹配
 * status : ACK 固定 0；NACK 填错误原因
 * crc16  : CRC-16/CCITT-FALSE，覆盖 type/seq_lo/seq_hi/status 共 4 字节
 *
 * 本模块只负责编码；不判断接收是否完整、不计算分片 CRC。
 * 是否发 ACK 还是 NACK 由业务层决定。
 *
 * 如果当前分片协议还没有序号，seq 先固定传 0；以后加分片序号时，
 * 响应帧格式不需要改。
 */

#define FIRMWARE_RESPONSE_FRAME_SIZE 8U

typedef enum {
    FIRMWARE_RESPONSE_TYPE_ACK  = 0x06,
    FIRMWARE_RESPONSE_TYPE_NACK = 0x15
} firmware_response_type_t;

typedef enum {
    FIRMWARE_NACK_REASON_NONE       = 0x00,
    FIRMWARE_NACK_REASON_CRC        = 0x01,
    FIRMWARE_NACK_REASON_INCOMPLETE = 0x02,
    FIRMWARE_NACK_REASON_LENGTH     = 0x03,
    FIRMWARE_NACK_REASON_FLASH      = 0x04,
    FIRMWARE_NACK_REASON_STATE      = 0x05,
    FIRMWARE_NACK_REASON_BUSY       = 0x06
} firmware_nack_reason_t;

size_t firmware_response_encode(firmware_response_type_t type,
                                uint16_t seq,
                                uint8_t status,
                                uint8_t *frame,
                                size_t frame_size);

#endif /* FIRMWARE_RESPONSE_H */
