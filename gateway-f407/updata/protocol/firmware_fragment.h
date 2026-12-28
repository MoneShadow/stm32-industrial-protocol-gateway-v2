#ifndef FIRMWARE_FRAGMENT_H
#define FIRMWARE_FRAGMENT_H

#include <stddef.h>
#include <stdint.h>

/*
 * 固件包分片格式（小端）：
 *
 *   +------+--------+------------------+--------+
 *   | seq  | length |     payload      | crc16  |
 *   | 2 字节| 4 字节 |   length 字节    | 2 字节 |
 *   +------+--------+------------------+--------+
 *
 * seq    : 分片序号，little-endian uint16
 * length : 本分片 payload 的字节数，little-endian uint32
 * payload: 固件数据
 * crc16  : 本分片 CRC16，little-endian uint16
 *
 * 默认 CRC16 只覆盖 payload；如果上位机把 seq + length 也纳入 CRC，
 * 把 FIRMWARE_FRAGMENT_CRC_INCLUDE_HEADER 定义为 1。
 *
 * 本模块只解析内存里的一个完整分片，不读 image_buffer，也不依赖
 * UART/Flash。业务层先读缓存，再把分片指针和长度传进来。
 *
 * 即使后续检查失败，只要收到了前 2 字节 seq，fragment->seq 也会被填充，
 * 方便业务层在 NACK 时带回序号；payload/payload_len/frame_len 仅在返回
 * FIRMWARE_FRAGMENT_STATUS_OK 时有效。
 */

#ifndef FIRMWARE_FRAGMENT_MAX_PAYLOAD
#define FIRMWARE_FRAGMENT_MAX_PAYLOAD 1024U
#endif

#ifndef FIRMWARE_FRAGMENT_CRC_INCLUDE_HEADER
#define FIRMWARE_FRAGMENT_CRC_INCLUDE_HEADER 0
#endif

#define FIRMWARE_FRAGMENT_SEQ_SIZE    2U
#define FIRMWARE_FRAGMENT_LENGTH_SIZE 4U
#define FIRMWARE_FRAGMENT_HEADER_SIZE \
    (FIRMWARE_FRAGMENT_SEQ_SIZE + FIRMWARE_FRAGMENT_LENGTH_SIZE)
#define FIRMWARE_FRAGMENT_CRC_SIZE    2U

typedef enum {
    FIRMWARE_FRAGMENT_STATUS_OK = 0,
    FIRMWARE_FRAGMENT_STATUS_INVALID_ARGUMENT,
    FIRMWARE_FRAGMENT_STATUS_TOO_SHORT,
    FIRMWARE_FRAGMENT_STATUS_PAYLOAD_TOO_LARGE,
    FIRMWARE_FRAGMENT_STATUS_CRC_MISMATCH
} firmware_fragment_status_t;

typedef struct {
    uint16_t seq;             /* 分片序号 */
    const uint8_t *payload;   /* 指向输入缓冲区内部的 payload，不拷贝 */
    uint32_t payload_len;
    uint16_t crc16;           /* 分片里携带的 CRC16 */
    uint32_t frame_len;       /* 2 + 4 + payload_len + 2 */
} firmware_fragment_t;

firmware_fragment_status_t firmware_fragment_decode(
    const uint8_t *data,
    size_t len,
    firmware_fragment_t *fragment);

#endif /* FIRMWARE_FRAGMENT_H */
