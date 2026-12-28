#include "stm32f4xx_hal.h"
#include "spi.h"
#include "w25q64.h"

/* W25Q64 片选引脚低电平有效 */
#define SPI1_NSS(x) HAL_GPIO_WritePin(SPI1_CSS_GPIO_Port, SPI1_CSS_Pin, (GPIO_PinState)(x))

/* W25Q64 指令 */
#define W25Q64_CMD_WRITE_ENABLE  0x06U
#define W25Q64_CMD_WRITE_DISABLE 0x04U
#define W25Q64_CMD_READ_STATUS   0x05U
#define W25Q64_CMD_READ_DATA     0x03U
#define W25Q64_CMD_PAGE_PROGRAM  0x02U
#define W25Q64_CMD_SECTOR_ERASE  0x20U
#define W25Q64_CMD_JEDEC_ID      0x9FU

/**
  * @brief 给 W25Q64 写使能
  * @retval exflash_status_t
  */
static exflash_status_t W25Q64_Write_Enable(void)
{
    uint8_t cmd = W25Q64_CMD_WRITE_ENABLE;
    SPI1_NSS(0);
    if (HAL_SPI_Transmit(&hspi1, &cmd, 1, 1000) != HAL_OK) {
        return EXFLASH_STATUS_TRANSPORT_CMD_FAIL;
    }
    SPI1_NSS(1);
    return EXFLASH_STATUS_OK;
}

/**
  * @brief 给 W25Q64 写失能
  * @retval exflash_status_t
  */
static exflash_status_t W25Q64_Write_Disable(void)
{
    uint8_t cmd = W25Q64_CMD_WRITE_DISABLE;
    SPI1_NSS(0);
    if (HAL_SPI_Transmit(&hspi1, &cmd, 1, 1000) != HAL_OK) {
        return EXFLASH_STATUS_TRANSPORT_CMD_FAIL;
    }
    SPI1_NSS(1);
    return EXFLASH_STATUS_OK;
}

/**
  * @brief 等待 W25Q64 完成上一步的操作(读取写入擦除都需要时间)
  * @note  0x05 指令发完之后，MISO 才开始输出状态寄存器；
  *        因此必须先单独发指令，再循环接收状态字节，
  *        不能把"发指令那一次的接收值"当成状态。
  * @retval exflash_status_t
  */
static exflash_status_t W25Q64_WaitBusy(void)
{
    uint32_t start = HAL_GetTick();
    uint8_t cmd = W25Q64_CMD_READ_STATUS;
    uint8_t status = 0U;
    uint8_t dummy = 0xFFU;

    SPI1_NSS(0);
    if (HAL_SPI_Transmit(&hspi1, &cmd, 1, 1000) != HAL_OK) {
        return EXFLASH_STATUS_TRANSPORT_CMD_FAIL;
    }
    do {
        if (HAL_SPI_TransmitReceive(&hspi1, &dummy, &status, 1, 1000) != HAL_OK) {
            return EXFLASH_STATUS_READ_FAIL;
        }
        if ((HAL_GetTick() - start) > 1000U) {
            break;
        }
    } while ((status & 0x01U) != 0U);
    SPI1_NSS(1);
    return EXFLASH_STATUS_OK;
}

/**
  * @brief 等待 W25Q64 内部擦除/编程操作完成
  * @retval exflash_status_t
  */
exflash_status_t W25Q64_WaitReady(void)
{
    return W25Q64_WaitBusy();
}

/**
  * @brief 读取 JEDEC ID，正常 W25Q64 应返回 0xEF4017
  * @retval 24 位 JEDEC ID
  */
uint32_t W25Q64_ReadID(void)
{
    uint8_t cmd = W25Q64_CMD_JEDEC_ID;
    uint8_t dummy = 0xFFU;
    uint8_t id[3] = {0U, 0U, 0U};

    SPI1_NSS(0);
    HAL_SPI_Transmit(&hspi1, &cmd, 1, 1000);
    for (uint8_t i = 0U; i < 3U; ++i) {
        HAL_SPI_TransmitReceive(&hspi1, &dummy, &id[i], 1, 1000);
    }
    SPI1_NSS(1);

    return ((uint32_t)id[0] << 16) | ((uint32_t)id[1] << 8) | (uint32_t)id[2];
}

/**
  * @brief 扇区擦除，擦除传入地址所属的 4KB 扇区
  * @param Address 地址 0x000000 ～ 0xFFFFFF
  * @retval exflash_status_t
  */
exflash_status_t W25Q64_Sector_Erase(uint32_t Address)
{
    uint8_t cmd[4];

    if (W25Q64_WaitBusy() != EXFLASH_STATUS_OK) {
        return EXFLASH_STATUS_WAIT_FAIL;
    }
    if (W25Q64_Write_Enable() != EXFLASH_STATUS_OK) {
        return EXFLASH_STATUS_WRITE_ENABLE_FAIL;
    }

    cmd[0] = W25Q64_CMD_SECTOR_ERASE;
    cmd[1] = (uint8_t)(Address >> 16);
    cmd[2] = (uint8_t)(Address >> 8);
    cmd[3] = (uint8_t)Address;

    SPI1_NSS(0);
    if (HAL_SPI_Transmit(&hspi1, cmd, 4, 1000) != HAL_OK) {
        return EXFLASH_STATUS_ERASE_FAIL;
    }
    SPI1_NSS(1);

    HAL_Delay(1);
    return EXFLASH_STATUS_OK;
}

/**
  * @brief 页编程，给传入地址所在的页写入数据
  * @param Address 地址
  * @param Wdata 要写入的数据
  * @param Count 要写入的字节数(不能跨页 相当于单次256字节)
  * @retval exflash_status_t
  */
exflash_status_t W25Q64_Page_Program(uint32_t Address, uint8_t *Wdata, uint16_t Count)
{
    if (Count > 256) {
        return EXFLASH_STATUS_INVALID_ARGUMENT;
    }
    uint8_t cmd[4];

    if (W25Q64_WaitBusy() != EXFLASH_STATUS_OK) {
        return EXFLASH_STATUS_WAIT_FAIL;
    }
    if (W25Q64_Write_Enable() != EXFLASH_STATUS_OK) {
        return EXFLASH_STATUS_WRITE_ENABLE_FAIL;
    }

    cmd[0] = W25Q64_CMD_PAGE_PROGRAM;
    cmd[1] = (uint8_t)(Address >> 16);
    cmd[2] = (uint8_t)(Address >> 8);
    cmd[3] = (uint8_t)Address;

    SPI1_NSS(0);
    if (HAL_SPI_Transmit(&hspi1, cmd, 4, 1000) != HAL_OK) {
        return EXFLASH_STATUS_TRANSPORT_CMD_FAIL;
    }
    if (HAL_SPI_Transmit(&hspi1, Wdata, Count, 1000) != HAL_OK) {
        return EXFLASH_STATUS_PROGRAM_FAIL;
    }
    SPI1_NSS(1);

    HAL_Delay(1);
    return EXFLASH_STATUS_OK;
}

/**
  * @brief 读取传入地址的数据
  * @param Address 地址
  * @param Rdata 读取的数据存放的位置
  * @param Count 从起始地址开始要读取的字节数
  * @retval exflash_status_t
  */
exflash_status_t W25Q64_Read_Data(uint32_t Address, uint8_t *Rdata, uint16_t Count)
{
    uint8_t cmd[4];
    uint8_t dummy = 0xFFU;

    if (W25Q64_WaitBusy() != EXFLASH_STATUS_OK) {
        return EXFLASH_STATUS_WAIT_FAIL;
    }

    cmd[0] = W25Q64_CMD_READ_DATA;
    cmd[1] = (uint8_t)(Address >> 16);
    cmd[2] = (uint8_t)(Address >> 8);
    cmd[3] = (uint8_t)Address;

    SPI1_NSS(0);
    if (HAL_SPI_Transmit(&hspi1, cmd, 4, 1000) != HAL_OK) {
        return EXFLASH_STATUS_TRANSPORT_CMD_FAIL;
    }
    for (uint16_t i = 0U; i < Count; ++i) {
        if (HAL_SPI_TransmitReceive(&hspi1, &dummy, &Rdata[i], 1, 1000) != HAL_OK) {
            return EXFLASH_STATUS_READ_FAIL;
        }
    }
    SPI1_NSS(1);
    return EXFLASH_STATUS_OK;
}
