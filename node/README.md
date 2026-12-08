# LoRa 采集节点 STM32F103C8T6 版

目标板为《LORA开发板原理图.pdf》所示的 **STM32F103C8T6** 开发板，板载 E22-400T22D。固件使用开发板 `Dome1-B` 示例中的 STM32F10x 标准外设库和 CMSIS，系统时钟用板载 8 MHz 晶振经 PLL 倍频至 72 MHz。采集数据和轮询报文按《LoRa采集概要设计.md》。

## 编译和烧写

安装 Keil STM32F1xx Device Pack 2.4.1 和 Arm Compiler 5.06 update 7 后，从仓库根目录导入开发板示例里的库文件：

```powershell
$kit = 'D:\Documents\Dev_board\STM32F103C8T6 LORA组网远程开发资料V4.0'
.\node\import-sdk.ps1 -Demo (Join-Path $kit '1.到货测试代码\Dome1-B')
```

1. 用 MDK 打开 `node/LoRaNode.uvprojx`。普通版选择 **LoRa Node**，查看查询日志时选择 **LoRa Node USB Trace**。两者均使用 `STM32F103C8` 和 **Arm Compiler 5**。
2. 给开发板供电。按 F103 原理图把 ST-LINK 接到板上 **SWD1**，1 脚 CLK（PA14）、2 脚 DIO（PA13）、3 脚 GND。若探头需要目标电压参考，将 `VTref` 接到板上 3.3 V，例如 P2-2。
3. 在 **Options for Target → Debug** 确认探头为 **ST-Link Debugger**，在 **Settings** 中确认端口为 **SW**。工程使用 F1 设备包的 `STM32F10x_128.FLM`，固件链接在 `0x08000000` 起始的 64 KiB Flash 内。烧写设置用 **Erase Sectors**、**Program**、**Verify**。
4. 选择 **Project → Build Target**，然后点 **Flash → Download**。普通版的 AXF 和 HEX 位于 `node/build/mdk/`，跟踪版位于 `node/build/mdk-usb-trace/`。下载完成后复位开发板。

需要普通版 HEX 时，执行 `.\node\build.ps1` 生成 `node/build/LoRaNode.hex`。脚本默认使用 `C:/Keil_v5/ARM/ARMCC/bin` 下的 Arm Compiler 5，可用 `-ArmBin` 指定路径。

## 烧写后配置 E22

1. 将 **M0、M1 两个拨码都拨到 OFF**，交由 STM32 控制电平。接板载 Mini USB，使用 USB 供电时把电源拨到 USB。按住 **PA0 功能键**（原理图 S3），按 RESET 或重新上电，约 1 秒后松开。固件停留在 USB 配置模式。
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

配置工具首次读参无响应时，确认串口为当前板子的 CH340，再点一次「读取参数」。网关实板曾在第二次读参成功。

板载 USB 以 9600、8N1 输出 `E22 config OK` 或配置错误原因。配置失败时 **PA15 LED** 闪烁，节点自动重读。进入正常收发后 PA15 LED 常亮。配置桥接为双向缓冲转发，供用户在配置工具中直接读写 E22。节点固件只用 `C1` 读取保存参数。已配置的同一块 E22 在重新烧写 STM32 后可直接使用。

## 接线与联调

| 信号 | 接线 |
| --- | --- |
| AI1 | **P2-3 / PA1 / ADC1_IN1** |
| AI2 | **J8-4 / PA6 / ADC1_IN6**，与 SPI1_MISO 复用 |
| DI1 | **P1-1 / PB12**，浮空数字输入，外接 10 kΩ 下拉到 GND |
| DI2 | **P1-2 / PB13**，浮空数字输入，外接 10 kΩ 下拉到 GND |
| E22 UART | USART2，PA2 TX、PA3 RX |
| E22 模式脚 | PB5 → M0，PB4 → M1 |
| PC 配置端口 | 板载 CH340 / USART1，PA9 TX、PA10 RX |

AI 范围为 0～3.3 V，且不得超过板上实测 VDDA。外部信号与板共地。AI2 使用期间，PA6 由 ADC 采样。

普通版和跟踪版均将两路 DI 配为浮空输入，关闭内部上下拉。每路各焊一只 10 kΩ 电阻到 GND，信号断开时读 `0`。电阻焊接前，悬空读数不确定。接 5 V 数字信号时，节点须正常供电并与信号源共地。

每路 ADC 丢弃切换后的首个转换，取后续 4 次的均值，再按 `(raw × 5000 + 2047) / 4095` 四舍五入，结果高字节先发。

例如节点地址为 7、信道为十进制 40，网关送给 E22 的定点查询为 `00 07 28 01 12 34`。AI1 原始值为 0、AI2 为 4095、DI1 高、DI2 低时，网关 STM32 应收到 `07 12 34 00 00 13 88 01 00`。把节点地址和信道改成另一组后复位，可用同一个 HEX 复验。

现板 AUX 未接 STM32，切换到正常模式后等待 100 ms，再清掉 USART2 残留输入。USART2 中断接收查询，按软件静默间隔判断帧结束，9600 和 115200 baud 下均为 5 ms。等待查询时 MCU 执行 WFI，并由独立看门狗处理主循环挂起。首次上板应验证配置读写、冷上电重试、查询应答和实际时延。

### 用节点 USB 查看查询

普通版的 USB 串口只输出启动和配置状态。Keil 选择 **LoRa Node USB Trace** 后，按 F7 编译、F8 下载。命令行也可执行 `.\node\build.ps1 -UsbTrace`，生成 `node/build/usb-trace/LoRaNode.hex`。

关闭占用该 COM 口的 RF_Setting。用串口助手以 **9600、8N1、文本接收**打开节点板的 CH340 COM 口，松开 PA0 后按 RESET。启动后显示 `USB trace ON`。等待一整轮轮询，每个 `RX XX` 是 E22 交给节点 MCU 的一个查询字节，正常一组为命令 `01` 加两字节序号。出现 `TX ...` 表示节点已把该应答写给 E22。

USB 跟踪版等待串口时保持 MCU 运行，普通版使用 WFI 进入 Sleep，由 SysTick 或 USART2 中断唤醒。

主机协议测试可用支持 C99 的编译器运行：

```sh
cc -std=c99 -Wall -Wextra -Werror -I node/src node/tests/test_protocol.c node/src/node_protocol.c -o node_protocol_tests
./node_protocol_tests
```
