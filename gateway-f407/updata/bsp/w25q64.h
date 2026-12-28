#ifndef __W25Q64_H
#define __W25Q64_H

typedef enum {
    EXFLASH_STATUS_OK = 0,
    EXFLASH_STATUS_INVALID_ARGUMENT,
    EXFLASH_STATUS_WRITE_ENABLE_FAIL,
    EXFLASH_STATUS_TRANSPORT_CMD_FAIL,
    EXFLASH_STATUS_WAIT_FAIL,
    EXFLASH_STATUS_ERASE_FAIL,
    EXFLASH_STATUS_PROGRAM_FAIL,
    EXFLASH_STATUS_READ_FAIL,
} exflash_status_t;

#include <stdint.h>

exflash_status_t W25Q64_Sector_Erase(uint32_t Address);
exflash_status_t W25Q64_Page_Program(uint32_t Address, uint8_t *Wdata, uint16_t Count);
exflash_status_t W25Q64_Read_Data(uint32_t Address, uint8_t *Rdata, uint16_t Count);
exflash_status_t W25Q64_WaitReady(void);
uint32_t W25Q64_ReadID(void);

#endif
