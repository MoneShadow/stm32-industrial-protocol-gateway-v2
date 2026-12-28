#include "boot_image.h"
#include "memory.h"
#include "w25q64.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define BOOT_THUMB_BIT 0x01U

/**
  * @brief  向量表检查
  * @param  vector_table 向量表
  * @retval boot_image_status_t
  */
boot_image_status_t boot_image_check_vector_table(
    boot_image_vector_table_t *vector_table)
{
    if (vector_table == NULL) {
        return BOOT_IMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (vector_table->next_run != APP1 &&
        vector_table->next_run != APP2) {
        return BOOT_IMAGE_STATUS_INVALID_ARGUMENT;
    }

    const uint32_t reset_address =
        vector_table->reset_handler & ~BOOT_THUMB_BIT;

    if (vector_table->initial_msp < SRAM_START ||
        vector_table->initial_msp > SRAM_END) {
        return BOOT_IMAGE_STATUS_INVALID_MSP;
    }
    if ((vector_table->reset_handler & BOOT_THUMB_BIT) == 0U) {
        return BOOT_IMAGE_STATUS_INVALID_THUMB_BIT;
    }

    switch (vector_table->next_run) {
        case APP1:
            if (reset_address < APP1_FLASH_START ||
                reset_address >= APP1_FLASH_END) {
                return BOOT_IMAGE_STATUS_INVALID_RESET_HANDLER;
            }
            break;
        case APP2:
            if (reset_address < APP2_FLASH_START ||
                reset_address >= APP2_FLASH_END) {
                return BOOT_IMAGE_STATUS_INVALID_RESET_HANDLER;
            }
            break;
        default:
            return BOOT_IMAGE_STATUS_INVALID_ARGUMENT;
    }

    return BOOT_IMAGE_STATUS_VALID;
}

/**
  * @brief  读取指定 APP 分区的向量表并检查
  * @param  next_run 目标分区
  * @param  vector_table 输出向量表
  * @retval boot_image_status_t
  */
boot_image_status_t boot_image_load_vector_table(
    boot_next_run_t next_run,
    boot_image_vector_table_t *vector_table)
{
    if (vector_table == NULL) {
        return BOOT_IMAGE_STATUS_INVALID_ARGUMENT;
    }

    vector_table->next_run = next_run;
    switch (next_run) {
        case APP1:
            vector_table->initial_msp =
                *(const volatile uint32_t *)APP1_FLASH_START;
            vector_table->reset_handler =
                *(const volatile uint32_t *)(APP1_FLASH_START + 4U);
            break;
        case APP2:
            vector_table->initial_msp =
                *(const volatile uint32_t *)APP2_FLASH_START;
            vector_table->reset_handler =
                *(const volatile uint32_t *)(APP2_FLASH_START + 4U);
            break;
        default:
            return BOOT_IMAGE_STATUS_INVALID_ARGUMENT;
    }

    return boot_image_check_vector_table(vector_table);
}

/**
  * @brief  从外部 Flash 读取 image
  * @param  addr      image 在外部 Flash 的地址
  * @param  buf       接收 image 的缓存区
  * @param  len       要读取的 image 长度
  * @retval boot_image_status_t
  */
boot_image_status_t boot_read_appimage(uint32_t addr, uint8_t *buf, size_t len)
{
    if (buf == NULL || len == 0U) {
        return BOOT_IMAGE_STATUS_INVALID_ARGUMENT;
    }
    if (len > UINT16_MAX) {
        return BOOT_IMAGE_STATUS_INVALID_ARGUMENT;
    }
    if (W25Q64_Read_Data(addr, buf, (uint16_t)len) != EXFLASH_STATUS_OK) {
        return BOOT_IMAGE_STATUS_IMAGE_READ_FAIL;
    }
    return BOOT_IMAGE_STATUS_VALID;
}

/**
  * @brief  擦除目标 APP 分区中本次升级需要的区域
  * @param  Area      目标分区
  * @param  image_size 固件有效长度
  * @retval boot_image_status_t
  * @note   整个升级只擦除一次，后续由 boot_image_flash_write() 按偏移写入
  */
boot_image_status_t boot_image_flash_erase(flash_erase_area_t Area,
                                           size_t image_size)
{
    if ((Area != APP1_FLASH && Area != APP2_FLASH) ||
        image_size == 0U) {
        return BOOT_IMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (flash_erase_area(Area, image_size) != FLASH_STATUS_OK) {
        return BOOT_IMAGE_STATUS_IMAGE_FLASH_FAIL;
    }
    return BOOT_IMAGE_STATUS_IMAGE_FLASH_OK;
}

/**
  * @brief  从目标 APP 分区的指定偏移写入数据
  * @param  Area  目标分区
  * @param  Offset 目标分区内偏移，必须 4 字节对齐
  * @param  data  数据
  * @param  len   数据长度
  * @retval boot_image_status_t
  * @note   不擦除；调用者保证前面的数据已按顺序写入。
  *         最后一块长度可以不是 4 的倍数，不足部分补 0xFF。
  */
boot_image_status_t boot_image_flash_write(flash_erase_area_t Area,
                                            size_t Offset,
                                            const uint8_t *data,
                                            size_t len)
{
    if ((Area != APP1_FLASH && Area != APP2_FLASH) ||
        data == NULL || len == 0U || (Offset & 0x3U) != 0U) {
        return BOOT_IMAGE_STATUS_INVALID_ARGUMENT;
    }

    size_t len_temp = len;
    if ((len % 4U) != 0U) {
        len_temp = len + (4U - (len % 4U));
    }

    for (size_t i = 0U; i < len_temp; i += 4U) {
        const size_t remain = len - i;
        uint32_t word;

        if (remain < 4U) {
            /* 最后不完整的字：不足部分补 0xFF，和擦除后的 Flash 一致 */
            uint8_t tail[4] = {0xFFU, 0xFFU, 0xFFU, 0xFFU};
            memcpy(tail, &data[i], remain);
            memcpy(&word, tail, sizeof(word));
        } else {
            memcpy(&word, &data[i], sizeof(word));
        }

        if (flash_program(Area, Offset + i, word) != FLASH_STATUS_OK) {
            return BOOT_IMAGE_STATUS_IMAGE_FLASH_FAIL;
        }
    }

    return BOOT_IMAGE_STATUS_IMAGE_FLASH_OK;
}
