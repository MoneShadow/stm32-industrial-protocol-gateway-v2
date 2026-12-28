#ifndef METADATA_H
#define METADATA_H

#include <stdint.h>
#include <stddef.h>

typedef enum {
    METADATA_STATUS_OK = 0,
    METADATA_STATUS_INVALID_ARGUMENT,
    METADATA_STATUS_PROGRAM_FAIL,
} metadata_status_t;

/*
    metadata区存放的数据
    image_size          新下载的固件的大小 由APP区改动bootloader区禁止改动
    image_crc32         新下载的固件的crc32值
    firmware_version    新下载的固件附带的固件版本
    OTA_Flag            0=无待升级, 1=有待升级；APP区置1，bootloader成功或失败处理后清0
    next_run            待升级目标分区，APP区更新(1=APP1, 2=APP2)；
                        bootloader 升级失败时改为回退/上次正常运行的分区
*/
typedef struct {
    uint32_t image_size;
    uint32_t image_crc32;
    uint32_t firmware_version;
    uint32_t OTA_Flag;
    uint32_t next_run;
} metadata_info_t;

#define METADATA_MAGICNUM 0x12345678

#define METADATA_OTA_FLAG_CLEAR   0U
#define METADATA_OTA_FLAG_PENDING 1U

/*
 * RAM 中的全局 metadata。
 * metadata_update()/metadata_update_image_size() 只更新这个结构体，
 * 不会写 Flash；metadata_read()/metadata_write() 才真正操作 Flash。
 */
extern metadata_info_t g_metadata;

metadata_status_t metadata_read(metadata_info_t *rinfo);
metadata_status_t metadata_write(metadata_info_t *rinfo);

metadata_status_t metadata_update(const metadata_info_t *info);
metadata_status_t metadata_update_image_size(uint32_t image_size);

#endif
