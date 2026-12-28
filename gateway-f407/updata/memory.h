#ifndef MEMORY_H
#define MEMORY_H

#include <stdint.h>

/* These symbols are defined by STM32F407xx_FLASH.ld. */
extern uint8_t __boot_flash_start__;
extern uint8_t __boot_flash_end__; 

extern uint8_t __metadata_flash_start__;
extern uint8_t __metadata_flash_end__;

extern uint8_t __app1_flash_start__;
extern uint8_t __app1_flash_end__;
extern uint8_t __app2_flash_start__;
extern uint8_t __app2_flash_end__;

extern uint8_t __save_flash_start__ ;
extern uint8_t __save_flash_end__;

#define BOOT_FLASH_START ((uintptr_t)&__boot_flash_start__)
#define BOOT_FLASH_END ((uintptr_t)&__boot_flash_end__)
#define METADATA_FLASH_START ((uintptr_t)&__metadata_flash_start__)
#define METADATA_FLASH_END ((uintptr_t)&__metadata_flash_end__)
#define APP1_FLASH_START ((uintptr_t)&__app1_flash_start__)
#define APP1_FLASH_END ((uintptr_t)&__app1_flash_end__)
#define APP2_FLASH_START ((uintptr_t)&__app2_flash_start__)
#define APP2_FLASH_END ((uintptr_t)&__app2_flash_end__)
#define SAVE_FLASH_START ((uintptr_t)&__save_flash_start__)
#define SAVE_FLASH_END ((uintptr_t)&__save_flash_end__)

/* STM32F407VGT6 SRAM1 and SRAM2 form one contiguous 128 KiB region. */
#define SRAM_START       0x20000000U
#define SRAM_END         0x20020000U

/* The Cortex-M4 core can also use the 64 KiB CCM RAM for its stack. */
#define CCM_RAM_START    0x10000000U
#define CCM_RAM_END      0x10010000U

#endif /* MEMORY_H */
