# Host 上位机

面向本工程自定义 OTA 协议的 PC 上位机，提供 PySide6 (Qt) 图形界面和命令行模式。

上位机负责发送固件、接收应答/日志，也可以查询当前运行的 APP 分区和 metadata。目标 A/B 分区仍由设备根据 metadata 的 `next_run` 决定；查询结果用于帮助选择应发送的 APP1/APP2 镜像。

## 文件说明

- `ota_host.py`：程序入口，默认启动 Qt GUI；`--cli` 启动命令行模式。
- `ota_host_qt.py`：PySide6 (Qt) 图形界面、`OtaWorker` 升级线程和 `OtaQueryWorker` 查询线程。
- `ota_client.py`：OTA 状态机（开始、size、分片、整包 CRC32、EOT、等待设备日志）和运行分区查询。
- `ota_protocol.py`：CRC16/CRC32、分片帧、ACK/NACK 帧、镜像向量表检查和 `QMETA` 响应解析。
- `serial_transport.py`：串口传输层。Linux 下直接使用 `termios`；安装过 `pyserial` 时优先使用 `pyserial`。
- `tests/`：主机侧协议和状态机单元测试。

## 依赖

- Python 3.9+。
- GUI 需要 PySide6：

  ```bash
  pip install PySide6
  ```

- 命令行模式不需要 PySide6。
- Linux 下不需要 `pyserial`。
- Windows 下串口需要安装：

  ```bash
  pip install pyserial
  ```

如果使用虚拟环境，可以在 `Host` 目录下：

```bash
python3 -m venv .venv
source .venv/bin/activate
pip install PySide6
```

## 使用方法

### GUI

在 `Host` 目录：

```bash
python3 ota_host.py
```

选择串口、波特率（默认 115200）和固件 `.bin` 文件，点击“开始升级”。

界面支持：

- 串口列表刷新；
- 启动后自动查询一次当前运行分区；
- “查询当前分区”按钮和查询结果显示；
- 固件大小、CRC32、MSP、Reset_Handler 检查；
- 分片进度条；
- 设备日志显示；
- 升级结果确认（`crc32_OK`）或待确认提示。

查询按钮的交互限制：

- 程序启动后的 3 秒内不可用；
- OTA 升级期间不可用；
- 查询线程正在运行时不可用；
- 只有当前没有 OTA 任务且没有查询正在运行时才可用。

查询使用独立的后台线程，不改变 OTA 数据通路。如果点击“开始升级”时查询还在进行，上位机会先取消查询，等查询线程结束后再启动 OTA，确保 OTA 优先。OTA 流程结束后，界面会提示重新查询当前运行分区。

### 命令行

```bash
python3 ota_host.py --cli --port /dev/ttyACM0 --image /path/to/app.bin
```

可选参数：

```text
--baud 115200
--max-image-size 0x60000
--start-timeout 3
--erase-timeout 60
--fragment-timeout 5
--finish-timeout 15
```

退出码：

- `0`：收到 bootloader 的 `crc32_OK`，升级已确认；
- `2`：协议发送完成，但没有捕获到最终 bootloader 日志；
- `1`：升级失败或参数/串口错误。

### 查询当前运行分区（命令行）

查询模式不需要指定 `--image`，也不会发送固件；`--query` 隐含命令行模式，不需要再加 `--cli`：

```bash
python3 ota_host.py --query --port /dev/ttyACM0
```

可选参数：

```text
--baud 115200
--query-timeout 1.0
```

输出包含当前运行分区、建议发送的 OTA 镜像和 metadata。退出码：

- `0`：查询成功；
- `1`：查询失败或参数/串口错误。

`--query` 与 `--image` 不能同时使用。

### 串口权限

Linux 下当前用户需要能打开串口，例如需要加入 `dialout` 组，或者使用有权限的设备路径。

## 固件文件要求

上位机发送的是原始 `.bin` 固件，不是 `.elf`，也不需要在界面里填写 A/B 槽位。升级前先查询当前运行分区，再发送另一个分区的镜像：

| 当前运行分区 | 应发送的镜像 |
|---|---|
| APP1（A） | 用 `APP_SLOT=B` 构建的 APP2（B）镜像 |
| APP2（B） | 用 `APP_SLOT=A` 构建的 APP1（A）镜像 |

当前运行的 APP 会根据自身编译槽位把 metadata 的 `next_run` 写成另一分区；发送错误槽位构建的镜像时，Bootloader 的目标向量表检查会失败并回退，仍应先用查询确认，避免无效升级。

在工作区中构建 B 槽位 `.bin` 的示例（在 `Host` 目录执行）：

```bash
cd ../gateway-f407
cmake -S . -B build_B --fresh -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_TOOLCHAIN_FILE=cmake/gcc-arm-none-eabi.cmake \
  -DAPP_SLOT=B
cmake --build build_B
arm-none-eabi-objcopy -O binary build_B/gateway-f407.elf build_B/gateway-f407.bin
cd ../Host
```

需要确保 `arm-none-eabi-objcopy` 在 `PATH` 中（工具链设置见[工作区总 README](../README.md)）。

上位机发送前会检查：

- 文件大小不超过当前 APP 分区上限（默认 384 KiB）；
- 向量表 MSP 在 SRAM 范围内；
- Reset_Handler 有 Thumb 位，且在 APP 分区范围内。

目标槽位是否匹配由设备 bootloader 在搬运后再次检查。

## 协议概要

### 运行分区查询

```text
Host -> APP: QMETA\r\n
APP -> Host: QMETA running=<1/2/0> next_run=<n> ota_flag=<n> image_size=<n> \
             image_crc32=0x<8hex> version=<n> meta_ok=<0/1>\r\n
```

- `running`：当前运行分区，`1`=APP1，`2`=APP2，`0`=未知；
- 当前分区由 APP 根据 `SCB->VTOR` 判断，异常时回退到编译槽位；
- `meta_ok=0` 表示 APP 读取 metadata 失败，其余 metadata 字段为 0；
- 查询只在 APP 的 OTA 状态机空闲时响应，OTA 期间忽略查询；
- 查询命令不含 `AA55`，不会进入固件接收流程；Bootloader 不响应查询。

### OTA 协议

```text
开始:      AA 55                              -> 设备回 start ACK
固件大小:  4 字节小端                          -> 设备预擦除后回 size ACK
分片:      seq(2 LE) + length(4 LE) + payload + crc16(2 LE)
                                               -> 每个分片回 ACK/NACK
整包:      4 字节 CRC32（小端）
结束:      AA 55 04 00 00 00 31 4E (EOT)
```

- 分片 CRC16：CRC-16/CCITT-FALSE，默认只覆盖 payload；
- 整包 CRC32：CRC-32/MPEG-2，覆盖完整 `.bin`；
- ACK/NACK：`AA 55 type seq(2) status crc16(2)`，CRC16 覆盖 `type + seq + status`；
- EOT 不回复任何帧；
- 分片收到 CRC NACK 时，上位机自动重发同一片，默认最多重试 3 次。

## 结果判定

上位机通过设备串口日志确认最终结果：

- 捕获到 bootloader 的 `crc32_OK`：判定升级已确认；
- 只捕获到 APP 的 `OTA update success, rebooting...`，未捕获到 `crc32_OK`：提示结果待确认；
- 捕获到 `crc32_error`、`upgrade failed`、`rollback` 等：提示升级失败。

设备日志文案如果修改，需要同步更新 `ota_client.py` 里的 `FAILURE_MARKERS` 和 `crc32_OK` / `OTA update success` 判定。

## 注意事项

- size ACK 是在设备预擦除 W25Q staging 之后才发出的，上位机等待 size ACK 的默认超时是 60 秒。
- 如果中途超时、拔线或失败，设备可能停留在等待数据的协议状态，需要给板子复位后重新升级。
- 串口打开后默认等待 0.3 秒再发送开始标志，避免设备刚复位时吞掉起始帧。
- 升级过程中不要同时用其它程序占用串口。
- GUI 需要图形环境；无桌面环境可以使用 `--cli` 模式。
- 查询需要当前 APP 已启动并空闲；设备在 Bootloader 或 OTA 期间不会响应查询。
- 查询响应使用同一 USART1，但上位机只在 OTA 空闲时发送 `QMETA`。

## 测试

在 `Host` 目录执行：

```bash
python3 -m unittest discover -s tests -v
```

当前共 18 项主机侧测试，覆盖协议、升级状态机、`QMETA` 响应解析、查询超时/取消和查询结果显示。

## 相关文档

- [工作区总 README](../README.md)
- [Bootloader README](../Boot/README.md)
- [APP README](../gateway-f407/README.md)
