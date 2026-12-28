#ifndef BOOT_FLASH_H
#define BOOT_FLASH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    FLASH_STATUS_OK = 0,
    FLASH_STATUS_INVALID_ARGUMENT,
    FLASH_STATUS_NOT_ERASED,
    FLASH_STATUS_UNLOCK_FAILED,
    FLASH_STATUS_ERASE_FAILED,
    FLASH_STATUS_PROGRAM_FAILED,
    FLASH_STATUS_VERIFY_FAILED,
    FLASH_STATUS_LOCK_FAILED
} flash_status_t;

typedef enum {
    META_FLASH = 0,
    APP1_FLASH,
    APP2_FLASH
} flash_erase_area_t;

flash_status_t flash_erase_area(flash_erase_area_t Area, size_t Size);
flash_status_t flash_program(flash_erase_area_t Area, size_t Offset, uint32_t Data);

#endif
