# LoRa 采集节点首版

目标板为《LORA开发板原理图和PCB.pdf》所示的 **STM32G031F8P6**（TSSOP-20）板，板载 E22-400T22D。固件使用 STM32G0 CMSIS 和 STM32Cube LL，系统时钟为内部 HSI16。接线以本页为准，采集数据和轮询报文沿用《LoRa采集概要设计.md》。

## 编译和烧写

安装 Keil STM32G0xx Device Pack 1.2.0 和 Arm CMSIS 6.1.0 后，从仓库根目录导入本机 SDK 文件：

```powershell
.\node\import-sdk.ps1
```

1. 用 MDK 打开 `node/LoRaNode.uvprojx`，选择 **LoRa Node**。设备为 `STM32G031F8Px`，编译器选 **Arm Compiler 6**。
2. 给开发板供电。ST-LINK 接到板上 **SWD1**，1 脚 DIO（PA13）、2 脚 GND、3 脚 CLK（PA14）。若探头需要目标电压参考，将 `VTref` 接到板上 3.3 V。
3. 在 **Options for Target → Debug** 确认探头为 **ST-Link Debugger**，在 **Settings** 中确认端口为 **SW**。如果 Flash 算法列表为空，在 **Flash Download** 中添加 `STM32G0xx_64.FLM`（起始地址 `0x08000000`，64 KiB）。烧写设置用 **Erase Sectors**、**Program**、**Verify**。
4. 选择 **Project → Build Target**，然后点 **Flash → Download**。MDK 使用本工程的构建输出，可在 `node/build/mdk/` 找到 AXF 和 HEX。下载完成后复位开发板。

需要独立的 HEX 时，可使用 `node/build/mdk/LoRaNode.hex`，也可执行 `.\node\build.ps1` 生成 `node/build/LoRaNode.hex`。脚本默认使用 `C:/Keil_v5/ARM/ARMCLANG/bin` 下的 Arm Compiler 6，可用 `-ArmBin` 指定路径。

## 烧写后配置 E22

1. 将 **M0、M1 两个拨码都拨到 OFF**，交由 STM32 控制电平。接板载 Mini USB，把 **UART1 拨动开关**切到 CH340 一侧。按住 **PA0 功能键**（原理图 S3，PCB 丝印 S1-PA0），按 RESET 或重新上电，约 1 秒后松开。固件停留在 USB 配置模式。
2. 在开发板资料的 `7.LORA参考资料/LORAE22` 中打开 `RF_Setting(E22-E9X(SL)) V2.4`。选择板载 CH340 的 COM 口，配置连接为 **9600、8N1**。读取模块后设置下表，写入模块并读回核对。

   | 参数 | 设置 |
   | --- | --- |
   | 模块地址 | 四节点样机用十进制 **1～4**，域内唯一。固件支持 1～13，地址就是应答里的节点号 |
   | 信道 | 与网关一致。本次网关实测读回 **23**（十进制） |
   | 空速、网络 ID、密钥 | 与网关一致。本次网关实测空速 **2.4 kbps** |
   | 传输方式 | **定点传输** |
   | 接收 RSSI 附加字节、中继 | **关闭** |
   | 正常收发的 UART 波特率、校验 | 由固件读回后自动应用，首次联调可用 **9600、8N1** |

3. 关闭配置工具串口，松开 PA0 功能键后复位。固件上电进入配置模式，用 `C1 00 07` 读取寄存器 `0x00～0x06`，接收 10 字节回复，然后把 M1/M0 切到 **00** 等待轮询。后续改地址或信道重复以上操作，固件可在各节点复用。

配置工具首次读参无响应时，确认串口为当前板子的 CH340、UART1 开关在 USB 一侧，再点一次「读取参数」。网关实板曾在第二次读参成功。

板载 USB 以 9600、8N1 输出 `E22 config OK` 或配置错误原因。配置失败时 **LED1（PC15）** 闪烁，节点自动重读。进入正常收发后 LED1 常亮。配置桥接为双向缓冲转发，供用户在配置工具中直接读写 E22。PB7 接收 CH340C 的信号，固件关闭该脚内部上下拉。

## 接线与联调

| 信号 | 接线 |
| --- | --- |
| AI1 | **J8-4 / PA4 / ADC1_IN4**，同网 P1-4 和 Wi-Fi RST |
| AI2 | **J9-2 / PB2 / ADC1_IN10**，同网 P1-7 |
| DI1 | **P1-8 / PA11**，FT_fa 数字输入，同网 OLED J2-5 |
| DI2 | **P1-9 / PA12**，FT_fa 数字输入，同网 OLED J2-6 |
| E22 UART | USART2，PA2 TX、PA3 RX，AF1 |
| E22 模式脚 | PA6 → M0，PA1 → M1 |
| PC 配置端口 | 板载 CH340 / USART1，PB6 TX、PB7 RX，AF0 |

AI 范围为 0～板上 VDDA（标称 3.3 V），信号与板共地。PA4 同时接 Wi-Fi RST，使用 AI1 时保持 Wi-Fi 插座空闲。PA1、PA6 已连至 E22 模式脚，PB12、PB13 未引出。

DI 支持板子正常供电时的 0/5 V 逻辑，固件关闭内部上下拉。接 5 V 前先断电并从 J2 拔下 OLED 模块，信号与板共地。若信号断开时需要定义为低电平，可各接 10 kΩ 外部下拉。板子掉电时，外部 5 V 信号须断开或由接口隔离。

每路 ADC 丢弃切换后的首个转换，取后续 4 次的均值，再按 `(raw × 5000 + 2047) / 4095` 四舍五入，结果高字节先发。

例如节点地址为 7、信道为十进制 40，网关送给 E22 的定点查询为 `00 07 28 01 12 34`。AI1 原始值为 0、AI2 为 4095、DI1 高、DI2 低时，网关 STM32 应收到 `07 12 34 00 00 13 88 01 00`。把节点地址和信道改成另一组后复位，可用同一个 HEX 复验。

现板 AUX 未接 STM32，切换到正常模式后等待 100 ms，再清掉 USART2 残留输入。USART2 中断接收查询，按软件静默间隔判断帧结束，9600 和 115200 baud 下均为 5 ms。等待查询时 MCU 执行 WFI，并由独立看门狗处理主循环挂起。首次上板应验证配置读写、冷上电重试、查询应答和实际时延。

### 用节点 USB 查看查询

正常固件的 USB 串口只输出启动和配置状态。需要观察逐字节收发时，执行 `.\node\build.ps1 -UsbTrace`，生成独立的 `node/build/usb-trace/LoRaNode.hex`。在 Keil 下载时，也可在目标 **C/C++ → Define** 中追加 `NODE_USB_TRACE`，重新编译下载。

把节点板的 UART1 开关拨到 USB，关闭占用该 COM 口的 RF_Setting。用串口助手以 **9600、8N1、文本接收**打开节点板的 CH340 COM 口，松开 PA0 后按 RESET。启动后显示 `USB trace ON`。等待一整轮轮询，每个 `RX XX` 是 E22 交给节点 MCU 的一个查询字节，正常一组为命令 `01` 加两字节序号。出现 `TX ...` 表示节点已把该应答写给 E22。该日志可用于定位无线联调问题，正式构建时可去掉 `NODE_USB_TRACE`。

USB 联调构建在等待串口时保持 MCU 运行，便于通过 SWD 反复下载。旧版程序处于 WFI 睡眠时，实测 ROM 表读数可能异常，表现为首次烧录成功、再次连接时报 `Invalid ROM Table` 或器件不匹配。可用调试器先暂停 CPU 后下载联调版。常规构建保留 WFI。

主机协议测试可用支持 C99 的编译器运行：

```sh
cc -std=c99 -Wall -Wextra -Werror -I node/src node/tests/test_protocol.c node/src/node_protocol.c -o node_protocol_tests
./node_protocol_tests
```
