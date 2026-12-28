#include "stm32f4xx_hal.h"
#include "flash.h"
#include "memory.h"

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

typedef struct {
    uintptr_t start_address;
    uintptr_t end_address;
    uint32_t sector;
} flash_sector_info_t;

/* 每个 end_address 都是不包含在当前 Sector 内的结束地址(前闭后开) */
static const flash_sector_info_t s_meta_flash_sectors[] = {    // Metadata
    {0x08010000U, 0x08020000U, FLASH_SECTOR_4},
};

static const flash_sector_info_t s_app1_flash_sectors[] = {    // APP1
    {0x08020000U, 0x08040000U, FLASH_SECTOR_5},
    {0x08040000U, 0x08060000U, FLASH_SECTOR_6},
    {0x08060000U, 0x08080000U, FLASH_SECTOR_7},
};

static const flash_sector_info_t s_app2_flash_sectors[] = {    // APP2
    {0x08080000U, 0x080A0000U, FLASH_SECTOR_8},
    {0x080A0000U, 0x080C0000U, FLASH_SECTOR_9},
    {0x080C0000U, 0x080E0000U, FLASH_SECTOR_10},
};

/**
  * @brief 内部函数 计算传入地址所属的扇区并返回
  * @param address 地址
  * @param sector 存放传入地址所属的扇区
  * @retval bool
  */
static bool flash_get_sector(uintptr_t address, uint32_t *sector)
{
    if (sector == NULL) {
        return false;
    }

    for (size_t i = 0U; i < ARRAY_SIZE(s_meta_flash_sectors); ++i) {
        if (address >= s_meta_flash_sectors[i].start_address &&
            address < s_meta_flash_sectors[i].end_address) {
            *sector = s_meta_flash_sectors[i].sector;
            return true;
        }
    }

    for (size_t i = 0U; i < ARRAY_SIZE(s_app1_flash_sectors); ++i) {
        if (address >= s_app1_flash_sectors[i].start_address &&
            address < s_app1_flash_sectors[i].end_address) {
            *sector = s_app1_flash_sectors[i].sector;
            return true;
        }
    }

    for (size_t i = 0U; i < ARRAY_SIZE(s_app2_flash_sectors); ++i) {
        if (address >= s_app2_flash_sectors[i].start_address &&
            address < s_app2_flash_sectors[i].end_address) {
            *sector = s_app2_flash_sectors[i].sector;
            return true;
        }
    }

    return false;
}

/**
  * @brief 内部函数 擦除传入地址所属的扇区
  * @param address 地址
  * @retval flash_status_t
  */
static flash_status_t flash_erase_sector(uintptr_t address)
{
    uint32_t sector;

    if (!flash_get_sector(address, &sector)) {
        return FLASH_STATUS_INVALID_ARGUMENT;
    }

    FLASH_EraseInitTypeDef erase_init = {0};
    erase_init.TypeErase = FLASH_TYPEERASE_SECTORS;
    erase_init.Banks = FLASH_BANK_1;
    erase_init.Sector = sector;
    erase_init.NbSectors = 1U;
    erase_init.VoltageRange = FLASH_VOLTAGE_RANGE_3;

    if (HAL_FLASH_Unlock() != HAL_OK) {
        return FLASH_STATUS_UNLOCK_FAILED;
    }

    uint32_t sector_error = 0xFFFFFFFFU;
    const HAL_StatusTypeDef erase_status = HAL_FLASHEx_Erase(&erase_init, &sector_error);
    const HAL_StatusTypeDef lock_status = HAL_FLASH_Lock();

    if (erase_status != HAL_OK || sector_error != 0xFFFFFFFFU) {
        return FLASH_STATUS_ERASE_FAILED;
    }
    if (lock_status != HAL_OK) {
        return FLASH_STATUS_LOCK_FAILED;
    }
    return FLASH_STATUS_OK;
}

/**
  * @brief 对外接口 擦除某个 Flash 分区中大小为 Size 的区域
  *        (按 Sector 擦除，只要涉及到某个 Sector，不论是否占满都会擦除)
  * @param Area Flash 分区
  * @param Size 擦除大小，从分区起始地址开始计算；META_FLASH 时忽略该参数
  * @retval flash_status_t
  */
flash_status_t flash_erase_area(flash_erase_area_t Area, size_t Size)
{
    const flash_sector_info_t *sectors;
    size_t sector_count;
    uintptr_t area_start;
    uintptr_t area_end;

    switch (Area) {
        case META_FLASH:
            return flash_erase_sector(METADATA_FLASH_START);
        case APP1_FLASH:
            sectors = s_app1_flash_sectors;
            sector_count = ARRAY_SIZE(s_app1_flash_sectors);
            area_start = APP1_FLASH_START;
            area_end = APP1_FLASH_END;
            break;
        case APP2_FLASH:
            sectors = s_app2_flash_sectors;
            sector_count = ARRAY_SIZE(s_app2_flash_sectors);
            area_start = APP2_FLASH_START;
            area_end = APP2_FLASH_END;
            break;
        default:
            return FLASH_STATUS_INVALID_ARGUMENT;
    }

    if (Size == 0U || Size > (size_t)(area_end - area_start)) {
        return FLASH_STATUS_INVALID_ARGUMENT;
    }

    const uintptr_t image_end = area_start + Size;
    for (size_t i = 0U; i < sector_count; ++i) {
        if (sectors[i].start_address >= image_end) {
            break;
        }
        const flash_status_t status = flash_erase_sector(sectors[i].start_address);
        if (status != FLASH_STATUS_OK) {
            return status;
        }
    }

    return FLASH_STATUS_OK;
}

/**
  * @brief 对外接口 在指定分区的指定偏移处写入一个 32 位字
  * @param Area Flash 分区
  * @param Offset 相对分区起始地址的偏移，必须 4 字节对齐
  * @param Data 要写入的数据
  * @retval flash_status_t
  */
flash_status_t flash_program(flash_erase_area_t Area, size_t Offset, uint32_t Data)
{
    uintptr_t area_start;
    uintptr_t area_end;

    switch (Area) {
        case META_FLASH:
            area_start = METADATA_FLASH_START;
            area_end = METADATA_FLASH_END;
            break;
        case APP1_FLASH:
            area_start = APP1_FLASH_START;
            area_end = APP1_FLASH_END;
            break;
        case APP2_FLASH:
            area_start = APP2_FLASH_START;
            area_end = APP2_FLASH_END;
            break;
        default:
            return FLASH_STATUS_INVALID_ARGUMENT;
    }

    if ((Offset & 0x3U) != 0U ||
        Offset > (size_t)(area_end - area_start) - sizeof(uint32_t)) {
        return FLASH_STATUS_INVALID_ARGUMENT;
    }

    const uintptr_t address = area_start + Offset;
    const volatile uint32_t *const flash_word = (const volatile uint32_t *)address;

    /* 只能把 1 写成 0，写入前必须确认该字已经被擦除 */
    if (*flash_word != 0xFFFFFFFFU) {
        return FLASH_STATUS_NOT_ERASED;
    }

    if (HAL_FLASH_Unlock() != HAL_OK) {
        return FLASH_STATUS_UNLOCK_FAILED;
    }

    const HAL_StatusTypeDef program_status = HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, (uint32_t)address, (uint64_t)Data);
    const HAL_StatusTypeDef lock_status = HAL_FLASH_Lock();

    if (program_status != HAL_OK) {
        return FLASH_STATUS_PROGRAM_FAILED;
    }
    if (lock_status != HAL_OK) {
        return FLASH_STATUS_LOCK_FAILED;
    }

    /*
     * 清理 Flash 指令/数据缓存，确保回读和随后执行 APP 时
     * 不会使用编程前缓存的旧内容。
     */
    FLASH_FlushCaches();

    if (*flash_word != Data) {
        return FLASH_STATUS_VERIFY_FAILED;
    }
    return FLASH_STATUS_OK;
}
