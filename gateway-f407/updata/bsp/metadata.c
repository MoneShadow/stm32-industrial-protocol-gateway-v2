#include "flash.h"
#include "memory.h"
#include "metadata.h"

/**
  * @brief 对外接口 读取 meta 区的数据
  * @param rinfo 读取的数据存放的位置
  * @retval metadata_status_t
  */
metadata_status_t metadata_read(metadata_info_t *rinfo)
{
    if (rinfo == NULL) {
        return METADATA_STATUS_INVALID_ARGUMENT;
    }

    const volatile uint32_t *const meta =
        (const volatile uint32_t *)METADATA_FLASH_START;

    rinfo->image_size = meta[0];
    rinfo->image_crc32 = meta[1];
    rinfo->firmware_version = meta[2];
    rinfo->OTA_Flag = meta[3];
    rinfo->next_run = meta[4];

    return METADATA_STATUS_OK;
}

/**
  * @brief 对外接口 向 meta 区写入 metadata
  * @param rinfo 待写入的数据
  * @retval metadata_status_t
  * @note  APP 在准备升级时写入；boot 在升级成功或失败后写回 OTA_Flag 和 next_run
  */
metadata_status_t metadata_write(metadata_info_t *rinfo)
{
    uint32_t data[5];
    data[0] = rinfo->image_size;
    data[1] = rinfo->image_crc32;
    data[2] = rinfo->firmware_version;
    data[3] = rinfo->OTA_Flag;
    data[4] = rinfo->next_run;
    if (flash_erase_area(META_FLASH, 1) != FLASH_STATUS_OK) {
        return METADATA_STATUS_PROGRAM_FAIL;
    }
    for (uint8_t i = 0; i < (sizeof(metadata_info_t) / sizeof(uint32_t)); i++) {
        if (flash_program(META_FLASH, 4 * i, data[i]) != FLASH_STATUS_OK) {
            return METADATA_STATUS_PROGRAM_FAIL;
        }
    }
    return METADATA_STATUS_OK;
}

metadata_info_t g_metadata;

/**
  * @brief  更新 RAM 中的全局 metadata 结构体
  * @param  info 新的 metadata 内容
  * @retval metadata_status_t
  * @note   只更新 g_metadata，不写入 Flash
  */
metadata_status_t metadata_update(const metadata_info_t *info)
{
    if (info == NULL) {
        return METADATA_STATUS_INVALID_ARGUMENT;
    }

    g_metadata = *info;
    return METADATA_STATUS_OK;
}

/**
  * @brief  更新 RAM 中全局 metadata 的 image_size 字段
  * @param  image_size 新固件大小（不含 CRC32 长度）
  * @retval metadata_status_t
  * @note   只更新 g_metadata，不写入 Flash
  */
metadata_status_t metadata_update_image_size(uint32_t image_size)
{
    g_metadata.image_size = image_size;
    return METADATA_STATUS_OK;
}
