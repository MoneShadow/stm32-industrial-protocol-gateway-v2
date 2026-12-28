# Bootloader 区（网关板副本）

Bootloader 运行在内部 Flash 起始地址 `0x08000000`，负责：

1. 读取 metadata，判断是否有待升级固件；
2. 从外挂 SPI Flash 的 staging 区（地址 `0x000000`）搬运固件到目标 APP 分区；
3. 校验整包 CRC32 和目标 APP 向量表；
4. 写回 metadata 并跳转目标 APP；
5. 升级失败时回退到升级前正常运行的 APP 分区。

本目录是从 `bootloader_V2/Boot` 复制出来的网关板副本，原有 Boot 工程保持不变。

网关板 SPI1 引脚：SCK=PA5，MISO=PA6，MOSI=PB5，外挂 Flash 模块 CS=PA0；PA4 保持高电平，用于停用板载 W25Q。

Bootloader **不包含串口下载逻辑**，固件的接收和 staging 写入由 [APP](../gateway-f407/README.md) 完成。Bootloader 跳转 APP 后不再运行，因此运行分区查询也由当前 APP 响应，Bootloader 不解析 `QMETA`。

## 目录与模块

```text
Boot/
├── Core/                      CubeMX 生成的外设初始化和入口
│   └── Src/main.c             调用 bootloader()
├── boot/
│   ├── boot.c                 升级流程、metadata 处理、失败回退
│   ├── boot.h                 bootloader() 接口
│   ├── jump/                  VTOR/MSP/中断清理和 APP 跳转
│   └── image/
│       ├── boot_image.c       向量表校验/加载、外挂 Flash 读取、内部 Flash 擦写
│       ├── boot_image.h
│       └── boot_image_buffer.*  旧的环形缓存模块（当前升级流程未使用）
├── bsp/
│   ├── metadata.c/.h          metadata 读写
│   ├── flash.c/.h             内部 Flash 分区擦除/字编程
│   ├── w25q64.c/.h            外挂 SPI Flash 驱动
│   └── uart_printf.c          printf → USART1
├── crc/                       CRC32（与 APP 共用同一算法）
├── STM32F407xx_FLASH.ld       分区地址和链接符号
└── .scripts/
    ├── build.py               构建封装
    └── flash.py               OpenOCD 烧录
```

## 内部 Flash 分区

| 区域 | 起始地址 | 结束地址（不含） | 大小 |
|---|---|---|---|
| Bootloader | `0x08000000` | `0x08010000` | 64 KiB |
| Metadata | `0x08010000` | `0x08020000` | 64 KiB |
| APP1 | `0x08020000` | `0x08080000` | 384 KiB |
| APP2 | `0x08080000` | `0x080E0000` | 384 KiB |
| Save（预留） | `0x080E0000` | `0x080F0000` | 128 KiB |

metadata 结构、`OTA_Flag` 和 `next_run` 的含义见 `gateway-f407/updata/bsp/metadata.h`。

## 升级流程

```text
读 metadata
  │
  ├─ OTA_Flag != 1 ── 选择有效 APP 分区（优先 next_run，其次另一个分区） ── 跳转
  │
  └─ OTA_Flag == 1
       ├─ 目标分区 = next_run；回退分区 = 另一个 APP 分区
       ├─ 校验 image_size（0 < image_size <= 384 KiB）
       ├─ 擦除目标 APP 分区一次
       ├─ 从 W25Q64 staging 地址 0 按 1 KiB 读取
       ├─ 每块累计 CRC32，并写入目标分区的对应偏移
       ├─ 比较整包 CRC32
       ├─ 校验目标 APP 向量表
       ├─ 写 metadata：OTA_Flag=0，next_run=目标分区
       └─ 跳转目标 APP

任一步失败：
  写 metadata：OTA_Flag=0，next_run=回退分区
  校验并跳转回退 APP
  回退 APP 无效时最后尝试目标 APP
  两个 APP 的向量表都无效时才停在 Bootloader
```

### 关键实现点

- 目标区擦除只在升级开始时执行一次，后续通过 `boot_image_flash_write(area, offset, data, len)` 按偏移写入；
- 写入按 32 位字进行，最后不足 4 字节的部分补 `0xFF`；
- 整包 CRC32 与 APP 侧一致，为 CRC-32/MPEG-2，覆盖有效固件 payload；
- 向量表检查包括：
  - MSP 在 SRAM 范围内；
  - Reset_Handler 具备 Thumb 位；
  - Reset_Handler 地址位于对应的 APP 分区范围内；
- 升级成功/失败、metadata 写入和 APP 跳转都在 `boot/boot.c` 中统一处理。

## metadata 写入行为

- 成功：`OTA_Flag=0`，`next_run` 保持目标分区；
- 失败：`OTA_Flag=0`，`next_run` 改为回退分区（升级前正常运行的 APP 分区）；
- `metadata_write()` 失败时会打印日志，但仍继续跳转目标/回退 APP；只有两个 APP 向量表都无效才停在 Bootloader；
- 无待升级时，`next_run` 指向的分区无效则尝试另一个有效分区；
- 待升级但 `next_run` 非法时，会尝试启动有效的 APP 并清理 OTA 标志。

## 当前运行分区查询

Bootloader 在启动阶段会读取 metadata，但不会通过串口提供分区查询。Host 的 `QMETA\r\n` 由当前运行的 APP 在其 OTA 任务空闲时响应：

- 当前分区优先通过 APP 的 `SCB->VTOR` 判断，异常时按编译时的 `APP_SLOT` 回退；
- 返回内容包括当前运行分区和 Bootloader 使用的同一份 metadata；
- Host 根据当前运行分区选择下一份 A/B 镜像；当前运行 APP1 时发送 APP2 镜像，当前运行 APP2 时发送 APP1 镜像；
- 查询协议细节见 [APP README](../gateway-f407/README.md#运行分区查询)。

## 编译和烧录

在 `Boot` 目录执行：

```bash
export PATH="$HOME/Environment/arm-gnu-toolchain-15.3.rel1-x86_64-arm-none-eabi/bin:$PATH"

cmake --preset Debug
cmake --build --preset Debug
python3 .scripts/flash.py
```

如果工作区目录被移动过，旧的 `build/Debug/CMakeCache.txt` 仍记录旧路径，需要先重新配置：

```bash
cmake --preset Debug --fresh
```

构建产物：

```text
build/Debug/bootloader_V2.elf
```

默认烧录探针为 CMSIS-DAP，目标为 STM32F4；脚本支持失败后复位探针并重试。

## 日志

Bootloader 的 `printf()` 通过 `bsp/uart_printf.c` 输出到 **USART1**。升级成功时会打印：

```text
crc32_OK
```

失败时会打印具体阶段错误，例如 `crc32_error`、`target flash write failed` 等；失败回退时会打印回退信息。

## 当前说明

- `boot/image/boot_image_buffer.c/.h` 是旧的环形缓存模块，当前升级流程已经改为在 `boot.c` 中使用局部 1 KiB 缓冲，不再调用该模块；源码暂时保留。
- 普通 APP 跳转要求目标 APP 向量表有效；Bootloader 不会跳向空白或无效向量表。
- `Save` 分区目前预留，没有用于保存运行状态或日志。

## 相关文档

- [工作区总 README](../README.md)
- [APP 区 README](../gateway-f407/README.md)
- [Host 上位机 README](../Host/README.md)
