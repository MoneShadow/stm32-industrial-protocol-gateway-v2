# STM32 工业协议网关

> 一套完整的小系统：**Bootloader + F407 网关 + F103 下位机 + PC 工具**。  
> PC 通过 Modbus TCP 读写 F407 网关；网关把风扇、LED 命令转成 CAN 发给 F103；PC 还可以通过 USART1 对 F407 进行 A/B 分区 OTA 升级。

一句话说明：

> PC 通过网线读写 F407 网关里的寄存器；网关把风扇、LED 命令转成 CAN 发给 F103；F103 执行后回 ACK，并周期上报温度、光照、风扇和 LED 状态。  
> OTA 时，PC 通过 USART1 把固件发给 F407 APP，APP 写入外挂 SPI Flash staging，再复位由 Bootloader 搬运到另一个 APP 分区。

---

## 1. 这个项目是什么

项目由以下部分组成：

- `Boot/`：网关板 Bootloader，负责读取 metadata、从外挂 SPI Flash 搬运固件并跳转 APP；
- `gateway-f407/`：F407 网关应用，运行 FreeRTOS + lwIP，提供 Modbus TCP 服务、CAN 收发和 OTA 接收；
- `node-f103/`：F103 下位机，裸机运行，接收 CAN 命令，控制风扇/LED，采集传感器；
- `Host/`：**OTA 上位机**，Python + PySide6，同时支持命令行模式；可查询当前运行分区；
- `host-computer/`：**Modbus 上位机**，Python + PySide6，显示状态、控制风扇和 LED；
- `Test/`：不依赖界面的 Modbus TCP 测试脚本，方便先验证通信。

### 已经能做什么

- PC 读取 7 个 Modbus 寄存器：温度、光照、风扇转速、LED 状态、命令结果、在线状态、协议版本；
- PC 写风扇转速 `0~3000` 和 LED 状态 `0/1`；
- F407 把写命令转成 CAN `0x301`；
- F103 执行命令，回 CAN ACK `0x401`；
- F103 默认每 3 秒上报状态 `0x101`，每 500 ms 发心跳 `0x201`；
- F407 缓存下位机状态，PC 读寄存器时直接读缓存；
- F407 支持 A/B 双 APP 分区，Bootloader 支持升级成功跳转和失败回退；
- 通过 USART1 接收 OTA 固件，校验分片 CRC16、整包 CRC32，写入外挂 SPI Flash staging；
- `Host/` 提供 OTA 固件发送、进度、日志和最终结果判定；
- Host 支持查询当前运行的 APP 分区和 metadata，用于判断下一次应发送 A 还是 B 镜像；
- 主机侧 OTA 协议与状态机有单元测试。

### 暂时不做什么

- 不是量产项目，没有登录、权限、固件签名、加密；
- Bootloader 本身不直接提供 UART 下载功能，只负责搬运 APP 写好的 staging 固件，也不响应分区查询；
- 不支持 Bootloader 自升级；
- 没有掉电保存，重启后寄存器恢复默认值；
- 温度和光照目前是 **ADC 原始值**，还没有做传感器标定；
- 风扇是开环控制，没有测速反馈；
- 两个 PC 工具目前都可以直接运行 Python 程序，但还没有统一做跨平台打包；
- OTA 使用外挂 SPI Flash 模块：板载 W25Q 的 MOSI 接在 PA7，与以太网 `ETH_CRS_DV` 冲突，当前由 PA4 拉高停用。

> 这是一个个人项目，先把整条链路跑通，再考虑看门狗、掉电保存、异常恢复这些产品化功能。

---

## 2. 系统结构

### Modbus TCP / CAN 链路

```text
PC Modbus 上位机 ──Modbus TCP──> F407 网关 ──CAN 500kbps──> F103 下位机
                                                                  │
                                                                  ├─ PWM  → 风扇
                                                                  ├─ GPIO → LED
                                                                  └─ ADC  → 热敏/光敏

F103 ──0x101 状态 / 0x201 心跳 / 0x401 ACK──> F407
```

### OTA 链路

```text
PC OTA Host ──USART1 115200──> F407 APP
                                   │
                                   ├─ 接收分片，校验分片 CRC16
                                   ├─ 写入外挂 SPI Flash staging
                                   ├─ 累计并校验整包 CRC32
                                   ├─ 写 metadata：OTA_Flag=1、next_run=目标分区
                                   └─ 复位
                                          │
                                          ▼
                                      Bootloader
                                          │
                                          ├─ 从 staging 读取
                                          ├─ 擦除并写入目标 APP 分区
                                          ├─ 校验整包 CRC32 和向量表
                                          └─ 写回 metadata 后跳转
```

PC 上有两个不同的上位机：

- `Host/`：**OTA 升级上位机**，走 USART1；
- `host-computer/`：**Modbus 状态/控制上位机**，走以太网。

### 组件说明

| 部分 | 运行位置 | 作用 |
|---|---|---|
| `Boot/` | F407 内部 Flash `0x08000000` | 启动引导、A/B 分区搬运和 CRC/向量校验 |
| `gateway-f407/` | F407 APP1/APP2 | Modbus TCP + CAN 网关 + OTA 接收 |
| `node-f103/` | F103 | CAN 从机、执行器控制、传感器采集 |
| `Host/` | PC | 当前分区查询、OTA 固件发送和结果确认 |
| `host-computer/` | PC | Modbus TCP 状态显示和风扇/LED 控制 |
| `Test/` | PC | Modbus TCP 命令行测试工具 |

---

## 3. 目录结构

```text
stm32-industrial-protocol-gateway-v2/
├── Boot/            F407 网关板 Bootloader（A/B 搬运）
├── gateway-f407/    F407 网关应用（APP1/APP2）
├── node-f103/       F103 下位机应用
├── Host/            OTA 上位机（PySide6 + CLI）
├── host-computer/   Modbus TCP 上位机（PySide6）
├── Test/            Modbus TCP 命令行测试工具
├── docs/images/     README 使用的接线和界面截图
└── README.md        本文件
```

各部分的详细说明：

- [Bootloader 说明](Boot/README.md)
- [F407 网关说明](gateway-f407/README.md)
- [F103 下位机说明](node-f103/README.md)
- [OTA Host 说明](Host/README.md)
- [Modbus 上位机说明](host-computer/README.md)
- [Modbus 测试工具说明](Test/README.md)

`build/`、`build_B/`、`Host/.venv/`、`host-computer/.venv/`、`__pycache__/` 是本地产物，不会提交到仓库。

---

## 4. 快速开始

下面命令默认从仓库根目录开始执行。

### 4.1 硬件和接线

- STM32F407 网关板、STM32F103 下位机板；
- 两个 CAN 收发器；
- 网线，PC 和 F407 在同一个网段；
- DAPLink 或 ST-LINK 下载器；
- 热敏电阻、光敏电阻、风扇、LED（可选）；
- **外挂 W25Q SPI Flash 模块**，用于 OTA staging。

外挂 SPI Flash 模块接线：

```text
W25Q 模块：
  SCK   -> PA5
  MISO  -> PA6
  MOSI  -> PB5
  CS    -> PA0
  VCC   -> 3.3V
  GND   -> GND
```

当前网关板上还有一颗板载 W25Q，它的 MOSI 接 PA7，而 PA7 同时是 RMII 以太网的 `ETH_CRS_DV`。因此：

- **不要用板载 W25Q 做 OTA；**
- PA4 当前输出高电平，用来停用板载 W25Q；
- OTA 使用接在 PB5/PA0 的外挂模块。

Bootloader 和 APP 的 SPI1 配置相同：SCK=PA5、MISO=PA6、MOSI=PB5、外挂模块 CS=PA0。

CAN 接线注意：

- CANH 接 CANH，CANL 接 CANL；
- **两块板的 CAN 收发器必须共地**；
- 总线两端按需要接 `120Ω` 终端电阻；
- 两边波特率都是 **500 kbps**。

![实际测试接线](docs/images/hardware-setup.jpg)

*实际测试时的整体接线，包含 F407 网关、F103 下位机、DAPLink、外挂 SPI Flash 模块、CAN 收发器和风扇。*

### 4.2 烧录 F103 下位机

```bash
cd node-f103
python3 .scripts/build.py
python3 .scripts/flash.py
cd ..
```

如果提示找不到 `arm-none-eabi-gcc`，先把工具链的 `bin` 目录加入 `PATH`。

### 4.3 烧录 Bootloader 和网关 APP A

网关应用现在链接在 APP1 分区，必须和 Bootloader 配合使用。第一次使用或重新分区后，先烧录 `Boot/`：

```bash
cd Boot
python3 .scripts/build.py
python3 .scripts/flash.py
cd ..
```

然后编译并烧录 APP A：

```bash
cd gateway-f407
python3 .scripts/build.py
python3 .scripts/flash.py
cd ..
```

默认 `APP_SLOT=A`，APP 烧录到 APP1（`0x08020000`）。`Boot/` 默认已经适配网关板的外部 Flash 引脚。

如果板子里残留旧的 OTA metadata，首次测试前可以先擦除 metadata 扇区（扇区 4，`0x08010000`），避免 Bootloader 按旧状态处理：

```bash
openocd -f interface/cmsis-dap.cfg \
  -c "transport select swd" -c "adapter speed 100" \
  -f target/stm32f4x.cfg \
  -c "init" -c "reset halt" \
  -c "flash erase_sector 0 4 4" \
  -c "reset run" -c "shutdown"
```

如果需要使用 ST-LINK，在 `Boot/` 或 `gateway-f407/` 目录下执行：

```bash
python3 .scripts/flash.py --probe stlink
```

### 4.4 构建网关 APP B 的 OTA 镜像

当前运行 APP A 时，OTA 目标分区是 APP2；需要准备一份按 `APP_SLOT=B` 链接的 `.bin`：

```bash
cd gateway-f407
cmake -S . -B build_B --fresh -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_TOOLCHAIN_FILE=cmake/gcc-arm-none-eabi.cmake \
  -DAPP_SLOT=B
cmake --build build_B
arm-none-eabi-objcopy -O binary build_B/gateway-f407.elf build_B/gateway-f407.bin
cd ..
```

生成的文件是 Host 发送的原始固件镜像：

```text
gateway-f407/build_B/gateway-f407.bin
```

### 4.5 用 OTA Host 升级

OTA Host 是 `Host/`，不是 `host-computer/`。GUI 需要 PySide6，命令行模式不依赖 GUI：

```bash
cd Host
python3 ota_host.py
```

GUI 启动后会自动查询一次当前运行分区；查询按钮在启动后 3 秒内和 OTA 期间不可用。当前运行 APP1 时应发送 APP B 镜像，当前运行 APP2 时应发送 APP A 镜像。也可以先单独查询：

```bash
python3 ota_host.py --query --port /dev/ttyACM0
```

命令行升级（同样在 `Host` 目录执行）：

```bash
python3 ota_host.py --cli --port /dev/ttyACM0 \
  --image ../gateway-f407/build_B/gateway-f407.bin
```

GUI 中或命令行中的串口对应网关的 **USART1**（115200 8N1）。正常升级时，应依次看到：

```text
OTA update success, rebooting...
crc32_OK
```

`OTA update success, rebooting...` 是 APP 写入 staging、写入 metadata 后的日志；`crc32_OK` 是 Bootloader 完成目标分区搬运和 CRC32 校验后的日志。Host 以后者作为最终确认。

![OTA Host 升级中显示当前运行分区](docs/images/ota-host-query.webp)

*OTA 升级过程中保留启动时查询到的当前运行分区、建议发送的镜像和 metadata；查询按钮在 OTA 期间禁用。*

![OTA Host 升级完成](docs/images/ota-host-success.webp)

*升级完成并收到 Bootloader 的 `crc32_OK` 后，界面提示重新查询当前运行分区。*

Linux 下需要串口权限；Windows 下串口模式需要安装 `pyserial`。更多参数和结果状态见 [Host/README.md](Host/README.md)。

### 4.6 配置网络

F407 默认地址：

```text
IP:      192.168.0.200
端口:    502
子网掩码: 255.255.255.0
```

PC 网卡配成同一网段，例如：

```text
PC: 192.168.0.100/24
```

确认能 ping 通：

```bash
ping 192.168.0.200
```

网关没有做 DHCP，也没有做网线热插拔检查，建议**先插好网线再上电**。

### 4.7 运行 Modbus 上位机

第一次运行需要装依赖：

```bash
cd host-computer
python3 -m venv .venv
.venv/bin/pip install PySide6==6.12.0 pymodbus==3.16.2
.venv/bin/python main.py
```

如果 `.venv` 已经存在，直接：

```bash
.venv/bin/python main.py
```

默认连接 `192.168.0.200:502`。网关 IP 变了的话，需要改 [modbustcp.py](host-computer/modbustcp.py) 里的默认参数。

界面说明和打包流程见 [host-computer/README.md](host-computer/README.md)。

![Modbus 上位机运行界面](docs/images/modbus-host.webp)

*Modbus 上位机运行界面：左侧显示 7 个寄存器，右侧设置风扇转速和 LED，日志区显示操作结果。*

### 4.8 用命令行测试 Modbus

在仓库根目录执行：

```bash
python3 Test/modbus_test.py
```

常用命令：

```text
read                读 7 个寄存器
fan 1500            写风扇 1500
led 1               写 LED 开
led 0               写 LED 关
watch 10 0.5        监视 10 秒，只打印变化
exit                退出
```

更完整的命令和原始报文见 [Test/README.md](Test/README.md)。

---

## 5. 数据怎么走

### 读寄存器

```text
PC 读 0x0000~0x0006
        │
        ▼
F407 直接读自己的设备状态缓存
        │
        ▼
返回 Modbus 响应
```

读寄存器**不会发 CAN 请求**。缓存由 F103 主动发来的 `0x101` 状态帧更新。

### 写风扇/LED

```text
PC 写 0x0002 或 0x0003
        │
        ▼
F407 生成 CAN 0x301
        │
        ▼
F103 执行，回 CAN 0x401 ACK
        │
        ▼
F407 更新 cmd_result
```

写寄存器后，Modbus 的回显只表示“网关收到了”，**不代表下位机已经执行**。真正结果看 `0x0004 cmd_result`：

| 值 | 含义 |
|---:|---|
| 0 | 成功：F103 回了成功 ACK |
| 1 | 在途：命令已发出，正在等 ACK |
| 2 | 失败：ACK 失败或 CAN 发送失败 |
| 3 | 超时：1 秒内没收到匹配的 ACK |

### CAN 报文

| ID | 方向 | 作用 | 周期 |
|---|---|---|---|
| `0x101` | F103 → F407 | 温度/光照/风扇/LED 状态 | 默认 3 秒 |
| `0x201` | F103 → F407 | 心跳 | 500 ms |
| `0x301` | F407 → F103 | 风扇/LED 命令 | 命令触发 |
| `0x401` | F103 → F407 | 命令 ACK | 收到命令后立即 |

F407 连续 1.5 秒没收到 `0x201`，会把 `online` 置为 1（离线）。

> 注意：`gateway-f407/docs/protocol.md` 里 `0x101` 写的是 500 ms，那是早期约定；当前 F103 默认 **3 秒**。需要修改时见 [node-f103/README.md](node-f103/README.md)。

更细的 CAN 字节格式见 [protocol.md](gateway-f407/docs/protocol.md)。

---

## 6. OTA 升级机制

### 6.1 Flash 分区

| 区域 | 起始地址 | 结束地址（不含） | 大小 |
|---|---|---|---|
| Bootloader | `0x08000000` | `0x08010000` | 64 KiB |
| Metadata | `0x08010000` | `0x08020000` | 64 KiB |
| APP1 | `0x08020000` | `0x08080000` | 384 KiB |
| APP2 | `0x08080000` | `0x080E0000` | 384 KiB |
| Save（预留） | `0x080E0000` | `0x08100000` | 128 KiB |

外挂 SPI Flash 的 staging 区从地址 `0x000000` 开始，不使用文件系统，直接按偏移存放固件有效 payload。

### 6.2 Metadata

metadata 位于内部 Flash `0x08010000`，包含 5 个 32 位字段：

| 字段 | 含义 |
|---|---|
| `image_size` | 有效固件大小，不包含 CRC32 字段 |
| `image_crc32` | 整包 CRC32，算法为 CRC-32/MPEG-2 |
| `firmware_version` | 固件版本；当前固定为 0 |
| `OTA_Flag` | 0=无待升级；1=有待升级 |
| `next_run` | Bootloader 优先启动的分区，同时也是 OTA 待升级目标：1=APP1，2=APP2 |

APP 准备升级时写入：

```text
OTA_Flag = 1
next_run = 另一个分区
image_size = 本次固件大小
image_crc32 = 整包 CRC32
firmware_version = 0
```

Bootloader 成功后写回 `OTA_Flag=0`、`next_run=目标分区`；失败时写回 `OTA_Flag=0`、`next_run=回退分区`，再跳回可用的 APP。

`OTA_Flag=1` 时，`next_run` 是本次待升级目标；无待升级时，`next_run` 通常等于当前运行分区。因此升级前要发送哪个 A/B 镜像，应以当前运行分区为准，不能把空闲时的 `next_run` 当作下一次升级目标。

### 6.3 查询当前运行分区

当前运行的 APP 通过 USART1 响应 ASCII 命令 `QMETA\r\n`：

```text
QMETA running=2 next_run=2 ota_flag=0 image_size=155800 image_crc32=0xFA509736 version=0 meta_ok=1
```

- `running`：当前运行分区，`1`=APP1，`2`=APP2，`0`=未知；
- 当前分区优先由 APP 的 `SCB->VTOR` 判断，异常时回退到编译槽位；
- metadata 来自 `metadata_read()`，`meta_ok=0` 表示读取失败；
- APP 只在 OTA 空闲时响应查询；OTA 进行中收到查询会忽略；
- 查询命令不含 `AA55`，不会进入固件包流程；
- Bootloader 跳转后不再运行，查询必须由当前 APP 回答。

### 6.4 升级流程

升级前先用 Host 查询当前运行分区：当前运行 APP1 时发送 APP2 镜像，当前运行 APP2 时发送 APP1 镜像。

1. 当前 APP 通过 USART1 接收 Host 的固件；
2. APP 按分片校验 CRC16，把有效 payload 写入外挂 Flash staging；
3. 全部 payload 收完后校验整包 CRC32，读取 EOT；
4. APP 写 metadata（`OTA_Flag=1`、`next_run=另一分区`），打印日志并复位；
5. Bootloader 读取 metadata，擦除目标 APP 分区一次，从 staging 按 1 KiB 分块搬运；
6. Bootloader 校验整包 CRC32 和目标 APP 向量表；
7. 成功则写回 metadata 并跳转目标 APP；失败则跳回升级前的 APP 分区。

只有当 APP1、APP2 的向量表都无效时，Bootloader 才会停留在启动状态；metadata 写入失败时会打印日志并尽量跳转可用 APP。

### 6.5 协议摘要

运行分区查询：

```text
Host -> APP: QMETA\r\n
APP -> Host: QMETA running=<1/2/0> next_run=<n> ota_flag=<n> image_size=<n> \
             image_crc32=0x<8hex> version=<n> meta_ok=<0/1>\r\n
```

```text
开始:      AA 55
固件大小:  4 字节小端
分片:      seq(2 LE) + length(4 LE) + payload + crc16(2 LE)
整包:      4 字节 CRC32（小端）
结束:      AA 55 04 00 00 00 31 4E (EOT)
```

- 分片 CRC16：CRC-16/CCITT-FALSE，默认只覆盖 payload；
- 整包 CRC32：CRC-32/MPEG-2；
- start/size 使用 `seq=0`，分片使用各自序号；
- ACK/NACK：`AA 55 type seq(2) status crc16(2)`；
- EOT 不回复任何帧；
- APP 的 OTA 日志和 Bootloader 的搬运日志都通过 USART1 输出。

更多协议、Host 参数和测试方式见 [Boot/README.md](Boot/README.md)、[Host/README.md](Host/README.md) 和 [gateway-f407/README.md](gateway-f407/README.md)。

---

## 7. 各部分说明

| 目录 | 说明 | 文档 |
|---|---|---|
| `Boot/` | 网关板 Bootloader 副本 | [Boot/README.md](Boot/README.md) |
| `gateway-f407/` | F407 网关应用（APP1/APP2） | [gateway-f407/README.md](gateway-f407/README.md) |
| `node-f103/` | F103 下位机 | [node-f103/README.md](node-f103/README.md) |
| `Host/` | OTA 上位机 | [Host/README.md](Host/README.md) |
| `host-computer/` | Modbus TCP 上位机 | [host-computer/README.md](host-computer/README.md) |
| `Test/` | Modbus TCP 命令行测试 | [Test/README.md](Test/README.md) |

---

## 8. 文档

- [Bootloader 说明](Boot/README.md)
- [F407 网关说明](gateway-f407/README.md)
- [F103 下位机说明](node-f103/README.md)
- [OTA Host 说明](Host/README.md)
- [Modbus 上位机说明](host-computer/README.md)
- [Modbus TCP 测试工具](Test/README.md)
- [CAN 协议和 Modbus 寄存器](gateway-f407/docs/protocol.md)

---

## 9. 当前状态

已经完成并验证：

- Bootloader 启动、A/B 分区搬运、整包 CRC32 校验、向量表校验和 metadata 写回；
- 通过 USART1 进行的正常 A/B OTA 升级；
- OTA Host 的 GUI、命令行模式和主机侧单元测试；
- Host 启动自动查询当前运行分区、查询按钮 3 秒门控和 OTA 期间禁用；
- 在查询功能启用后，使用默认 1024 字节分片完成 A→B 和 B→A OTA 回归；
- F407 网关的 Modbus TCP 服务、设备缓存、CAN 收发；
- F103 的状态帧、心跳、ACK、风扇 PWM 和 LED 控制；
- Modbus 上位机源码、命令行测试工具和编译/烧录脚本。

还需要继续做：

- 两个 PC 工具的跨平台打包（当前 Linux 包不能直接在 Windows 上运行）；
- 温度/光照传感器标定；
- 风扇测速和闭环控制；
- 看门狗、掉电保存、异常恢复；
- 固件版本管理、签名和加密等产品化功能。

---

## 10. 常见问题

### ping 不通网关

- PC 网卡是不是 `192.168.0.x`；
- 网线是不是插在 F407 网口；
- 网关是不是上电前就插好网线；
- 网关板子有没有正常供电。

### `cmd_result` 一直是 1 或 3

说明 F407 发了命令，但没收到 F103 的 ACK：

- F103 有没有上电、程序有没有跑起来；
- CAN 收发器有没有共地；
- 两边波特率是不是都是 500 kbps；
- CANH/CANL 有没有接反。

### `online` 一直是 1（离线）

说明 F407 没收到 F103 的心跳：

- F103 有没有在发 `0x201`；
- CAN 线有没有接好；
- F103 是不是停在 `Error_Handler()`。

### Modbus 上位机连接失败

- 先确认 `ping 192.168.0.200` 能通；
- 确认 F407 已经启动；
- 确认 [modbustcp.py](host-computer/modbustcp.py) 里的 IP 和端口；
- 先启动网关，再打开上位机。

### OTA 后不启动或反复回到 Bootloader

- 确认已经烧录 `Boot/` 中的 Bootloader，不能只烧网关 APP；
- 确认 APP A 烧录在 APP1，且 `APP_SLOT` 和 `next_run` 对应；
- 升级前先确认当前运行分区，并发送另一个分区对应 `APP_SLOT` 构建的镜像；
- 检查 metadata 是否残留旧状态；
- 确认 `Boot/` 使用的是网关板副本，而不是其他板子的旧 Bootloader。

### OTA 显示 `crc32_error` 或升级失败

- 确认外挂 W25Q 模块接在 PA5/PA6/PB5/PA0；
- 确认 PA4 保持高电平，板载 W25Q 不参与选中；
- 确认 Bootloader 和 APP 使用的是同一组 SPI1 引脚；
- 确认发送的 `.bin` 是按目标槽位 `APP_SLOT` 编译的；
- 确认 USART1 没有被其他程序占用。

### Host 无法启动 GUI

- 安装 PySide6：`pip install PySide6`；
- 无桌面环境时使用 `python3 Host/ota_host.py --cli ...`；
- Windows 下串口模式需要 `pip install pyserial`；
- Linux 下如果打不开 `/dev/ttyACM0`，检查 `dialout` 组和设备路径。

### 两个上位机搞混了

- `Host/`：OTA 升级，走 USART1；
- `host-computer/`：Modbus TCP 状态/控制，走以太网。

更多问题见各子项目的 README。
