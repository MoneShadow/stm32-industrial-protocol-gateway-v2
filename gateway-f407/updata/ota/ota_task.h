#ifndef OTA_TASK_H
#define OTA_TASK_H

#include <stdbool.h>
#include <stdint.h>

/*
 * OTA 升级任务协调模块（超级文件）。
 *
 * 负责串联：
 *   - UART 空闲中断 + DMA 接收
 *   - 固件包 AA55/size/EOT 状态机
 *   - image_buffer 分片读取、分片 CRC16 校验、分片 ACK/NACK
 *   - 有效固件 payload 写入外挂 W25Q64 staging 区
 *   - 固件 payload CRC32 累计与整包 CRC32 比对
 *   - 成功后写 metadata、打印日志并复位
 *
 * 应用业务在主循环中反复调用 ota_task()；
 * 首次调用会完成 UART/包解析/handler 初始化，之后每次调用处理
 * 缓存中已有的数据或推进一个非阻塞步骤。
 *
 * 编译配置：
 *   OTA_UART_HANDLE 默认 (&huart1)，可在编译时覆盖；
 *   APP_SLOT_A/APP_SLOT_B 决定 metadata 的 next_run 为另一分区；
 *   APP_SIZE_ADDR 由 CMake 提供，用于限制 image_size。
 *
 * 查询接口：
 *   ota_get_running_info() 读取当前运行分区和 metadata；
 *   串口查询命令为 ASCII 行 "QMETA\r\n"，由当前运行的 APP 响应。
 *
 * 详细实现和状态机说明见 ota_task.c。
 */

#define OTA_PARTITION_UNKNOWN 0U
#define OTA_PARTITION_APP1    1U
#define OTA_PARTITION_APP2    2U

typedef struct {
    uint32_t running_partition;  /* 1=APP1, 2=APP2, 0=unknown */
    uint32_t image_size;
    uint32_t image_crc32;
    uint32_t firmware_version;
    uint32_t ota_flag;
    uint32_t next_run;
    uint8_t metadata_valid;      /* metadata_read() 成功时为 1 */
} ota_running_info_t;

bool ota_get_running_info(ota_running_info_t *info);
void ota_task(void);

#endif /* OTA_TASK_H */
