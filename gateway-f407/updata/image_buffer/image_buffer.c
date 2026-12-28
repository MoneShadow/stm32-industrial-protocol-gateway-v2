#include "image_buffer.h"

#include <string.h>

#if (IMAGE_BUFFER_SIZE < 2U) || \
    ((IMAGE_BUFFER_SIZE & (IMAGE_BUFFER_SIZE - 1U)) != 0U)
#error "IMAGE_BUFFER_SIZE must be a power of two and at least 2"
#endif

#define IMAGE_BUFFER_MASK (IMAGE_BUFFER_SIZE - 1U)

/*
 * 单核 Cortex-M 上，生产者写缓冲、再更新 head；消费者读 tail、再读数据。
 * 用编译器屏障防止编译器把 memcpy 和 head/tail 的更新重排。
 */
#if defined(__GNUC__)
#define IMAGE_BUFFER_COMPILER_BARRIER() __asm volatile("" ::: "memory")
#else
#define IMAGE_BUFFER_COMPILER_BARRIER() do { } while (0)
#endif

static uint8_t s_buffer[IMAGE_BUFFER_SIZE]; /* 环形缓冲区数据区 */
static volatile uint32_t s_head;             /* 生产者写指针 */
static volatile uint32_t s_tail;             /* 消费者读指针 */
static volatile uint32_t s_dropped;          /* 因缓冲区满丢弃的累计字节数 */

/**
  * @brief  初始化 UART RX 环形缓冲区
  * @note   必须在 UART 接收启动前调用，此时不应有生产者/消费者并发访问
  * @retval void
  */
void image_buffer_init(void)
{
    s_head = 0U;
    s_tail = 0U;
    s_dropped = 0U;
}

/**
  * @brief  向环形缓冲区写入一段数据
  * @param  data 要写入的数据指针
  * @param  len  要写入的字节数
  * @retval size_t 实际写入的字节数；缓冲区满时可能小于 len
  * @note   只能在生产者上下文（UART 中断或 DMA 回调）调用；
  *         缓冲区满时只写入能放下的部分，剩余字节计入 dropped 计数
  */
size_t image_buffer_write(const uint8_t *data, size_t len)
{
    if (data == NULL || len == 0U) {
        return 0U;
    }

    const uint32_t head = s_head;
    const uint32_t tail = s_tail;
    const uint32_t used = (head - tail) & IMAGE_BUFFER_MASK;
    const uint32_t free = IMAGE_BUFFER_CAPACITY - used;
    const size_t to_write = (len > (size_t)free) ? (size_t)free : len;

    if (to_write > 0U) {
        size_t first = IMAGE_BUFFER_SIZE - (size_t)head;
        if (first > to_write) {
            first = to_write;
        }

        memcpy(&s_buffer[head], data, first);
        if (to_write > first) {
            memcpy(&s_buffer[0], data + first, to_write - first);
        }

        /* 先保证数据写入，再发布新的 head。 */
        IMAGE_BUFFER_COMPILER_BARRIER();
        s_head = (head + (uint32_t)to_write) & IMAGE_BUFFER_MASK;
    }

    if (to_write < len) {
        s_dropped += (uint32_t)(len - to_write);
    }

    return to_write;
}

/**
  * @brief  向环形缓冲区写入一个字节
  * @param  byte 要写入的字节
  * @retval bool true: 写入成功; false: 缓冲区已满
  * @note   只能在生产者上下文（UART 中断或 DMA 回调）调用
  */
bool image_buffer_put(uint8_t byte)
{
    return (image_buffer_write(&byte, 1U) == 1U);
}

/**
  * @brief  从环形缓冲区读取数据
  * @param  data 接收数据的缓冲区
  * @param  len  最多读取的字节数
  * @retval size_t 实际读取的字节数；无数据时返回 0
  * @note   只能在消费者上下文（主循环）调用
  */
size_t image_buffer_read(uint8_t *data, size_t len)
{
    if (data == NULL || len == 0U) {
        return 0U;
    }

    const uint32_t tail = s_tail;
    const uint32_t head = s_head;
    const uint32_t available = (head - tail) & IMAGE_BUFFER_MASK;
    const size_t to_read =
        (len > (size_t)available) ? (size_t)available : len;

    if (to_read > 0U) {
        size_t first = IMAGE_BUFFER_SIZE - (size_t)tail;
        if (first > to_read) {
            first = to_read;
        }

        memcpy(data, &s_buffer[tail], first);
        if (to_read > first) {
            memcpy(data + first, &s_buffer[0], to_read - first);
        }

        /* 先读完数据，再释放空间。 */
        IMAGE_BUFFER_COMPILER_BARRIER();
        s_tail = (tail + (uint32_t)to_read) & IMAGE_BUFFER_MASK;
    }

    return to_read;
}

/**
  * @brief  获取环形缓冲区当前可读的字节数
  * @retval size_t 可读字节数
  */
size_t image_buffer_available(void)
{
    const uint32_t head = s_head;
    const uint32_t tail = s_tail;
    return (size_t)((head - tail) & IMAGE_BUFFER_MASK);
}

/**
  * @brief  获取环形缓冲区当前剩余可写空间
  * @retval size_t 剩余可写字节数
  */
size_t image_buffer_free(void)
{
    return (size_t)(IMAGE_BUFFER_CAPACITY - image_buffer_available());
}

/**
  * @brief  判断环形缓冲区是否为空
  * @retval bool true: 空; false: 非空
  */
bool image_buffer_is_empty(void)
{
    return (image_buffer_available() == 0U);
}

/**
  * @brief  判断环形缓冲区是否已满
  * @retval bool true: 满; false: 未满
  */
bool image_buffer_is_full(void)
{
    return (image_buffer_available() == (size_t)IMAGE_BUFFER_CAPACITY);
}

/**
  * @brief  获取因缓冲区满而丢弃的累计字节数
  * @retval uint32_t 累计丢弃的字节数
  */
uint32_t image_buffer_dropped(void)
{
    return s_dropped;
}

/**
  * @brief  丢弃环形缓冲区中所有未读数据
  * @note   只能在消费者上下文（主循环）调用
  * @retval void
  */
void image_buffer_flush(void)
{
    s_tail = s_head;
}
