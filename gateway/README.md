# LoRa 网关固件

新版概要设计使用 STM32F103C8T6 开发板。四节点联调用 `LoRaGateway.uvprojx`，十三节点可按下文命令行方式构建。

## STM32G031F8P6 样机工程

实板标识为 `STM32 LORAWAN V3.0`。接线依据开发板资料中的 `6.原理图/LORA开发板原理图和PCB.pdf` 第 1 页原理图和第 2 页 PCB。网关轮询、上报和校验使用原有协议代码，板级驱动使用 STM32G0 的 CMSIS 设备头文件。

打开 `LoRaGatewayG031.uvprojx`，选择 `LoRa Gateway G031 4 Nodes`。本机已安装 Arm Compiler 6.22、`Keil.STM32G0xx_DFP 1.2.0` 和 `ARM.CMSIS 6.1.0`。有这三个组件的电脑直接打开工程即可编译，µVision 会从 Pack 生成 RTE 启动文件。工程预设 ST-LINK、SWD 和 `STM32G0xx_64.FLM`。按 **F7** 编译后按 **F8** 下载。烧录文件为 `gateway/build/mdk-g031/LoRaGatewayG031.hex`，MDK 下载和调试使用同目录的 `LoRaGatewayG031.axf`。

| 用途 | G031 板接线或操作 |
| --- | --- |
| ST-LINK | `SWD1` 第 1 脚 DIO（PA13）、第 2 脚 GND、第 3 脚 CLK（PA14）。若探针带 VTref 输入，将它接到板上 3.3 V，例如 P2-2。 |
| USB 供电和串口 | 供电拨到 USB，`SW1 / UART1` 拨到标有 USB 的一侧。板载 CH340 接 USART1 PB6 TX / PB7 RX。 |
| E22 UART | USART2，PA2 TX 接 E22 RXD，PA3 RX 接 E22 TXD。 |
| E22 模式脚 | PA6 → M0，PA1 → M1。两个拨码均置 OFF，交由 MCU 控制。 |
| 配置按键 | PA0 按键，PCB 丝印 `S1-PA0`，原理图标为 S3。按住它再按 `RESET` 进入配置模式。 |
| 配置状态 | `LED1` 为 PC15，启动配置有效时常亮，读取失败或配置不符时闪烁并重试。 |

配置模式和正常上报使用同一个 CH340 COM 口，分别为 **9600、8N1** 和 **115200、8N1**。释放 PA0 后再复位，才会从配置模式切回正常上报模式。

## STM32F103C8T6 工程

本工程面向资料 V4.0 中《LORA开发板原理图.pdf》第 1 页所示的 STM32F103C8T6 开发板，使用 `1.到货测试代码/Dome1-B` 提供的 STM32F10x 标准外设库和 CMSIS 启动文件。

打开 `LoRaGateway.uvprojx`，选择 `LoRa Gateway 4 Nodes`。工程固定使用 Arm Compiler 5、STM32F103C8 和 `Keil.STM32F1xx_DFP 2.4.1`，样机参数为 4 个节点、节点间隔 20 ms。随工程提供的 `LoRaGateway.uvoptx` 保存 ST-LINK、SWD 和设备包内置 Flash 算法的设置。

本机标准库已准备好。新克隆或清空 `gateway/build/` 后，在仓库根目录运行一次以下 PowerShell 命令，将板卡示例里的文件复制到工程使用的 `gateway/build/sdk/`：

```powershell
$kit = 'D:\Documents\Dev_board\STM32F103C8T6 LORA组网远程开发资料V4.0'
python .\gateway\build_firmware.py --demo (Join-Path $kit '1.到货测试代码\Dome1-B') --prepare-only
```

1. 给网关板供电。将 ST-LINK 接到 F103 板的 **SWD1**，1 脚 CLK（PA14）、2 脚 DIO（PA13）、3 脚 GND。若探头需要目标电压参考，将 VTref 接到板上 3.3 V，例如 P2-2。
2. 在 µVision 按 **F7** 编译。生成 `gateway/build/mdk/LoRaGateway.axf` 和 `LoRaGateway.hex`。
3. 按 **F8** 或选 **Flash → Download**，由 MDK 通过 ST-LINK 使用当前目标的 AXF 下载。完成后查看下载和校验结果。

### F103 命令行编译

需要单独生成 HEX 时，可在仓库根目录运行：

```powershell
$kit = 'D:\Documents\Dev_board\STM32F103C8T6 LORA组网远程开发资料V4.0'
python .\gateway\build_firmware.py --demo (Join-Path $kit '1.到货测试代码\Dome1-B') --node-count 4
```

如果 Keil 安装在其他位置，用 `--armcc-bin` 指定 Arm Compiler 5 的 `bin` 目录。命令行产物为 `gateway/build/gateway.hex` 和同目录的 `gateway.axf`。省略 `--node-count` 时默认轮询 13 个节点。节点间隔用 `--inter-node-gap-ms` 设置，默认 20 ms。

## 配置和接线

1. 将 M0、M1 拨码都置于 OFF，交由 STM32 控制。接网关板载 Mini USB，按住 PA0 配置按键复位或上电，约 1 秒后松开。网关停留在配置桥接模式。
2. 打开板卡资料里的 `RF_Setting(E22-E9X(SL)) V2.4`，选板载 CH340 的 COM 口，使用 `9600、8N1` 读取、写入并核对参数。网关模块地址必须设为 `0x0000`，否则启动自检失败。四块节点模块地址设为 `0x0001`～`0x0004`。
3. 五块 E22 使用相同的信道、空速、网络 ID 和密钥。选择定点传输，关闭接收 RSSI 附加字节和中继。保存后关闭配置工具的串口，松开 PA0 后复位网关。网关进入 E22 配置模式，只读已保存的本机地址、信道和串口参数，然后按读回值切到正常收发。
4. 网关轮询的目标地址按概要设计由节点号生成。E22 的本地寄存器只提供本机配置。更改域信道时，用配置工具改好五块模块并重启即可。

| 用途 | F103 开发板接线 |
| --- | --- |
| E22 UART | USART2，PA2 TX / PA3 RX |
| E22 模式脚 | PB5 → M0，PB4 → M1 |
| 板载 CH340 USB | USART1 PA9 TX / PA10 RX，配置模式 9600、8N1，上报模式 115200、8N1 |
| 配置状态 | PA15 板载 LED，启动配置有效时常亮，读取失败或配置不符时闪烁并重试 |

## 联调预期

- 四节点样机查询节点 1～4，十三节点版查询节点 1～13。每个节点发完查询后最多等 1 秒。收到有效应答或超时后，如果本轮还有节点待查，等 20 ms 再发下一条查询。间隔内继续接收同轮已查询节点的迟到应答。
- 最后一个节点应答或超时后立即上报一帧，从轮询完成时刻算满 1 秒开始下一轮。串口上报占用这 1 秒间隔的一部分。
- 串口帧长 92 字节，以 `AA 55 00 56` 开头。样机时间戳按约定使用 Unix `0`，待与实际使用的上位机核对。耗时字段按实际轮询时间以 0.1 秒为单位向下取整，超过字段范围时填 `FFFF`。节点 5～13 和本轮缺失节点的 6 字节槽位均填 `FF`。
- E22 的 UART 为 9600、8N1 时，四节点版全部离线的轮询耗时约 4.1 秒，约每 5.1 秒上报一帧。十三节点版全部离线时对应约 13.3 秒和 14.3 秒。接入节点后检查其位置上的 6 字节采样、CRC 及其它位置的缺失标记。
- 固件启用 IWDG，F103 按典型 LSI 频率计算复位周期约 4 秒。读取 E22 参数、等待节点应答和轮间等待时按 100 ms 间隔喂狗。若 USART 发送卡在 TXE 或 TC 等待，则由 IWDG 复位。

## 本机逻辑测试

在 Visual Studio 的 x64 Native Tools 命令提示符中进入仓库根目录，执行：

```bat
if not exist gateway\build mkdir gateway\build
cl /nologo /std:c11 /W4 /WX /DGATEWAY_NODE_COUNT=4 /Igateway\src /Fogateway\build\ /Fegateway\build\test_gateway.exe gateway\tests\test_gateway.c gateway\src\gateway.c gateway\src\e22_config.c
gateway\build\test_gateway.exe
```

去掉 `/DGATEWAY_NODE_COUNT=4` 可验证 13 节点配置，包括第 9 个节点的重复应答处理。
