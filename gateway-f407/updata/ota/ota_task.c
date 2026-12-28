#include "ota_task.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "stm32f4xx_hal.h"

#include "usart.h"
#include "crc32.h"
#include "firmware_fragment.h"
#include "firmware_package.h"
#include "firmware_response_hal.h"
#include "image_buffer.h"
#include "memory.h"
#include "metadata.h"
#include "uart_rx.h"
#include "w25q64.h"

#ifndef OTA_UART_HANDLE
#define OTA_UART_HANDLE (&huart1)
#endif

#ifndef OTA_STAGING_BASE
#define OTA_STAGING_BASE 0x000000U
#endif

#ifndef APP_SIZE_ADDR
#error "APP_SIZE_ADDR must be defined for image_size validation"
#endif

#if defined(APP_SLOT_A)
#define OTA_NEXT_RUN 2U
#elif defined(APP_SLOT_B)
#define OTA_NEXT_RUN 1U
#else
#error "APP_SLOT_A or APP_SLOT_B must be defined"
#endif

#define OTA_STAGING_SECTOR_SIZE 4096U
#define OTA_STAGING_PAGE_SIZE   256U

#define OTA_EVENT_START 0x01U
#define OTA_EVENT_SIZE  0x02U

#define OTA_FRAME_BUFFER_SIZE \
    (FIRMWARE_FRAGMENT_HEADER_SIZE + FIRMWARE_FRAGMENT_MAX_PAYLOAD + \
     FIRMWARE_FRAGMENT_CRC_SIZE)

#define OTA_QUERY_TOKEN "QMETA"
#define OTA_QUERY_TOKEN_LEN (sizeof(OTA_QUERY_TOKEN) - 1U)
#define OTA_QUERY_RESPONSE_SIZE 192U

typedef enum {
    OTA_STATE_IDLE = 0,
    OTA_STATE_WAIT_SIZE,
    OTA_STATE_ERASING,
    OTA_STATE_ERASE_WAIT,
    OTA_STATE_RECEIVING,
    OTA_STATE_READ_PACKAGE_CRC,
    OTA_STATE_READ_EOT,
    OTA_STATE_WRITE_METADATA,
    OTA_STATE_ERROR
} ota_state_t;

static bool s_initialized;
static ota_state_t s_state;

/* UART 回调只置事件标志，真正的 ACK/擦除/写 Flash 都在 ota_task 里做 */
static volatile uint8_t s_events;
static volatile uint32_t s_event_size;

/* 串口分区查询：UART 回调只置位，真正的读取/应答在 ota_task 里做 */
static volatile bool s_query_pending;
static uint8_t s_query_match;

static uint32_t s_image_size;
static uint32_t s_remaining;
static uint32_t s_written;
static uint32_t s_crc_state;
static uint32_t s_package_crc_value;
static bool s_package_crc_ok;

static uint32_t s_erase_offset;
static uint32_t s_erase_end;

static bool s_last_seq_valid;
static uint16_t s_last_seq;

static uint8_t s_frame_buffer[OTA_FRAME_BUFFER_SIZE];
static size_t s_frame_fill;
static size_t s_frame_expected;

static uint8_t s_package_crc_bytes[4];
static size_t s_package_crc_fill;
static uint8_t s_eot_bytes[FIRMWARE_PACKAGE_EOT_FRAME_SIZE];
static size_t s_eot_fill;

/**
  * @brief  读取当前运行分区和 metadata
  * @param  info 输出信息
  * @retval bool true: 参数有效；false: info 为空
  * @note   当前运行分区优先由 SCB->VTOR 判断，异常时回退到编译时 APP_SLOT；
  *         metadata 通过原有的 metadata_read() 读取。
  */
bool ota_get_running_info(ota_running_info_t *info)
{
    metadata_info_t metadata;
    metadata_status_t status;
    uint32_t running = OTA_PARTITION_UNKNOWN;

    if (info == NULL) {
        return false;
    }

    const uint32_t vtor = SCB->VTOR;
    if ((vtor >= APP1_FLASH_START) && (vtor < APP1_FLASH_END)) {
        running = OTA_PARTITION_APP1;
    } else if ((vtor >= APP2_FLASH_START) && (vtor < APP2_FLASH_END)) {
        running = OTA_PARTITION_APP2;
    }

#if defined(APP_SLOT_A)
    if (running == OTA_PARTITION_UNKNOWN) {
        running = OTA_PARTITION_APP1;
    }
#elif defined(APP_SLOT_B)
    if (running == OTA_PARTITION_UNKNOWN) {
        running = OTA_PARTITION_APP2;
    }
#endif

    info->running_partition = running;
    info->image_size = 0U;
    info->image_crc32 = 0U;
    info->firmware_version = 0U;
    info->ota_flag = 0U;
    info->next_run = 0U;
    info->metadata_valid = 0U;

    status = metadata_read(&metadata);
    if (status == METADATA_STATUS_OK) {
        info->image_size = metadata.image_size;
        info->image_crc32 = metadata.image_crc32;
        info->firmware_version = metadata.firmware_version;
        info->ota_flag = metadata.OTA_Flag;
        info->next_run = metadata.next_run;
        info->metadata_valid = 1U;
    }

    return true;
}

/**
  * @brief  检测 ASCII 查询命令 "QMETA"
  * @param  data UART 收到的数据
  * @param  len  数据长度
  * @retval void
  * @note   在 UART 中断/DMA 回调上下文执行；只记录匹配状态和待处理标志。
  */
static void ota_query_feed(const uint8_t *data, size_t len)
{
    for (size_t i = 0U; i < len; ++i) {
        const uint8_t ch = data[i];
        if (ch == (uint8_t)OTA_QUERY_TOKEN[s_query_match]) {
            s_query_match++;
            if (s_query_match >= OTA_QUERY_TOKEN_LEN) {
                s_query_match = 0U;
                s_query_pending = true;
            }
        } else {
            s_query_match =
                (ch == (uint8_t)OTA_QUERY_TOKEN[0]) ? 1U : 0U;
        }
    }
}

/**
  * @brief  OTA 串口数据统一入口
  * @param  data UART 收到的数据
  * @param  len  数据长度
  * @retval void
  * @note   查询命令不含 AA55，固件包解析器会忽略它；OTA 数据仍原样交给包解析器。
  */
static void ota_uart_data_handler(const uint8_t *data, size_t len)
{
    ota_query_feed(data, len);
    firmware_package_feed(data, len);
}

/**
  * @brief  OTA 事件回调，在 UART 中断/DMA 回调上下文执行
  * @param  event 事件类型
  * @param  value START/SIZE 附带值，SIZE 时为固件大小
  * @retval void
  */
static void ota_package_event_handler(firmware_package_event_t event,
                                      uint32_t value)
{
    switch (event) {
        case FIRMWARE_PACKAGE_EVENT_START:
            s_events |= OTA_EVENT_START;
            break;

        case FIRMWARE_PACKAGE_EVENT_SIZE:
            s_event_size = value;
            s_events |= OTA_EVENT_SIZE;
            break;

        default:
            break;
    }
}

/**
  * @brief  取出并清空当前累积的 OTA 事件
  * @param  size_value 输出 SIZE 事件附带的大小
  * @retval uint8_t 事件位图
  */
static uint8_t ota_take_events(uint32_t *size_value)
{
    const uint32_t primask = __get_PRIMASK();

    __disable_irq();
    const uint8_t events = s_events;
    *size_value = s_event_size;
    s_events = 0U;
    __set_PRIMASK(primask);

    return events;
}

/**
  * @brief  复位单个固件包的运行状态
  * @retval void
  * @note   不修改 event handler 注册关系
  */
static void ota_reset_package_runtime(void)
{
    s_image_size = 0U;
    s_remaining = 0U;
    s_written = 0U;
    s_crc_state = CRC32_INIT;
    s_package_crc_value = 0U;
    s_package_crc_ok = false;
    s_erase_offset = 0U;
    s_erase_end = 0U;
    s_last_seq_valid = false;
    s_last_seq = 0U;
    s_frame_fill = 0U;
    s_frame_expected = 0U;
    s_package_crc_fill = 0U;
    s_eot_fill = 0U;
}

/**
  * @brief  通过 OTA 串口打印一行日志
  * @param  message 以 '\0' 结尾的字符串
  * @retval void
  */
static void ota_log(const char *message)
{
    const size_t length = strlen(message);

    (void)HAL_UART_Transmit(OTA_UART_HANDLE,
                            (uint8_t *)message,
                            (uint16_t)length,
                            1000U);
}

/**
  * @brief  通过 OTA 串口回复当前运行分区和 metadata
  * @retval void
  * @note   只在 OTA 空闲时由 ota_task() 调用；查询命令本身不回复 ACK/NACK。
  */
static void ota_send_running_info(void)
{
    ota_running_info_t info;
    char response[OTA_QUERY_RESPONSE_SIZE];
    int length;

    if (!ota_get_running_info(&info)) {
        return;
    }

    length = snprintf(response, sizeof(response),
        "QMETA running=%lu next_run=%lu ota_flag=%lu image_size=%lu "
        "image_crc32=0x%08lX version=%lu meta_ok=%u\r\n",
        (unsigned long)info.running_partition,
        (unsigned long)info.next_run,
        (unsigned long)info.ota_flag,
        (unsigned long)info.image_size,
        (unsigned long)info.image_crc32,
        (unsigned long)info.firmware_version,
        (unsigned int)info.metadata_valid);

    if (length > 0) {
        ota_log(response);
    }
}

/**
  * @brief  发送 NACK 并中止当前固件包，回到等待 AA55 状态
  * @param  reason NACK 原因
  * @param  seq 分片序号；包级错误传 0
  * @retval void
  */
static void ota_abort_with_nack(firmware_nack_reason_t reason, uint16_t seq)
{
    (void)firmware_response_nack(OTA_UART_HANDLE, seq, reason);
    ota_reset_package_runtime();
    firmware_package_init();
    s_state = OTA_STATE_IDLE;
}

/**
  * @brief  把有效固件 payload 分页写入外挂 Flash staging 区
  * @param  offset 相对 staging 基地址的偏移
  * @param  data 数据
  * @param  len 数据长度
  * @retval bool true: 写入成功; false: 写失败
  * @note   调用前 staging 对应区域已预擦除；按 256 字节页边界拆分
  */
static bool ota_write_payload(uint32_t offset,
                              const uint8_t *data,
                              size_t len)
{
    uint32_t address = OTA_STAGING_BASE + offset;

    while (len > 0U) {
        const uint32_t page_left =
            OTA_STAGING_PAGE_SIZE -
            (address & (OTA_STAGING_PAGE_SIZE - 1U));
        const size_t chunk = (len < page_left) ? len : page_left;

        if (W25Q64_Page_Program(address,
                                (uint8_t *)data,
                                (uint16_t)chunk) != EXFLASH_STATUS_OK) {
            return false;
        }

        address += (uint32_t)chunk;
        data += chunk;
        len -= chunk;
    }

    return true;
}

/**
  * @brief  处理一个完整的固件分片
  * @retval void
  * @note   分片帧可能跨多次 image_buffer 读取，函数内部用 s_frame_buffer 拼帧；
  *         校验成功后写 staging、累计 CRC32、回 ACK
  */
static void ota_receive_one_fragment(void)
{
    if (s_frame_expected == 0U) {
        if (s_frame_fill < FIRMWARE_FRAGMENT_HEADER_SIZE) {
            const size_t need =
                (size_t)FIRMWARE_FRAGMENT_HEADER_SIZE - s_frame_fill;
            s_frame_fill += image_buffer_read(
                &s_frame_buffer[s_frame_fill], need);
            if (s_frame_fill < FIRMWARE_FRAGMENT_HEADER_SIZE) {
                return;
            }
        }

        const uint32_t payload_len =
            (uint32_t)s_frame_buffer[2] |
            ((uint32_t)s_frame_buffer[3] << 8) |
            ((uint32_t)s_frame_buffer[4] << 16) |
            ((uint32_t)s_frame_buffer[5] << 24);
        const uint16_t seq =
            (uint16_t)((uint16_t)s_frame_buffer[0] |
                       ((uint16_t)s_frame_buffer[1] << 8));

        if (payload_len > FIRMWARE_FRAGMENT_MAX_PAYLOAD) {
            ota_abort_with_nack(FIRMWARE_NACK_REASON_LENGTH, seq);
            return;
        }

        s_frame_expected =
            (size_t)FIRMWARE_FRAGMENT_HEADER_SIZE +
            (size_t)payload_len +
            (size_t)FIRMWARE_FRAGMENT_CRC_SIZE;
    }

    if (s_frame_fill < s_frame_expected) {
        const size_t need = s_frame_expected - s_frame_fill;
        s_frame_fill += image_buffer_read(
            &s_frame_buffer[s_frame_fill], need);
        if (s_frame_fill < s_frame_expected) {
            return;
        }
    }

    firmware_fragment_t fragment;
    const firmware_fragment_status_t status =
        firmware_fragment_decode(s_frame_buffer, s_frame_expected, &fragment);

    s_frame_fill = 0U;
    s_frame_expected = 0U;

    switch (status) {
        case FIRMWARE_FRAGMENT_STATUS_OK:
            if (fragment.payload_len == 0U) {
                (void)firmware_response_nack(OTA_UART_HANDLE,
                                             fragment.seq,
                                             FIRMWARE_NACK_REASON_LENGTH);
                return;
            }

            /* ACK 丢失导致上位机重发上一片时，直接重发 ACK，不重复写 Flash */
            if (s_last_seq_valid && fragment.seq == s_last_seq) {
                (void)firmware_response_ack(OTA_UART_HANDLE, fragment.seq);
                return;
            }

            if (fragment.payload_len > s_remaining) {
                ota_abort_with_nack(FIRMWARE_NACK_REASON_LENGTH,
                                    fragment.seq);
                return;
            }

            if (!ota_write_payload(s_written,
                                   fragment.payload,
                                   fragment.payload_len)) {
                ota_abort_with_nack(FIRMWARE_NACK_REASON_FLASH,
                                    fragment.seq);
                return;
            }

            s_crc_state = crc32_bitwise_update(s_crc_state,
                                               fragment.payload,
                                               fragment.payload_len);
            s_written += fragment.payload_len;
            s_remaining -= fragment.payload_len;
            s_last_seq = fragment.seq;
            s_last_seq_valid = true;

            (void)firmware_response_ack(OTA_UART_HANDLE, fragment.seq);

            if (s_remaining == 0U) {
                s_state = OTA_STATE_READ_PACKAGE_CRC;
            }
            return;

        case FIRMWARE_FRAGMENT_STATUS_CRC_MISMATCH:
            (void)firmware_response_nack(OTA_UART_HANDLE,
                                         fragment.seq,
                                         FIRMWARE_NACK_REASON_CRC);
            return;

        case FIRMWARE_FRAGMENT_STATUS_TOO_SHORT:
            ota_abort_with_nack(FIRMWARE_NACK_REASON_INCOMPLETE,
                                fragment.seq);
            return;

        case FIRMWARE_FRAGMENT_STATUS_PAYLOAD_TOO_LARGE:
            ota_abort_with_nack(FIRMWARE_NACK_REASON_LENGTH,
                                fragment.seq);
            return;

        case FIRMWARE_FRAGMENT_STATUS_INVALID_ARGUMENT:
        default:
            ota_abort_with_nack(FIRMWARE_NACK_REASON_STATE,
                                fragment.seq);
            return;
    }
}

/**
  * @brief  处理固件大小事件，校验并开始 staging 预擦除
  * @param  size 固件大小
  * @retval void
  */
static void ota_handle_size(uint32_t size)
{
    if (size == 0U || size > (uint32_t)APP_SIZE_ADDR) {
        ota_abort_with_nack(FIRMWARE_NACK_REASON_LENGTH, 0U);
        return;
    }

    s_image_size = size;
    s_remaining = size;
    s_written = 0U;
    s_crc_state = CRC32_INIT;
    s_package_crc_value = 0U;
    s_package_crc_ok = false;
    s_erase_offset = 0U;
    s_erase_end =
        (size + OTA_STAGING_SECTOR_SIZE - 1U) &
        ~(OTA_STAGING_SECTOR_SIZE - 1U);
    s_last_seq_valid = false;
    s_last_seq = 0U;
    s_frame_fill = 0U;
    s_frame_expected = 0U;
    s_package_crc_fill = 0U;
    s_eot_fill = 0U;

    s_state = OTA_STATE_ERASING;
}

/**
  * @brief  处理当前缓存中的整包 CRC32，并决定后续流程
  * @retval void
  */
static void ota_read_package_crc(void)
{
    const size_t need = sizeof(s_package_crc_bytes) - s_package_crc_fill;
    s_package_crc_fill += image_buffer_read(
        &s_package_crc_bytes[s_package_crc_fill], need);

    if (s_package_crc_fill < sizeof(s_package_crc_bytes)) {
        return;
    }

    const uint32_t received =
        (uint32_t)s_package_crc_bytes[0] |
        ((uint32_t)s_package_crc_bytes[1] << 8) |
        ((uint32_t)s_package_crc_bytes[2] << 16) |
        ((uint32_t)s_package_crc_bytes[3] << 24);
    const uint32_t calculated = s_crc_state ^ CRC32_XOROUT;

    if (received == calculated) {
        s_package_crc_value = received;
        s_package_crc_ok = true;
    } else {
        (void)firmware_response_nack(OTA_UART_HANDLE,
                                     0U,
                                     FIRMWARE_NACK_REASON_CRC);
    }

    s_state = OTA_STATE_READ_EOT;
}

/**
  * @brief  处理 EOT 帧，确认收到后复位固件包状态机
  * @retval void
  * @note   CRC32 已读完后，缓存里跟着的就是 8 字节 EOT 帧；
  *         EOT 不回复任何数据
  */
static void ota_read_eot(void)
{
    const size_t need = sizeof(s_eot_bytes) - s_eot_fill;
    s_eot_fill += image_buffer_read(&s_eot_bytes[s_eot_fill], need);

    if (s_eot_fill < sizeof(s_eot_bytes)) {
        return;
    }

    const bool eot_valid =
        firmware_package_is_eot(s_eot_bytes, sizeof(s_eot_bytes));

    firmware_package_reset();

    if (eot_valid && s_package_crc_ok) {
        s_state = OTA_STATE_WRITE_METADATA;
    } else {
        ota_reset_package_runtime();
        s_state = OTA_STATE_IDLE;
    }
}

/**
  * @brief  成功路径：写 metadata、打印日志并复位
  * @retval void
  */
static void ota_finish_success(void)
{
    /* 等最后一页外挂 Flash 编程完成，再写 metadata 并复位 */
    if (W25Q64_WaitReady() != EXFLASH_STATUS_OK) {
        ota_log("OTA flash wait failed\r\n");
        ota_reset_package_runtime();
        s_state = OTA_STATE_IDLE;
        return;
    }

    g_metadata.image_size = s_image_size;
    g_metadata.image_crc32 = s_package_crc_value;
    g_metadata.firmware_version = 0U;
    g_metadata.OTA_Flag = METADATA_OTA_FLAG_PENDING;
    g_metadata.next_run = OTA_NEXT_RUN;

    if (metadata_write(&g_metadata) != METADATA_STATUS_OK) {
        ota_log("OTA metadata write failed\r\n");
        ota_reset_package_runtime();
        s_state = OTA_STATE_IDLE;
        return;
    }

    /* 数据已经收完，日志用同一个串口发送，不再接收新数据 */
    uart_rx_deinit();
    ota_log("OTA update success, rebooting...\r\n");
    NVIC_SystemReset();
}

/**
  * @brief  初始化 OTA 接收链路
  * @retval bool true: 成功; false: UART 启动失败
  */
static bool ota_init_once(void)
{
    s_state = OTA_STATE_IDLE;
    s_events = 0U;
    s_event_size = 0U;
    s_query_pending = false;
    s_query_match = 0U;
    ota_reset_package_runtime();

    firmware_package_init();
    firmware_package_set_event_handler(ota_package_event_handler);
    uart_rx_set_data_handler(ota_uart_data_handler);

    if (!uart_rx_init(OTA_UART_HANDLE)) {
        return false;
    }

    return true;
}

/**
  * @brief  推进 OTA 任务
  * @retval void
  * @note   应用业务在主循环反复调用；首次调用完成初始化；
  *         每次只推进一个非阻塞步骤（一个分片/一个扇区等）
  */
void ota_task(void)
{
    if (!s_initialized) {
        if (!ota_init_once()) {
            return;
        }
        s_initialized = true;
    }

    uart_rx_poll();

    uint32_t size_value = 0U;
    const uint8_t events = ota_take_events(&size_value);

    if ((events & OTA_EVENT_START) != 0U) {
        ota_reset_package_runtime();
        s_state = OTA_STATE_WAIT_SIZE;
        (void)firmware_response_ack(OTA_UART_HANDLE, 0U);
    }

    if ((events & OTA_EVENT_SIZE) != 0U) {
        if (s_state == OTA_STATE_WAIT_SIZE) {
            ota_handle_size(size_value);
        }
    }

    if (s_query_pending) {
        s_query_pending = false;
        if ((s_state == OTA_STATE_IDLE) && (events == 0U)) {
            ota_send_running_info();
        }
    }

    switch (s_state) {
        case OTA_STATE_IDLE:
        case OTA_STATE_WAIT_SIZE:
        case OTA_STATE_ERROR:
            return;

        case OTA_STATE_ERASING:
            if (s_erase_offset < s_erase_end) {
                if (W25Q64_Sector_Erase(OTA_STAGING_BASE +
                                        s_erase_offset) != EXFLASH_STATUS_OK) {
                    ota_abort_with_nack(FIRMWARE_NACK_REASON_FLASH, 0U);
                    return;
                }
                s_erase_offset += OTA_STAGING_SECTOR_SIZE;
                return;
            }
            s_state = OTA_STATE_ERASE_WAIT;
            return;

        case OTA_STATE_ERASE_WAIT:
            if (W25Q64_WaitReady() != EXFLASH_STATUS_OK) {
                ota_abort_with_nack(FIRMWARE_NACK_REASON_FLASH, 0U);
                return;
            }
            if (firmware_response_ack(OTA_UART_HANDLE, 0U)) {
                s_state = OTA_STATE_RECEIVING;
            }
            return;

        case OTA_STATE_RECEIVING:
            ota_receive_one_fragment();
            return;

        case OTA_STATE_READ_PACKAGE_CRC:
            ota_read_package_crc();
            return;

        case OTA_STATE_READ_EOT:
            ota_read_eot();
            return;

        case OTA_STATE_WRITE_METADATA:
            ota_finish_success();
            return;

        default:
            s_state = OTA_STATE_ERROR;
            return;
    }
}
