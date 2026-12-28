#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdnoreturn.h>
#include <stdio.h>

#include "boot.h"
#include "boot_jump.h"
#include "boot_image.h"
#include "crc32.h"
#include "memory.h"
#include "metadata.h"

#define BOOT_STAGING_BASE      0U
#define BOOT_COPY_CHUNK_SIZE   1024U
#define BOOT_APP_IMAGE_MAX_SIZE \
    ((size_t)(APP1_FLASH_END - APP1_FLASH_START))

/**
  * @brief  把 metadata 中的 next_run 转成分区枚举
  * @param  next_run metadata 中的值
  * @param  slot 输出分区
  * @retval bool true: 合法; false: 非法
  */
static bool boot_metadata_slot(uint32_t next_run, boot_next_run_t *slot)
{
    if (next_run == (uint32_t)APP1) {
        *slot = APP1;
        return true;
    }
    if (next_run == (uint32_t)APP2) {
        *slot = APP2;
        return true;
    }
    return false;
}

/**
  * @brief  返回另一个 APP 分区
  * @param  slot 当前分区
  * @retval boot_next_run_t 另一个分区
  */
static boot_next_run_t boot_other_slot(boot_next_run_t slot)
{
    return (slot == APP1) ? APP2 : APP1;
}

/**
  * @brief  尝试加载并检查指定 APP 分区的向量表
  * @param  slot 分区
  * @param  vector_table 输出向量表
  * @retval bool true: 向量表有效; false: 无效
  */
static bool boot_try_load_app(boot_next_run_t slot,
                              boot_image_vector_table_t *vector_table)
{
    return boot_image_load_vector_table(slot, vector_table) ==
           BOOT_IMAGE_STATUS_VALID;
}

/**
  * @brief  没有待升级固件时选择可启动的 APP
  * @param  next_run metadata 中的 next_run
  * @param  vector_table 输出向量表
  * @retval bool true: 找到有效 APP; false: 两个分区都无效
  * @note   优先 metadata.next_run；它无效时尝试另一个分区
  */
static bool boot_select_no_update_app(
    uint32_t next_run,
    boot_image_vector_table_t *vector_table)
{
    boot_next_run_t first = APP1;
    boot_next_run_t second = APP2;

    if (next_run == (uint32_t)APP2) {
        first = APP2;
        second = APP1;
    }

    if (boot_try_load_app(first, vector_table)) {
        return true;
    }
    return boot_try_load_app(second, vector_table);
}

/**
  * @brief  停在 bootloader 并打印错误
  * @param  message 错误信息，可为 NULL
  * @retval void
  */
static noreturn void boot_halt(const char *message)
{
    if (message != NULL) {
        printf("%s", message);
    }
    while (1) {
    }
}

/**
  * @brief  选择并启动一个有效 APP
  * @param  preferred_next_run 优先尝试的分区；非法时按 APP1、APP2 顺序尝试
  * @param  info_to_repair 需要写回修正 metadata 时传入，否则传 NULL
  * @retval void
  * @note   只有两个 APP 分区的向量表都无效时才会停在 bootloader
  */
static noreturn void boot_launch_valid_app(
    uint32_t preferred_next_run,
    metadata_info_t *info_to_repair)
{
    boot_image_vector_table_t vector_table;
    if (!boot_select_no_update_app(preferred_next_run, &vector_table)) {
        boot_halt("no valid APP\r\n");
    }

    if (info_to_repair != NULL) {
        info_to_repair->OTA_Flag = METADATA_OTA_FLAG_CLEAR;
        info_to_repair->next_run = (uint32_t)vector_table.next_run;
        if (metadata_write(info_to_repair) != METADATA_STATUS_OK) {
            printf("metadata write failed\r\n");
        }
    }

    boot_jump_to_application(&vector_table);
}

/**
  * @brief  升级失败：写回 metadata 并回退到另一个 APP 分区
  * @param  info    当前 metadata
  * @param  fallback 回退分区，即升级前正常运行的 APP 分区
  * @retval void
  * @note   写回 OTA_Flag=0、next_run=fallback；然后跳转回退分区。
  *         回退分区无效时再尝试另一个有效分区，仍无有效 APP 才停在 bootloader。
  */
static noreturn void boot_rollback(metadata_info_t *info,
                                   boot_next_run_t fallback)
{
    info->OTA_Flag = METADATA_OTA_FLAG_CLEAR;
    info->next_run = (uint32_t)fallback;
    if (metadata_write(info) != METADATA_STATUS_OK) {
        printf("metadata write failed\r\n");
    }

    boot_image_vector_table_t vector_table;
    if (boot_try_load_app(fallback, &vector_table)) {
        printf("upgrade failed, rollback to APP%d\r\n", (int)fallback);
        boot_jump_to_application(&vector_table);
    }

    /* 回退分区无效时，尽量启动另一个分区，避免停在 bootloader */
    boot_launch_valid_app((uint32_t)boot_other_slot(fallback), NULL);
}

/**
  * @brief  bootloader 入口：升级并搬运外部 Flash 中的 staging 固件
  * @retval void
  * @note   升级成功后写回 OTA_Flag=0/next_run=目标分区并跳转目标 APP；
  *         失败时写回 OTA_Flag=0/next_run=回退分区并跳转回退 APP。
  */
noreturn void bootloader(void)
{
    metadata_info_t info;
    boot_image_vector_table_t vector_table;

    if (metadata_read(&info) != METADATA_STATUS_OK) {
        printf("metadata read failed\r\n");
        boot_launch_valid_app((uint32_t)APP1, NULL);
    }

    if (info.OTA_Flag == METADATA_OTA_FLAG_PENDING) {
        boot_next_run_t target;
        if (!boot_metadata_slot(info.next_run, &target)) {
            printf("metadata next_run invalid\r\n");
            boot_launch_valid_app((uint32_t)APP1, &info);
        }

        const boot_next_run_t fallback = boot_other_slot(target);
        if (info.image_size == 0U ||
            info.image_size > (uint32_t)BOOT_APP_IMAGE_MAX_SIZE) {
            printf("image_size invalid\r\n");
            boot_rollback(&info, fallback);
        }

        const flash_erase_area_t target_area =
            (target == APP1) ? APP1_FLASH : APP2_FLASH;

        if (boot_image_flash_erase(target_area, info.image_size) !=
            BOOT_IMAGE_STATUS_IMAGE_FLASH_OK) {
            printf("target flash erase failed\r\n");
            boot_rollback(&info, fallback);
        }

        uint8_t buffer[BOOT_COPY_CHUNK_SIZE];
        size_t offset = 0U;
        uint32_t crc32 = CRC32_INIT;

        while (offset < info.image_size) {
            const size_t remain = (size_t)info.image_size - offset;
            const size_t count =
                (remain > BOOT_COPY_CHUNK_SIZE) ? BOOT_COPY_CHUNK_SIZE : remain;

            if (boot_read_appimage(BOOT_STAGING_BASE + (uint32_t)offset,
                                   buffer,
                                   count) != BOOT_IMAGE_STATUS_VALID) {
                printf("external flash read failed\r\n");
                boot_rollback(&info, fallback);
            }

            crc32 = crc32_bitwise_update(crc32, buffer, count);

            if (boot_image_flash_write(target_area,
                                       offset,
                                       buffer,
                                       count) !=
                BOOT_IMAGE_STATUS_IMAGE_FLASH_OK) {
                printf("target flash write failed\r\n");
                boot_rollback(&info, fallback);
            }

            offset += count;
        }

        crc32 ^= CRC32_XOROUT;
        if (crc32 != info.image_crc32) {
            printf("crc32_error\r\n");
            boot_rollback(&info, fallback);
        }

        if (!boot_try_load_app(target, &vector_table)) {
            printf("target APP vector invalid\r\n");
            boot_rollback(&info, fallback);
        }

        info.OTA_Flag = METADATA_OTA_FLAG_CLEAR;
        info.next_run = (uint32_t)target;
        if (metadata_write(&info) != METADATA_STATUS_OK) {
            printf("metadata write failed\r\n");
        }

        printf("crc32_OK\r\n");
        boot_jump_to_application(&vector_table);
    }

    printf("no new firmware\r\n");
    boot_launch_valid_app(info.next_run, NULL);
}
