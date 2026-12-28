#ifndef OTA_TASK_H
#define OTA_TASK_H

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
 * 对外只暴露 ota_task() 一个接口。应用业务在主循环中反复调用；
 * 首次调用会完成 UART/包解析/handler 初始化，之后每次调用处理
 * 缓存中已有的数据或推进一个非阻塞步骤。
 *
 * 编译配置：
 *   OTA_UART_HANDLE 默认 (&huart1)，可在编译时覆盖；
 *   APP_SLOT_A/APP_SLOT_B 决定 metadata 的 next_run 为另一分区；
 *   APP_SIZE_ADDR 由 CMake 提供，用于限制 image_size。
 *
 * 详细实现和状态机说明见 ota_task.c。
 */

void ota_task(void);

#endif /* OTA_TASK_H */
