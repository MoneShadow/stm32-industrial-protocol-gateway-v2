#ifndef BOOT_IMAGE_H
#define BOOT_IMAGE_H

#include "metadata.h"
#include "flash.h"
#include <stdint.h>

/*
 * 内部 Flash 目标区写入接口：
 * boot_image_flash_erase() 在升级开始时擦除一次目标区域；
 * boot_image_flash_write() 从目标偏移连续写入，不再擦除。
 * 调用者保证 Offset 4 字节对齐，只有最后一块长度可以不是 4 的倍数。
 */

typedef enum {
    APP1 = 1,
    APP2
} boot_next_run_t;

typedef struct {
    uint32_t initial_msp;
    uint32_t reset_handler;
    boot_next_run_t next_run;
} boot_image_vector_table_t;

typedef enum {
    BOOT_IMAGE_STATUS_VALID = 0,
    BOOT_IMAGE_STATUS_IMAGE_FLASH_OK,
    BOOT_IMAGE_STATUS_INVALID_ARGUMENT,
    BOOT_IMAGE_STATUS_INVALID_MSP,
    BOOT_IMAGE_STATUS_INVALID_RESET_HANDLER,
    BOOT_IMAGE_STATUS_INVALID_THUMB_BIT,
    BOOT_IMAGE_STATUS_IMAGE_READ_FAIL,
    BOOT_IMAGE_STATUS_IMAGE_FLASH_FAIL,
    BOOT_IMAGE_STATUS_IMAGE_CRC32_MISMATCH,
} boot_image_status_t;

boot_image_status_t boot_image_load_vector_table(
    boot_next_run_t next_run,
    boot_image_vector_table_t *vector_table);
boot_image_status_t boot_image_check_vector_table(boot_image_vector_table_t *vector_table);
boot_image_status_t boot_read_appimage(uint32_t addr, uint8_t *buf, size_t len);
boot_image_status_t boot_image_flash_erase(flash_erase_area_t Area, size_t image_size);
boot_image_status_t boot_image_flash_write(flash_erase_area_t Area,
                                            size_t Offset,
                                            const uint8_t *data,
                                            size_t len);

#endif
