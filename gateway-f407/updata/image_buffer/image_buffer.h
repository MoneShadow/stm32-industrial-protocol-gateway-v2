#ifndef IMAGE_BUFFER_H
#define IMAGE_BUFFER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * 通用 UART RX 单生产者/单消费者环形缓冲区。
 *
 * 生产者：USART RX 中断或 DMA 回调，只调用 image_buffer_write()/put()。
 * 消费者：主循环，只调用 image_buffer_read()/available()/flush()。
 *
 * 模块名和文件名统一为 image_buffer。
 *
 * 各函数的详细说明见 image_buffer.c。
 */

#ifndef IMAGE_BUFFER_SIZE
#define IMAGE_BUFFER_SIZE 4096U
#endif

/* 环形缓冲区牺牲一个字节用于区分空/满，因此实际可存容量是 SIZE - 1。 */
#define IMAGE_BUFFER_CAPACITY (IMAGE_BUFFER_SIZE - 1U)

/* Public API */
void image_buffer_init(void);

size_t image_buffer_write(const uint8_t *data, size_t len);
bool image_buffer_put(uint8_t byte);

size_t image_buffer_read(uint8_t *data, size_t len);
size_t image_buffer_available(void);
size_t image_buffer_free(void);
bool image_buffer_is_empty(void);
bool image_buffer_is_full(void);

uint32_t image_buffer_dropped(void);
void image_buffer_flush(void);

#endif /* IMAGE_BUFFER_H */
