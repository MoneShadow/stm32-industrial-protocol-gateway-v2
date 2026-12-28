#include "boot_image_buffer.h"

#define IMAGE_BUFFER_SIZE   (4U * 1024U)
#define IMAGE_BUFFER_CAP    (IMAGE_BUFFER_SIZE - 1U)

static uint32_t s_rxindex;
static uint32_t s_txindex;
uint8_t g_image_buffer[IMAGE_BUFFER_SIZE];

/**
 * @brief  计算已用字节数：环形距离
 * @retval uint32_t 已用字节数
 */
static uint32_t image_used(void)
{
    return (s_txindex + IMAGE_BUFFER_SIZE - s_rxindex) % IMAGE_BUFFER_SIZE;
}

/**
 * @brief  更新索引
 * @param  index     索引类型
 * @param  len       本次写入的长度
 * @retval uint32_t  更新后的索引值
 */
static inline uint32_t image_next_index(uint32_t index, size_t len)
{
    return (index + (uint32_t)len) % IMAGE_BUFFER_SIZE;
}

/**
 * @brief  image 写入缓存
 * @param  image     入参 要写入的image片段
 * @param  len       要写入的image长度(固定填写sizeof(*image))
 * @retval boot_image_save_status_t
 */
boot_image_save_status_t boot_image_save(uint8_t *image, size_t len)
{
    uint32_t used;
    uint32_t offset;
    uint32_t first;

    if (len == 0U) {
        return BOOT_IMAGE_SAVE_STATUS_OK;
    }
    if (len > IMAGE_BUFFER_CAP) {          /* 一次写超过可存容量，必然满 */
        return BOOT_IMAGE_SAVE_STATUS_FULL;
    }
    used = image_used();
    /* 满判断：经典“tx 再走一步就是 rx”的批量版。
       牺牲一格后总可存 CAP，剩余可用 = CAP - used；
       剩余不够 len 就是满（写下去会覆盖 rx 那一格）。 */
    if (len > (IMAGE_BUFFER_CAP - used)) {
        return BOOT_IMAGE_SAVE_STATUS_FULL;
    }
    /* 从 tx 开始写，跨尾部分两段 */
    offset = s_txindex;
    first  = IMAGE_BUFFER_SIZE - offset;
    if (first > len) {
        first = (uint32_t)len;
    }
    memcpy(&g_image_buffer[offset], image, first);
    if (len > first) {
        memcpy(&g_image_buffer[0], image + first, len - first);
    }
    s_txindex = image_next_index(s_txindex, len);
    return BOOT_IMAGE_SAVE_STATUS_OK;
}

/**
 * @brief  image 写出缓存(读取缓存中的image)
 * @param  image     出参 读取后image存储的区域
 * @param  len       要读取的image长度(固定填写sizeof(*image))
 * @retval boot_image_save_status_t
 */
boot_image_save_status_t boot_image_read(uint8_t *image, size_t len)
{
    uint32_t used;
    uint32_t offset;
    uint32_t first;

    if (len == 0U) {
        return BOOT_IMAGE_SAVE_STATUS_OK;
    }
    used = image_used();
    /* 空判断：经典 rx == tx 的批量版——可读数据 used 不够 len 就是空 */
    if (len > used) {
        return BOOT_IMAGE_SAVE_STATUS_EMPOTY;
    }
    /* 从 rx 开始读，跨尾部分两段 */
    offset = s_rxindex;
    first  = IMAGE_BUFFER_SIZE - offset;
    if (first > len) {
        first = (uint32_t)len;
    }
    memcpy(image, &g_image_buffer[offset], first);
    if (len > first) {
        memcpy(image + first, &g_image_buffer[0], len - first);
    }
    s_rxindex = image_next_index(s_rxindex, len);
    return BOOT_IMAGE_SAVE_STATUS_OK;
}
