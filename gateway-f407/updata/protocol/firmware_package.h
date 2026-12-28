#ifndef FIRMWARE_PACKAGE_H
#define FIRMWARE_PACKAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * 固件包当前阶段的格式（小端）：
 *
 *   AA 55 | image_size(4 字节) | 分片流...
 *
 * - 没收到 AA 55 之前，所有字节丢弃；
 * - 收到 AA 55 后，接下来 4 字节是固件大小（不含 CRC32 长度），
 *   调用 metadata_update_image_size() 记录到 RAM 里的 g_metadata；
 * - 之后的所有字节写入 image_buffer，供上层做分片解码。
 *
 * 本模块不依赖 UART/DMA，只处理传入的字节块；由 uart_rx 的
 * data handler 调用 firmware_package_feed()。
 *
 * 收到 AA55、收到完整 4 字节固件大小后，通过注册的 event handler
 * 通知上层；ACK 的发送时机由上层决定（例如 size ACK 可以在 staging
 * 预擦除完成后再发）。event handler 在 UART 中断/DMA 回调上下文执行，
 * 只能做置标志等快速操作。
 *
 * EOT 帧固定为 8 字节：
 *   AA 55 04 00 00 00 31 4E
 *
 * 本模块不扫描/过滤 EOT，EOT 帧会和分片流、CRC32 一起写入
 * image_buffer。上层在收完有效固件和整包 CRC32 后，再读 8 字节 EOT，
 * 用 firmware_package_is_eot() 判断；确认收到 EOT 后调用
 * firmware_package_reset() 让本模块回到等待 AA55 的状态。
 *
 * 这样做是因为分片是停等 ACK 的：如果本模块在分片流里边收边暂存
 * 可能的 EOT 前缀，分片尾部一旦和 EOT 前缀相同，就会扣住分片字节，
 * 导致上层解不出完整分片、发不出 ACK，而主机又在等 ACK，形成死锁。
 * 把 EOT 判断放到上层后，分片字节会立即进入 image_buffer，不会卡住。
 */

#define FIRMWARE_PACKAGE_SOF1       0xAAU
#define FIRMWARE_PACKAGE_SOF2       0x55U
#define FIRMWARE_PACKAGE_SIZE_BYTES 4U
#define FIRMWARE_PACKAGE_EOT_TYPE   0x04U
#define FIRMWARE_PACKAGE_EOT_FRAME_SIZE 8U

typedef enum {
    FIRMWARE_PACKAGE_STATE_WAIT_SOF1 = 0,
    FIRMWARE_PACKAGE_STATE_WAIT_SOF2,
    FIRMWARE_PACKAGE_STATE_SIZE,
    FIRMWARE_PACKAGE_STATE_FRAGMENTS
} firmware_package_state_t;

typedef enum {
    FIRMWARE_PACKAGE_EVENT_START = 0,
    FIRMWARE_PACKAGE_EVENT_SIZE
} firmware_package_event_t;

typedef void (*firmware_package_event_handler_t)(
    firmware_package_event_t event, uint32_t value);

void firmware_package_init(void);
void firmware_package_reset(void);
void firmware_package_set_event_handler(
    firmware_package_event_handler_t handler);
void firmware_package_feed(const uint8_t *data, size_t len);
firmware_package_state_t firmware_package_state(void);
bool firmware_package_is_eot(const uint8_t *frame, size_t len);

#endif /* FIRMWARE_PACKAGE_H */
