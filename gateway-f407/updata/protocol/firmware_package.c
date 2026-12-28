#include "firmware_package.h"

#include <stdbool.h>
#include <string.h>

#include "image_buffer.h"
#include "metadata.h"

static firmware_package_state_t s_state;
static uint8_t s_size_index;
static uint32_t s_size_value;
static firmware_package_event_handler_t s_event_handler;

static const uint8_t s_eot_frame[FIRMWARE_PACKAGE_EOT_FRAME_SIZE] = {
    0xAAU, 0x55U, FIRMWARE_PACKAGE_EOT_TYPE, 0x00U, 0x00U, 0x00U, 0x31U, 0x4EU
};

/**
  * @brief  把固件包状态机复位到等待 AA55
  * @retval void
  * @note   不修改 event handler，也不清空 image_buffer
  */
void firmware_package_reset(void)
{
    s_state = FIRMWARE_PACKAGE_STATE_WAIT_SOF1;
    s_size_index = 0U;
    s_size_value = 0U;
}

/**
  * @brief  初始化固件包接收状态
  * @retval void
  * @note   会同时清空 image_buffer；在 UART 开始接收前调用
  */
void firmware_package_init(void)
{
    firmware_package_reset();
    image_buffer_init();
}

/**
  * @brief  注册固件包事件处理器
  * @param  handler 事件处理器；传 NULL 表示不通知
  * @retval void
  * @note   处理器在 UART 中断/DMA 回调上下文被调用，必须快速返回；
  *         START 时 value=0，SIZE 时 value=固件大小
  */
void firmware_package_set_event_handler(
    firmware_package_event_handler_t handler)
{
    s_event_handler = handler;
}

/**
  * @brief  判断一段数据是不是完整的 EOT 帧
  * @param  frame 待判断数据
  * @param  len 数据长度
  * @retval bool true: 是 EOT 帧; false: 不是
  * @note   EOT 帧固定为 AA 55 04 00 00 00 31 4E，共 8 字节
  */
bool firmware_package_is_eot(const uint8_t *frame, size_t len)
{
    if (frame == NULL || len != FIRMWARE_PACKAGE_EOT_FRAME_SIZE) {
        return false;
    }

    return (memcmp(frame, s_eot_frame, FIRMWARE_PACKAGE_EOT_FRAME_SIZE) == 0);
}

/**
  * @brief  喂入一段 UART 收到的字节，按固件包格式做状态机处理
  * @param  data 收到的字节块
  * @param  len  字节块长度
  * @retval void
  * @note   在 UART 中断/DMA 回调上下文调用，不能阻塞；
  *         收到 AA 55、收齐固件大小时通知事件处理器；
  *         之后的字节（分片流、CRC32、EOT）全部写入 image_buffer。
  */
void firmware_package_feed(const uint8_t *data, size_t len)
{
    if (data == NULL || len == 0U) {
        return;
    }

    size_t index = 0U;

    while (index < len) {
        switch (s_state) {
            case FIRMWARE_PACKAGE_STATE_WAIT_SOF1:
                if (data[index] == FIRMWARE_PACKAGE_SOF1) {
                    s_state = FIRMWARE_PACKAGE_STATE_WAIT_SOF2;
                }
                index++;
                break;

            case FIRMWARE_PACKAGE_STATE_WAIT_SOF2:
                if (data[index] == FIRMWARE_PACKAGE_SOF2) {
                    s_state = FIRMWARE_PACKAGE_STATE_SIZE;
                    s_size_index = 0U;
                    s_size_value = 0U;
                    if (s_event_handler != NULL) {
                        s_event_handler(FIRMWARE_PACKAGE_EVENT_START, 0U);
                    }
                } else if (data[index] != FIRMWARE_PACKAGE_SOF1) {
                    s_state = FIRMWARE_PACKAGE_STATE_WAIT_SOF1;
                }
                index++;
                break;

            case FIRMWARE_PACKAGE_STATE_SIZE:
                s_size_value |=
                    ((uint32_t)data[index] << (8U * s_size_index));
                s_size_index++;
                index++;

                if (s_size_index == FIRMWARE_PACKAGE_SIZE_BYTES) {
                    /* 只更新 RAM 中的 g_metadata，不写 Flash */
                    (void)metadata_update_image_size(s_size_value);
                    s_state = FIRMWARE_PACKAGE_STATE_FRAGMENTS;
                    if (s_event_handler != NULL) {
                        s_event_handler(FIRMWARE_PACKAGE_EVENT_SIZE,
                                        s_size_value);
                    }
                }
                break;

            case FIRMWARE_PACKAGE_STATE_FRAGMENTS:
                /*
                 * EOT 不做前缀扫描，所有字节立即进缓存；上层在收完
                 * 有效固件和整包 CRC32 后再读取 EOT 并复位本状态机。
                 * 这样不会因为分片尾部恰好匹配 EOT 前缀而卡住 ACK。
                 */
                (void)image_buffer_write(&data[index], len - index);
                index = len;
                break;

            default:
                s_state = FIRMWARE_PACKAGE_STATE_WAIT_SOF1;
                index++;
                break;
        }
    }
}

/**
  * @brief  查询当前固件包接收状态
  * @retval firmware_package_state_t 当前状态
  */
firmware_package_state_t firmware_package_state(void)
{
    return s_state;
}
