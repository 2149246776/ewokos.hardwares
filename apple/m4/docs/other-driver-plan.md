# 其他驱动路线（阶段 4）

> 状态（2026-12-22 真机）：kernel/ramfs/NVMe ANS2/帧缓冲日志、displayd DCP
> 1920x1080、USB2+USB3 Hub 枚举、SMC RTKit init/write、SPMI PMU 只读探测、
> powerd reboot 与 SYS_PLATFORM_CTL reset、帧缓冲 console（单 ttyd +
> fb_owner 接管）均已真机验证；QEMU 覆盖 USB HID/MSC(FAT32) 与网络 DHCP。
> 仍待现场条件：屏幕观感、外接 USB HID/MSC 设备、以太网线（tg3 link/DHCP）、
> SMC shutdown 的物理按键恢复。高风险真机操作仍须保留 WD1 守卫。

## 已有基础

- **控制台输出**：内核帧缓冲控制台 + `m4logd` NVMe 日志与 `ttyd` 用户态
  帧缓冲 console 均已真机验证（单实例 ttyd 启动后设置 `fb_owner=1`，内核停止绘制
  避免覆盖 login 画面）；UEFI `EwokLog` 变量持久通道因 U-Boot runtime 限制禁用。
- **电源/复位**：`system/drivers/powerd/powerd.c` 提供 `/dev/power0`（与 8gen3 接口一致）：
  - `read` 返回 `[0,0,0]`（无电池，隐藏状态栏电池控件）；
  - `devcmd /dev/power0 reboot`（root/sys）按 Linux apple_wdt 序列写 WD1
    （`CTRL=RESET_EN, BITE=0, CUR=0`）触发整机复位；
  - `devcmd /dev/power0 shutdown` 通过 SMC/RTKit 与 SPMI PMU 完成关机（见下）；
  - 运行期 `powerd` 只有在 `/tmp/display_ok` 出现（`displayd` 成功完成
    display bringup 后写入）才每秒 ping WD1 CUR=0 保活 loader 守卫；
    `displayd` 黑屏失败/挂死时 marker 不会出现，77s loader 守卫到期自动复位回 Linux。
    `powerd` 在 `init.ramfs.rd` 中排到最后启动，`displayd` 也只在 bringup 成功后
    才调用 `ipc_ready()`，避免早期失败绕过看门狗。
  - 已编入默认 ramfs profile；QEMU 变体不用于电源测试。

## 硬件事实（来自 2026-12-20 真机采集）

| 子系统 | 现场信息 | 难点 |
|---|---|---|
| 显示 | `APPLE_M4_FB_DEFAULT_PHYS=0x103e5300000` simple-framebuffer（640x1136, stride 0xa00, x8r8g8b8）；DCP `286e00000`/`30ae00000`/`48ae00000` 多组 + 多个 DART + I2C `3ad014000`/`3ad01c000` + DP PHY；Linux 日志 `DP-1 connected` | DCP 需 RTKit 协处理器固件/邮箱；早期不可行；可先用 simple-framebuffer |
| USB | 4 个 DWC3：`402280000.usb`/`40a280000.usb`/`412280000.usb`/`41a280000.usb`，CIO/PHY 多组 + Apple DART；现场 Keychron Z7 Max (3434:0404) 在 xhci-hcd 上 | 需要 xHCI + DART + DWC3/PHY 初始化 + HID；工作量大 |
| NVMe | `apple,t8132-nvme-ans2`：ANS2 `0x4c5cc0000`，ans mailbox `0x481600000`，idle `0x483000000`，SART `0x485c50000`，依赖 RTKit/固件协处理器 | 非普通 PCIe NVMe 控制器；需要 RTKit 固件握手与 SART；早期不可移植 |
| SMC | `38c600000.smc`（RTKit），Linux `macsmc-reboot` 负责关机/重启 | 关机需 RTKit；复位可先用 WD1（powerd） |

## 建议顺序（获许可后）

1. **先完成真机 kernel/ramfs/network 验证**（当前阶段 0-3）。
2. **USB HID 键盘 + 用户态帧缓冲 console**：建立交互式 shell/登录，便于后续驱动调试；
   可先参考 8gen3 的 xhci/hid 代码结构，但 M4 需补 DART 映射与 PHY 初始化。
3. **NVMe ANS2**：若需要持久 rootfs（ext3/ext4 根盘），评估 Linux apple-nvme/RTKit 邮件环与
   SART 映射；否则可长期以 initramfs 运行并把持久数据放 gpu/shm/网络。
4. **DCP 显示/SMC 关机**：工作量最大，最后再做。

## 已实现/待真机验证（2026-12-21 离线阶段）

- **前置内核缺陷修复**：`kernel/platform/aarch64/arch/common/src/interrupt.S`
  的向量表在 SAVE_IRQ_CONTEXT 之前执行 `DEBUG #...`，写 x28/x29，导致
  Apple M4 EL0 FIQ 定时器抢占时破坏用户态 x28，进而使 `ext3_read_inner`
  在读取 `/sbin/core` 时误跳到空 `read_runs_phys`。已禁用向量表 DEBUG
  前导；同时移除 `svc.c`/`irq.c` 中会反复改写 WD1 的临时 marker。
- **WD1 守卫运行期保活 + SMC shutdown**：`system/drivers/powerd/powerd.c`
  在真机启动后通过 vdev loop 线程周期性 ping WD1（写 CUR=0），保留
  loader 武装的 77s one-shot 守卫：EwokOS 正常运行时不会复位，
  内核/驱动卡死后会停止 ping 并自动回到 Linux。`shutdown` 复用 displayd
  的 ASC/RTKit/SMC 客户端源码（同目录 `../displayd/{asc,rtkit,smc,...}.c`），
  按 Linux `macsmc-reboot` 写入 SMC `MBSE`=`offw`（准备）、
  SPMI PMU（`nub-spmi0` USID 0xe）`boot_stage=0` 与 `shutdown_flag`
  bit3=1，再写入 `MBSE`=`off1`（掉电）；关机前按 `apple_smc_enter_atomic`
  写 1 字节 `NTAP=0` 关闭 SMC 通知。仍需真机验证。
- **USB HID + 串口/帧缓冲 console**：
  - 新增 `system/libs/bsp/src/{dwc3.c,xhci.c,bsp_usb.c}`（以及本地
    `bsp_usb.h`/`bsp_usbbt_stub.c`），实现 M4 固定 host-only DWC3
    `dwc3_2` + `atcphy2` 的 PMGR 上电、ATC PHY 初始化（ADT tunables）、
    DWC3 host 复位/PRTCAP/CIO 配置、双 DART 映射（stream 0/1）与轮询
    xHCI 控制器；复用共享 `usbhostd` 进行枚举、hub/HID 分离与
    `hid_keybd`/`hid_moused` 分发。Linux 成功启动日志
    （`gpio-06/recovery-kernel.log`）确认该控制器 `412280000.usb` 的根端口
    后接 Apple USB2 Hub（05ac:800b，2 端口）与 USB3 Gen2 Hub（05ac:800c），
    现场 Keychron Z7 Max 以 full-speed 挂在 USB2 hub 的 1 号口，需走 xHCI
    TT/Hub 路径；驱动已按该拓扑复用共享 hub 枚举逻辑。
  - `system/drivers/ttyd/ttyd.c` 在真机上从 PL011 切换到 UEFI
    simple-framebuffer（支持 32/24/16bpp、8x16 字体，支持基础 ANSI
    clear/home/cursor/line-erase 序列，避免 login 输出转义字符干扰画面）
    输出，并通过 `/dev/keyb0` 读取 HID 键盘 ASCII 流；QEMU 仍走原 PL011 路径。
  - 真机 USB bring-up 前按 `t8132-j773g.dts` 的 pinctrl_ap hog 配置
    `usb3hub-flash-oe`（pin 101，扁平 208）与 `usb3hub-reset`（pin 198，
    扁平 305）为输出高，避免 SoC 复位后前置 USB hub 停在复位态；QEMU 路径
    不执行该 GPIO 初始化。
  - `init.ramfs.rd` 已加入 ttyd/powerd/displayd/usbhostd/hid_keybd/
    hid_moused；EFI bundle 已包含对应二进制。USB MSC 自动挂载路径由
    移植时遗留的 `/drivers/8gen3/usbfat32fsd` 改为 `/drivers/m4/usbfat32fsd`，
    同时把 `usbfat32fsd` 加入 M4 system 构建与 initramfs。QEMU xHCI 测试
    已新增 `usb-storage` 设备、生成有效 FAT32 镜像并断言 `bsp_usb: msc ready`
    与 `mscprobe: M4USB_OK`，验证 MSC 枚举、FAT32 挂载和文件读取。
  - QEMU：`make -C hardwares/apple/m4/efi PROFILE=qemu qemu-test` 通过；
    新增 `PROFILE=qemu qemu-usb-test`（QEMU `qemu-xhci` + `usb-kbd`）通过，
    验证了同一份 xHCI/usbhostd/hid_keybd 枚举路径（`QEMU_USB_TEST_PASS`）。
- **NVMe ANS2 起步**：新增 `system/libs/bsp/src/bsp_sart.c` +
  `include/bsp/bsp_sart.h`（Apple T8132 SART v3，0x485c50000，16 条目，
  保留 bootloader protected 条目，提供 allow-list add/remove）。新增
  `system/libs/bsp/src/bsp_nvme.c`：PMGR 上电/ANS 复位、通过共享
  ASC/RTKit（`displayd/{asc,rtkit,m4_plat,adt_stub,...}.c` 编入 libbsp）
  启动 ANS 协处理器并等待 `BOOT_STATUS=0xde71ce55`、配置 Apple 线性
  SQ + NVMMU TCB 队列、identify 控制器/命名空间、创建 1 组 admin/IO
  队列，并以 128 KiB bounce buffer + PRP/PRP-list 实现同步 block
  read/write/flush；SART 仅用于 RTKit 共享内存，已适配
  `rtkit.c` 的非预分配 SART buffer 路径。驱动尚未在真机验证。
  支持命令超时/错误后的控制器 disable/re-enable、队列与 TCB 重建
  恢复路径。**2026-12-26 真机 NVMe 零拷贝/SG 已通过**：
  `bsp_nvme_caps()` 返回 `PHYS|SG=0x3`，实现 `read_phys`/`write_phys`/
  `read_sg`（PRP1/PRP2/PRP-list，4 KiB 页；单命令最多 2049 页，超限自动
  分块）；真机 `/bin/m4avtest nvme` 验证 1/2/3/16/240 块 cached DMA
  零拷贝读写、虚拟路径及三段散列 `read_sg` 全部成功，数据逐字节匹配；
  `sdfsd` 内部 RA/scatter 缓冲和 `devcmd` 客户端零拷贝路径补 cache
  clean/invalidate，非 4 KiB 对齐/短尾请求回退普通缓冲读。**APST 真机实测**：
  Identify Controller 显示 `APSTA=0`、`NPSS=0`（ANS2 仅暴露 PS0，无 APST/
  额外睡眠状态）；驱动启动时解析 NPSS/APSTA/PSD，若支持则显式 Set Features
  (APSTE=0)、Get Features 回读，并通过 `bsp_nvme_power_report()` /
  `bsp_sdfsd_cmd apst` 报告；真机输出
  `apst=unsupported apsta=0 npss=0 sleep=PS-1`。shutdown 尚未实现。
  另新增 `/bin/m4nvmetest`（ramfs 可选运行）：调用 `bsp_nvme_init()` 并
  打印 stage/CC/CSTS、容量、block size 及 LBA0 前 16 字节，便于真机
  首次 bring-up 时快速确认 ANS RTKit/NVMMU/队列状态。
  真机 GPT 取证确认 M4 NVMe 为 4Kn（`sector_size=4096`），公共
  `sdfsd.c` 已改为按设备 LBA 解析 GPT、按字节区间访问 NVMe 并兼容
  1024/2048/4096 字节 ext3 块（详见 `shared-code-changes.md` 第 4 节，
  待用户审批）；这使 `sdfsd -n` 的 4Kn rootfs 探测不再越界/错位。
  2026-12-21 离线对照 T8132/NVMMU 参考实现修正：`NVMMU_TCB_STAT` 地址为
  `0x29120`（按 cid 取 packed status），admin/IO 队列统一 64 深度，
  `MAX_PEND_CMDS_CTRL=63|(63<<16)`，create SQ 后补 M4 必写的
  `IOQ_CQES(0x1208)`/`IOQ_CMDS(0x1200)`，`LINEAR_SQ_CTRL` 用读改写
  置 EN 位以保留其他配置，TCB `len` 取完整 `cdw12`、
  `dma_flags` 按 opcode 奇偶设置，先 invalidate TCB 再回 CQ doorbell；
  RTKit 命令等待期间轮询 syslog，启动后清除 deadline；PMGR 上电/reset
  提前到 SART/ASC 访问之前。随后再次对照 M4 bootloader 参考，将寄存器拆成
  两个映射：NVMe 用 ADT reg[9] `0x4c5cc0000`，NVMMU 用 ADT reg[3]
  `0x485cc0000`（`NVMMU_NUM/TCB_BASE/TCB_INVAL/TCB_STAT` 全部改走 NVMMU
  基址），并在控制器 disable/enable 等待 `CSTS.RDY` 时轮询 RTKit。
- **GPIO**：`system/libs/bsp/src/bsp_gpio.c` 已替换 stub，实现 M4
  AP/SMC/AOP/SIO 四个 pinctrl GPIO bank（扁平 pin 0..330）的输入/输出
  模式、上下拉与读写；AP `nub_gpio`（offset 0x90）与 SIO `gpio`
  （offset 0x120）PMGR 域已上电。
  2026-12-21 离线对照参考补齐：识别 GPIO 配置寄存器 LOCK(bit21) 并跳过
  锁定脚写入；输出模式清除 `INPUT_ENABLE`，输入模式使用
  `MODE_IN_OFF(7<<1)|INPUT_ENABLE(1<<9)`。
- **USB ATC PHY 离线修正（2026-12-21）**：对照 m1n1 `atc.c/atc.h` 的
  T8122 代寄存器定义，修正 `dwc3.c` 的 `ACIOPHY_LANE_MODE`/`ACIOPHY_CROSSBAR`
  偏移（0x48/0x4c → 0x60/0x64）、CFG0 common small/big/clamp 值位与 override 顺序、
  补齐 `AUS_COMMON_SHIM_BIAS(0x0a00).BGBIAS_OV`，以及 USB2PHY SIG
  (`0x01c1000f`)/MISCTUNE(`0x008c0813`) 主机校准值；RCAL 超时改为返回失败。
  2026-12-21 再次对照 T8122 `atc_usb3_init_t8122` 去掉旧代 PHY 专属写操作：
  `AUSPLL_FSM_CTRL`/`AUSPLL_APB_CMD_OVERRIDE`/`ACIOPHY_SLEEP_CTRL` TX
  override/`ACIOPHY_CFG0` RX override/`CIO3PLL_CLK_CTRL` 以及 RX PMAFSM
  PCS 覆盖；T8122 只做 tunables、CFG0/SHIM_BIAS、lane/crossbar 与 RCAL。
  同时按 ADT `tunable_USB2PHY_HOST`（值 `0x7003`）与 Linux `phy-apple-atc`
  修正 USB2 PHY 主机模式：`USB2PHY_SIG` 位 14:12 置 7（`7<<12`），不再
  覆盖旧代裸值 `0x01c1000f`；`MISCTUNE` 仅清 gate-off 位，不再整字写
  `0x008c0813`。
- **DART/SPMI/网络/USB 离线修正**：`bsp_dart_hw_activate` 按 Linux
  `apple_dart_hw_reset` 清全部 stream TCR/TTBR、向 `ENABLE_STREAMS` 写全 1
  全局使能、清 ERROR/ERROR_MASK、逐流刷 TLB，再配置目标 SID 的 TTBR
  `1|(top_phys>>12)`/TCR `0x9`；初始化阶段也先使能目标 SID（对齐参考
  `dart_init`），保证映射阶段的 TLB invalidate 命令在 stream 使能状态下执行；`xhci_dma_init` 的 64KB 对齐 padding 改按
  物理地址计算（M4 RAM_BASE 仅 16KB 对齐，DMA_V_BASE 低 16 位为 0，原按 VA
  计算会导致 ring 跨 64KB 边界）；tg3 `GRC_LOCAL_CTRL` 补
  `GRC_LCLCTRL_GPIO_UART_SEL(0x10)` 为 `0x01000018`；`powerd` 的 SPMI PMU
  读路径等待第二个 RX FIFO 数据字并校验 opcode/slave/ACK/帧长度 parity（写 parity=0、读=1），WD1 保活周期改为
  1s（原实现为 1ms）。tg3 写 `MISC_HOST_CTRL` 时保留高 16 位 `CHIPREV`
  （对齐 Linux tg3），`GRC_LOCAL_CTRL` 写回保留既有 GPIO OE/OUTPUT 位
  （`0x1f800`），避免清掉板级 GPIO 配置；PHY 初始化补齐 Linux 57765 的 AUX shadow `MISC_FORCE_AMDIX|MISC_WIRESPD_EN`。
  2026-12-21 再次逐项对照 Linux tg3 `reset_hw`：`MISC_HOST_CTRL` 补
  `TAGGED_STATUS(0x200)`（0x29a）、`HOSTCC_MODE` 补 CLRTICK 位
  （0x702）并按 CLRTICK 默认值设 RX/TX coalesce ticks（0x14/0x48），
  57766 TX hang 工作区对 `GRC_MODE` 的清位掩码修正为 Linux 的
  `0xa0400000`（清除 PL_SEL，保留 MCAST_FRAME_ENABLE）。
  另外修正长时间运行的 RTKit deadline 残留问题：
  `dcp_init` 成功后清除 30s deadline（否则 AFK 运行 30s 后全部失败），
  `smc_init` 完成后清除 deadline，`smc_cmd` 每条命令临时设置 5s deadline；
  `m4_dart.c` 使用 3 级页表（L1/L2），初始化 TCR 仅置 `TRANSLATE_ENABLE`，
  不再误置 `FOUR_LEVEL`（该位只适用于内核 DART 的 4 级建表）；
  `efi/main.c` 的 `no_mmu_force_reset()` 修正为 `WD1_CTRL=RESET_EN`、
  `WD1_BITE=0`、`WD1_CUR=0`，与 `probe.c`/`powerd` 的强制复位序列一致；
  非相干 tg3/USB 的 DART leaf PTE 设置 `NO_CACHE`（对齐 Linux
  io-pgtable-dart）；GPIO pull 配置同样跳过 LOCK 引脚；DWC3 xHCI 的 ERSTBA
  按 `write-64-hi-lo-quirk` 先写高 32 位再写低 32 位。
- **displayd QoS 对齐（2026-12-21）**：对照捕获的 m1n1/Linux T8122 DPTX PHY
  路径，displayd 选色模式补上 colorimetry/encoding/eotf 低值优先 tie-break，
  校验 timing 尺寸上限与 fps 下限，`set_surface` 后等待 150ms 再绘制测试图，
  后台 AFK `dcp_work` 轮询间隔由 1s 收紧到 10ms，避免 DCP 固件消息长时间无人服务。
  另修正 ATC3 DP 路径的 ADT 命名：真实节点为 `/arm-io/atc-phy3`、
  `compatible = "atc-phy,t8132"`，`dptx_phy.c` 与 `adt_stub.c`/`pmgr_stub.c`
  已兼容该名称（同时保留旧无连字符写法）。
  按真机 Linux 日志确认 simple-framebuffer 仅保留 8528 KiB（`0x854000`），
  `displayd` 在 `set_mode` 前增加所选 timing 像素字节数不得超过 `fb_size`
  的最终校验，避免 5120x2160 等模式扫描越界。
  同一日志显示外接 5120x2160 屏挂在 dcp index1（`286e00000`/`dcpext0`，
  dptx target phy3/atc-phy3）；`displayd` 现已先尝试 dcp0/HDMI，失败后
  清理并回退到 `dcpext0 + dart-dcpext0/dart-dispext0 + atc-phy3`（失败路径
  会停止旧 AFK/RTKit 并保留 M4 DMA 映射）。
  Linux 在 fixed-dp 路由上还会通过 `atcphy3_dpxbar`（`0x41b04c000`）
  做 display-crossbar mux 选择（日志 `Switched dpphy to dispext1,0`）。
  displayd 已新增 `dpxbar.c`，按捕获的 Linux `apple_dpxbar_set_t602x`
  寄存器序列在 `dcpext0/ATC3` 配置时把 dpphy 路由到 state 2（fixed_dp3）；
  真机仍需确认实际路由/显示结果。
  另修正 `atc_phy.c` 的 DP PLL 分频字段：`AUSPLL_FD_VCLK_OP_DIVN` 直接写配置值
  （HBR=2、HBR2=0），去掉错误的 `vclk_op_divn | 1`。
- **xHCI TT Think Time（2026-12-21）**：hub 配置时由 M4 BSP 读取 hub descriptor
  的 `wHubCharacteristics` TTT 字段（8/16/24/32 FS bit times）写入 Slot Context
  dword2[17:16]，替代原先固定 0；QEMU `usb-hub` 回归通过。
  另按 Linux `xhci_update_hub_device` 将输入 Slot Context 的 `dev_state`
  （dword3）清零，并只复制输出槽前 4 个有效 dword（`ictx_copy_slot` 不再
  带入 xHC 内部 reserved 区域）；避免真实 DWC3 xHCI 拒绝 Configure Endpoint。
  2026-12-21 根据真机 Linux 日志 xHCI quirks `0x0000808000000010` 处理
  `XHCI_SPURIOUS_SUCCESS`（bit4）：短包完成后忽略同一 TRB 的重复成功事件，
  防止覆盖 `xfer_len`/完成码；`XHCI_SG_TRB_CACHE_SIZE_QUIRK`（bit39）仅影响
  Linux SG URB 临时缓冲路径，本驱动单 TRB 传输不涉及。
- **日志**：默认硬件 profile 启动 `logd -k`，把驱动 `slog` 转发到内核
  帧缓冲/EFI `EwokLog`，便于真机 bringup 取证。
- **2026-12-21 真机 one-shot 守卫验证**：按用户许可完成多轮 guarded one-shot。
  修复了 dispatcher 在 GRUB 回退路径直接访问未映射 scratch 页导致无法进 Linux
  的问题（已从 fallback 移除物理 scratch 访问）；`displayd` 只在 bringup 成功后
  写 `/tmp/display_ok` 并调用 `ipc_ready()`，`powerd` 移到 `init.ramfs.rd` 末尾
  且仅在 marker 存在时保活 WD1。真机黑屏失败轮次在约 131~135s 自动复位回 Linux，
  证明 77s WD1 守卫生效。
- **scratch 诊断页**：当前 live scratch 页位于 16K 对齐的 System RAM
  `0x10200000000`（内核内存分配排除该页），由内核 `uart_write` 追加环形日志、
  用户态 `m4logd` 经 NVMe 落盘。早期 35s/45s/55s WD1 分档标记已全部移除；
  loader 在 UEFI 下仅直接访问该 System RAM 页作当轮 `EwokScr/EwokSalv` 诊断，
  不再访问帧缓冲尾部，也不再承担跨复位的持久日志。
- **仍需真机**：上述 USB 枚举/HID 输入与帧缓冲 console、USB MSC、NVMe ANS2、
  SMC shutdown、GPIO 以及 displayd DCP bring-up 均尚未在真机复测；下一轮
  guarded one-shot 需用户重新许可。

## 2026-12-22 真机日志落盘与显示修复

- **WD1 复位不保留 DRAM**：在真机 Linux 用 `/dev/mem` 写入 vram/保留区标记并触发
  WD1/正常重启后标记均清零，早期内核与 loader 写入 System RAM scratch 也无法跨复位
  读回。因此 loader 的 `EwokScr` 只能作为当轮诊断，不再作为持久日志通道。
- **内核启动根因修复**：`kernel/bsp/start.c` 用强符号 `arch_boot_entry()` 返回 0，
  避免 Apple M4 启动核（P-core MPIDR 0x10100，Aff0|Aff1=1）被通用 weak 默认实现
  误判为 AP 走 `_boot_start_secondary`；修复前内核在 `_boot_start` 前即停住，所有
  早期内核/用户态日志均不可见。
- **NVMe 日志落盘**：新增 `system/bin/m4logd/m4logd.c`（默认 `init.ramfs.rd` 在
  `displayd` 之前以 `@/bin/m4logd &` 启动）。它通过 `SYS_MEM_MAP` 映射内核 live
  scratch 页（`APPLE_M4_SCRATCH_PHYS=0x10200000000`，16 KB，环形日志 12000 B，
  `log_total` 增量游标），调用 `bsp_nvme_init()` 启动 ANS2，并把日志写入 ESP
  空闲尾部 cluster 130000 起的 256 个 4 KB NVMe block（绝对 LBA 57870580，4Kn）。
  首个 block 为 `M4LOG1` 头（offset 16 为总长度），数据从下一 block 开始。真机确认
  `bsp_nvme_init()` 成功（nsze=61279344，bs=4096），`displayd`/内核日志均可落盘。
  返回 Linux 后读取：
  `dd if=/dev/nvme0n1p4 bs=4096 skip=130286 count=1 | strings`（头）
  `dd if=/dev/nvme0n1p4 bs=4096 skip=130287 count=255 | strings`（日志）。
  该 LBA 依赖当前 ESP 布局（cluster_bytes=4096，数据区偏移 288*4096），重分区后
  需按 FAT 空闲尾区重算。
- **显示时序修复**：`displayd.c` 的 `COMPARE` 宏误用 `do { ... continue; } while(0)`，
  `continue` 只作用于内部 do-while，导致 `fb_size` 约束被后续 criteria 覆盖而总是选中
  3840x2160（需 33 MB > 8.7 MB fb）。改为裸块作用域后，正确选中 1920x1080@60
  （8.29 MB ≤ 0x854000），日志确认 `mode set 1920x1080`、`surface set ret=0`、
  `test pattern drawn 1920x1080`、`displayd: done`。`powerd` 已恢复在 profile 末尾；
  displayd 成功后写 `/tmp/display_ok` 供 powerd 保活 WD1（屏幕是否实际点亮待现场
  观察确认）。
- **保留**：loader 仍会在每轮 one-shot 前清空 scratch 页；`EwokScr/EwokSalv` 仅作
  当轮启动守卫/诊断，不再承担跨复位日志。

## 2026-12-22 USB PMGR 修复

- 真机日志显示 `pmgr: atc2_usb_aon power-on timeout reg=00000000`，USB 控制器未
  起来。对照 DTB：T8132 的 PMGR 分两个寄存器窗口，`atc2_common`(0x450) 在
  `power-management@380700000`，而 `atc2_usb_aon`(0xd0)/`atc2_usb`(0xe0) 在
  `power-management@388280000`；原代码把 0xd0/0xe0 误加在主窗口上，所以读到全 0。
- `dwc3.c` 现分别映射两个窗口（VA 0x53800000 / 0x53d00000，后者避开 SART 的
  0x53900000），依次上电 `atc2_common`、`atc2_usb_aon`、`atc2_usb`。
- `powerd` 的 WD1 保活加上 120s 上限：displayd 成功后最多保活 120s 便于观察屏幕，
  随后自动恢复 WD1 自动复位回 Linux，避免显示未验证时永久占机。

## 2026-12-22 USB DWC3 真机枚举

- PMGR 双窗口修正后真机日志确认 `dwc3: host ready ...`，xHCI 初始化成功
  (`xhci0: v1.10 ports=2 slots=16`), 根端口 1 正常枚举 Apple USB2 Hub
  `05ac:800b`（high-speed, 2 ports），`root port=1 enumerate_ok`。
- 期间定位并修复 `DCTL.CSFTRST timeout`：进入软复位前必须像 Linux
  `atcphy_dwc3_reset_deassert` 一样重新上电 USB2 PHY 并置 host 模式、保持 ATC
  core 不掉电，同时清理 `DCTL` 的 `RUN_STOP`/`ULSTCHNGREQ` 位；复位后按 T8122
  条件置 pipehandler `0x44` bit2。
- 轮次现场 Linux 侧只有 Apple USB2/USB3 hub（无键盘等其他外设），与 EwokOS 日志
  hub 下无子设备一致；HID 按键与 MSC 需接上外设后再验证。
- 根端口 2 的 USB3 Gen2 Hub 尚未 link，已将 `atc_pipehandler_usb3_host` 从
  旧 BIST 序列替换为 Linux `atcphy_configure_pipehandler_usb3_host_t8122`
  的 version-1（t8122/t8132）core `0x17000` handshake 序列；注意 core `0x29000`
  block 属于 version-2（T6040）分支，在 M4 上访问会触发同步外部 abort。待验证。

## 2026-12-22 tg3 真机初始化验证

- 使用带 `m4logd` 的 `PROFILE=net` 真机 one-shot：日志确认 tg3 通过 ECAM 找到
  BCM57762、映射 BAR0、初始化 DART stream1 并完成寄存器读写，打印
  `apple-m4 eth: chiprev=57766000`；随后完成固件 mailbox/缓冲区初始化并因现场
  以太网无载波（Linux 侧 `eth0 operstate=down`、路由走 `wlan0`）在 5s 后打印
  `apple-m4 eth: no link after 5s (check cable)`，netd 随即报告设备未启动。
- 期间发现 tg3 轮询原按迭代次数配 `usleep(10)`，在 M4 上小睡眠可能受 tick
  量化拖到接近百秒并超出 77s WD1 守卫；已将 mdio/固件/bufmgr/link 等待改为
  `kernel_tic_ms()` 墙钟截止（50ms/1s/500ms/5s），本轮日志完整返回。
- 待现场接入网线后复测 link up、DHCP 与 ping。
- 2026-12-22 真机复测发现 MDIO 读出全 0 的根因：`hw_init` 写 `GRC_MISC_CFG`
  复位时使用了带即时回读的 `w32f()`，PCIe 核心复位窗口内的 MMIO 回读会返回
  全 `ffffffff` 并把后续 BAR0 访问锁死。改为纯写 `w32()` + 延时后，寄存器
  访问与 MDIO 恢复正常：`phy id=0362:5e40 bmcr=1000 bmsr=7949`（PHY 正常，
  BMSR link bit 为 0，符合无网线现场）；`MAC_MI_MODE` 恢复为 `0x8000`。
  随后多轮 netd 重新探测也能再次找到 BCM57762。
- 无网线时尝试过临时 MAC 内部环回自发自收探针（参考 Linux `tg3_mac_loopback`
  两种 `MAC_MODE` 组合），TX 描述符写入成功但 `hwtx=0 hwrx=0`、RX 未收到，
  说明内部环回/无 link 下 MAC 不消费 TX 或环配置仍需上板核对；该临时探针已
  从驱动源码移除，TX/RX 数据面待接入以太网线后验证。
- `init.net.rd` 已加入 `@/bin/m4logd &`，确保网络 profile 日志可落盘。

## 2026-12-22 USB3 SuperSpeed Hub 枚举成功

- 根端口 2 的 USB3 链路已打通：M4 的 `ATCPHY_MISC.LANE_SWAP` 实测为 0，
  `atc_usb3_power_on` 按硬件 strap 选择 noswap 的 lane0_usb + lane1_cio
  tunables（新增 `m4_atc_tun_lane0_cio`/`m4_atc_tun_lane1_cio`，源自 ADT
  `atc-phy2` 属性）并清除 swap 位。日志 `atc: powered lane_swap=0` 后
  `root port=2 ... reset speed=4`。
- SuperSpeed Hub（05ac:800c）的 `GET_DESCRIPTOR` 必须用 USB3 类型 `0x2A`
  且描述符为 12 字节。共享 `usbhostd` 与 M4 `bsp_usb.c` 均按 speed 选择
  `0x2A`(SS)/`0x29`(USB2) 并请求 12 字节、接受 >=9 的短包（USB2 9 字节）。
- 真机日志确认 `usbhostd: dev=1 vid=05ac pid=800c class=09 mps0=9 speed=4`、
  `hub dev=1 ports=2 depth=0`、`root port=2 enumerate_ok`；根端口 1 USB2
  Hub 05ac:800b 同样 `enumerate_ok`。当前无外接 HID/MSC 设备可继续验证
  下游端口。
- 待核对项：`usb_hub_attach_port` 下游端口速度已按 USB3 `wPortStatus & 0x3800`
  （10Gbps=`0x2000`）区分 SS/SS+，USB2 沿用 low/high-speed 位；已跑默认
  one-shot 真机回归确认 USB2/USB3 两根 Hub 仍 `enumerate_ok`，SS 外设实测
  仍待接入设备。
- 未接入外设时若手动触发重枚举，xHCI 重试路径仍存在 `address device slot=2
  failed code=4` 风险（SS 端口 PED=1 时 `xhci_port_reset` 早退），正常首次
  枚举不受影响，后续接外设时如遇到再修正。
  - 2026-12-22 修正：`xhci_hc_t` 增加 `port_retry_mask`，根端口 `xhci_device_attach`
  失败时置位，下一次 `xhci_port_reset` 对 PED+SS 端口执行真正的 warm reset 后
  再重试；正常首次枚举路径保持不变。QEMU USB 回归通过，待有外接设备时实测重试。
- 共享 `usbhostd` 修改后 QEMU 回归全部通过：`qemu-test`、`qemu-usb-test`、
  `qemu-usb-hub-test`（`QEMU_USB_TEST_PASS`）、`qemu-net-test`
  （`QEMU_NET_TEST_PASS`）；已重新构建默认硬件 bundle。
- SMC 通道随 displayd 真机验证：日志 `hdmi-smc-init` → `hdmi-gpio-power` →
  `iboot-interface-result=hdmi-gpio: dp2hdmi=0 hdmi=0`，说明 `smc_init()`（RTKit/
  ASC 启动 + SMC_INITIALIZE + 共享内存映射）与 `smc_write_u32()` 均已在 M4 成功；
  `powerd` 的 `shutdown` 仍待真机验证（需现场按键恢复），其启动时 SPMI PMU
  只读探测已在真机通过：`powerd: SPMI PMU boot_stage=0/0x30 shutdown_flag=0/0x00`，
  说明 `nub-spmi0` 映射、SPMI EXT_READL/REPLY 协议与 PMU 地址正确；RX FIFO
  排空已改为有界循环。
- 目标 Linux `macsmc-reboot.ko` 反汇编对照确认关机键值一致：恢复用
  `MBSE=offw`（0x6f666677）→ `MBSE=off1`（0x6f666631）、重启用
  `MBSE=phra`（0x70687261），powerd 的键值与顺序匹配；PMU 侧 Linux 走 nvmem
  `boot_stage`/`shutdown_flag`，powerd 直接经 SPMI 写 PMU 0xf801/0xf80f 的
  值仍待真机断电/按键恢复验证。
- SMC 复用与读键修复（2026-12-22 真机验证）：displayd 先用 SMC 设置 HDMI
  GPIO 后 `smc_release()` 留下运行中的 SMC，powerd 再调 `smc_init()` 时
  `rtkit_boot()` 因 HELLO 超时失败，导致 `shutdown` 路径不可用。`smc_init()`
  增加已运行 SMC 重连分支（重设 deadline、重新 `rtkit_start_ep` + `SMC_INITIALIZE`）；
  新增 `smc_read_u32()` 并被 powerd 启动只读探测使用：
  `SMC: RTKit boot failed, reattaching to running SMC`、
  `powerd: SMC read TH0x=0/0x41a85800 TW0P=0/0x419479a0`（IEEE754 float 约
  21.04°C / 18.56°C，与 macsmc-hwmon 读数范围一致）。
- 扩展设备树传感器键验证（2026-12-22）：`F0Ac=0x447a0000`(1000rpm)、
  `F0Mn`=1000、`F0Mx=0x45992000`(4900)、`F0Tg`=1000、
  `PDTR=0x408ff71c`(约4.50W)、`PSTR=0x406311a8`(约3.55W，键值修正为
  `0x50535452`)、`VD0R=0x414985af`(约12.595V)、`ID0R=0x3eb6e23f`(约0.357A)
  均读取成功且与 Linux hwmon 对应；`PMVR` 返回 SMC 错误 132，未纳入探测列表。
  TH0x/TW0P 随机身温度变化读为约19.6°C/18.1°C。
- 帧缓冲 console 几何/格式对齐：loader GOP 初始为 640x1136 BGRX，而 displayd
  将 DCP surface 设为 1920x1080 `FMT_w30r`。displayd 在 `set_surface` 后把
  geometry/format 发布到 live scratch（`fb_magic=M4FB`，`fb_format=0x30`）；
  内核 `uart.c` 控制台在输出时检测并切换到 1920x1080/w30r（并清屏），`ttyd`
  启动时读取同一 geometry。真机日志确认 `displayd: published fb geometry
  1920x1080 fmt=0x30`、`ttyd: framebuffer console 1920x1080 pitch=7680 bpp=32
  scale=2`；内核 FB 窗口映射扩展为至少 `0x854000`。
- profile 不再提前启动 `ttyd`，改为由 rescue shell 单实例启动，避免两个 ttyd
  同时轮询 `/dev/keyb0`；真机日志确认 `TTYD_COUNT=1` 且 `displayd` 日志仍正常。
- `ttyd` 增加首次控制台写入日志，真机确认 `ttyd: first console write
  pid=42 size=162`，说明 rescue shell 的 `session/login` 已把输出送到
  `/dev/tty0`；屏幕实际观感与键盘输入仍需现场确认。
- `powerd` reboot 真机验证：临时 profile 通过 `devcmd /dev/power0 reboot`
  触发，日志出现 `powerd: reboot requested, arming WD1 2s reset` 后整机复位
  并快速回到 Linux（同时修掉 loop_step 保活线程与 reboot 的竞争：新增
  `_reboot_pending` 停止喂狗）。
- 新增 M4 `kernel/bsp/platform_ctl.c`：实现 `SYS_PLATFORM_CTL` RESET=1 的
  WD1 复位，使通用 `/bin/reboot` 可用；真机临时 profile 调用 `/bin/reboot`
  后同样快速回 Linux（复位前日志未落盘，符合 WD1 立即复位预期）。
- `ttyd` 接管帧缓冲后通过 scratch `fb_owner=1` 通知内核；内核 `uart.c` 之后
  只把日志写 scratch/NVMe，不再绘制到帧缓冲，避免后续 `logd -k` 日志覆盖
  login/console 画面。真机日志确认 `ttyd: claimed framebuffer console` 后
  所有日志正常落盘。
- NVMe ANS2 读通路真机验证：`m4logd` 临时在初始化后调用 `bsp_nvme_read(0)`，
  日志 `m4logd: read0=1 sig=55aa` 与 Linux 侧 LBA0 GPT 保护 MBR 签名
  （偏移 510–511 = `55 aa`）一致；验证后已移除临时打点。

## 2026-12-26 5K 显示 HiDPI

- M4 桌面 profile 新增专属 `/etc/x/x.json`（`system/etc/xwin/x/x.json` 覆盖
  通用配置）：`"hidpi": 1, "hidpi_scale": 2.0`。仅影响 M4 镜像；主题字体、
  标题栏/边框/阴影、状态栏高度、xlauncher dock 尺寸及 2x 光标资源全部生效。
  若临时改用 800x480 HDMI 调试面板，需把该文件改回 `hidpi: 0`。
- 真机验证（Back-right `dcpext0/ATC3`，5120x2160@59.1）：
  `displayd` 日志 `mode set 5120x2160`、`surface set ret=0`、
  `published fb geometry 5120x2160 fmt=0x30`、`done`；
  `devcmd /dev/x bufs` 显示 `disp0 scanout=5120x2160/shm`、statusbar
  `[5120x40]`、xlauncher `ws=640x128 frame=654x142`、Cube `frame=654x534`；
  通过 `x_fetch_screen_graph` 抓屏（5120x2160，1/8 采样）确认桌面壁纸、顶部
  状态栏、底部 dock 与 Cube 窗口合成正常；`/tmp/cube.fps` 为 `232 GPU 640x480`；
  `m4avtest audio` 回归通过（`devid=42a84`、`faults(0)=00`）。
- 构建注意：`make -C hardwares/apple/m4/system` 会把
  `build_aarch64/etc/wlan/network.json` 重置为仓库内的空模板。部署前必须用
  本机 `/tmp/m4-network.json` 注入最终镜像
  （`e2cp -p -O 0 -G 0 /tmp/m4-network.json INITRAMFS.IMG:/etc/wlan/network.json`），
  否则 EwokOS 仍能点亮 5K HiDPI 桌面，但 wland 无法关联 WiFi，SSH 不可达。
- 验证用镜像 MD5：`d7cef99a2902450c8712c899320eef81`（HiDPI + 本地部署时注入凭据；
  仓库内凭据文件保持空模板）。

## 2026-12-26 ACIO 主机路由器控制通道与 VSE cable-info

- `bsp_acio` 新增 host-router 控制通道：NHI ring0 16 KiB DART-mapped 帧池
  （6 TX + 10 RX × 256B）、BIG-ENDIAN + CRC32C 报头/校验、`TB_CFG_READ/WRITE`
  事务（100ms×4 重试、2-bit seq、严格 reply 校验、TB error 解析、异步事件过滤）；
  `bsp_acio_cfg_read_raw/write_raw`、`bsp_acio_find_vse_cap`、
  `bsp_acio_unlock_ports`、`bsp_acio_write_cable_info` 已实现。
- NHI ring 门铃语义与 Linux `nhi.c` 对齐：TX 写 `head<<16`，RX 写 `head`
  低 16 位，tail 仅在内存推进；RX ring0 写入 `0xffffffff` SOF/EOF mask 与
  PDF 项；轮询模式屏蔽 NHI IRQ enable 位。
- `bsp_acio_start()` 现在在 NHI ring 分配后执行控制通道初始化、读取根交换机
  配置头、查 Apple VSE capability（vsec_id=0）、解锁 port `ADP_CS_4.LCK`
  并写入 PD 推导的 cable-info；失败经 `bsp_acio_stop()` 回收控制池。
- 验证：M4 全量构建通过（新增代码无 warning），CRC32C 标准测试向量
  `123456789` → `0xe3069283`；真机回归 `m4avtest acio` 三端口 `mode=0`/
  `start_phy_not_ready_rc=-2`（USB4/TB 路径仍休眠）、5K HiDPI 桌面正常、
  `m4avtest audio` 通过；镜像 MD5：`2c8664037491779d030be733a533d1d0`。
- 剩余：完整 Thunderbolt 软件连接管理器（下游 switch 枚举、TMU、path/tunnel、
  hotplug event loop）、DROM 解析和真实 USB4/TB 设备验证。

## 2026-12-26 Host DROM 解析与 SPMI 锁修复

- `bsp_acio_drom_parse()` 按 Linux `eeprom.c` 解析 DT `apple,thunderbolt-drom`
  （20×u32 大端字字节流）：校验 UID CRC8 与 data CRC32C，解析 generic 名称条目
  和 port 条目，输出 UID/版本/字节数/vendor/device/端口数。真机 `m4avtest acio`
  结果（三端口 rev=1、crc8=1、crc32=1、vendor="Apple Inc."、device="iOS"、
  ports=8、max_port=8）：UID 分别为 `05ac70965a5a62f0`（Back-middle）、
  `05ac70965a5a62f1`（Back-left）、`05ac70965a5a62f3`（Back-right）。
- SPMI 跨进程锁修复：EwokOS vfsd `vfsd_del_node()` 在 `node->refs > 0` 时拒绝
  删除，等待者频繁 open/read `/tmp/spmi.lock` 会让持有者的 `unlink()` 返回 -1，
  旧代码忽略该错误导致锁文件永久残留、displayd/usbhostd/m4avtest 全部卡在
  SPMI 锁等待。现在锁状态带 pthread owner/depth（递归锁）+ mutex 保护，等待者
  仅在每 200ms 才短暂读取 owner 信息，解锁/回收的 unlink 失败时短暂重试直到
  reader 关闭；异常路径用 slog 记录到 /dev/log。真机连续多轮 `m4avtest acio`
  全部完成且 `/tmp/spmi.lock` 无残留；5K HiDPI 桌面与 `m4avtest audio` 正常。
- 验证镜像 MD5：`abce45632bb224623e5f0bc69f438a81`（HiDPI + DROM 解析 + SPMI 锁修复
  + 本地部署注入 WiFi 凭据）。

## 2026-12-26 5K HiDPI GUI 布局修复

- 现象：5K（5120x2160）下 xserverd 主题/窗口边框虽已 2x，但壁纸仍按
  1118x1080 原图平铺（10 个重复舞者）、xlauncher dock 的 5 个应用图标缺失
  （`/usr/x/themes/misa/<app>/icon.png` 未打入 ramfs，退回 `/apps` 也不存在）、
  Cube 仍是 640x480/1x 且 40px 标题栏上移压到状态栏。
- 修复：
  - `XWM.cc` 加载桌面壁纸时按 `x_hidpi_ratio()` 缩放（`graph_scale_fit_tof`，
    5K 下 1118x1080 → 2236x2160），auto pattern mode 按缩放后的逻辑尺寸计算；
  - M4 `system/Makefile` 将 `system/xwin/apps/*/res/icon.png` 安装为
    `/usr/x/themes/misa/{xfinder,xapps,xterm,xcores,setup}/icon.png`；
  - Cube（`projects/3dapps/opengl/cube/cube.cpp`）按 hidpi ratio 设置初始窗口
    尺寸/位置（2x 下 1280x960 @ (64,84)，标题栏落在状态栏下方），ImGui
    `FontGlobalScale` 与 `ScaleAllSizes` 同步 2x。
- 真机验证（镜像 MD5 `e228d1a0aeaa32e277b4492ce53bdb3c`）：
  `devcmd /dev/x list` 显示 statusbar 5120x40、xlauncher x=2240 y=2025 640x128、
  Cube x=64 y=84 1280x960；截屏确认壁纸满高 3 连铺、dock 图标/文字完整、
  Cube 标题栏与状态栏不重叠、HUD 字体 2x（`cube.fps` 112 GPU 1280x960）；
  `m4avtest audio` 通过。

## 2026-12-26 5K2K 5120x2160 EDID 模式与 HBR3 链路

- 现象：5K 显示器先前出现画面集中在上方/下方空白，随后尝试 5120x2880 时只剩顶部数行且抖动。
- 根因（用板载 Linux DRM/EDID 交叉验证）：
  - 该显示器 EDID 原生的 5K 模式是 **5120x2160@60**（`zhuoqian-5k`，像素时钟
    约 730.59 MHz，htotal 5480 / vtotal 2222，Linux 以 10-bit、HBR3 驱动）。
  - DCP timing 列表中 `flags & 0x40`（如 `flags=0x52`）的 5120x2160@60、
    5120x2880@60 是固件合成标准模式；真实 sink 模式是 `flags=0x08/0x12`
    （5120x2160@60 位于 timing[55]）。此前按尺寸/刷新率最大选择了合成模式，
    monitor 无法正常锁定。
  - 同时 HBR2 5400 Mb/s（17.28 Gbps）带宽不足以承载该 730.59 MHz 模式；
    `dptx_port_ep.c` 仅上报 HBR2 且 `atc_phy.c` 拒绝 8100，导致 HBR3 链路未启用。
- 修复：
  - `displayd.c` 的 `choose_timing` 按 Linux `iboot_preferred` 规则优先选择
    `timing.pad[0] & 0x40 == 0` 的真实 sink 模式，再比较尺寸/刷新率；允许
    fb 容量内最高 5120x2880（0x3840000 缓冲），并打印每个 timing 的 flags 与
    修正后的 fps 格式化（之前 0xffff 会打印成 `.100`）。
  - `dptx_port_ep.c` 的 GET_MAX_LINK_RATE 返回 HBR3（0x1e）；`atc_phy.c`
    增加 HBR3 AUSPLL 描述符（freq target 0x2a3、frac den 0x3ffc / num 0x2ffd、
    pclk div 4、lfclk 6、vclk_op 0），HBR3 lane 启动跳过 LDOCLK1
    BYPASS_SMALL/BIG（BIT20/BIT22）。
- 真机验证（镜像 MD5 `bc5eff7f72d92e868560e5118a479d72`）：
  `ATC: T8130 DP PLL locked at 8100 Mb/s`、`ATC3 link rate=8100 ret=0`、
  选择 `timing[55] 5120x2160 fps=60.00 flags=08`、`mode set 5120x2160`、
  `surface set ret=0`、`published fb geometry 5120x2160 fmt=0x30`；
  `/dev/x list` 显示 statusbar 5120x40、Cube 1280x960@(64,84)、
  xlauncher 640x128@(2240,2025)；`m4avtest audio` 回归通过。

## 2026-12-26 ACIO 根路由器拓扑枚举与端口热插拔轮询

- `bsp_acio` 新增 `bsp_acio_scan_topology()` / `bsp_acio_poll_hotplug()`：
  在 host-router 控制通道可用后读取根路由器 5 dword `TB_CFG_SWITCH`
  头（vendor/device、max/upstream port、depth、route、TB version、CMUV/plug
  delay），按 Linux `tb_switch_next_cap()` 规则走 capability 链，记录 TMU(3)
  及 VSE Apple(0)/Plug-Events(1)/Time2(3)/CP-LP(4)/Link-Controller(6) 偏移；
  随后读取 1..max_port 的 8 dword `TB_CFG_PORT` 头，并走端口 capability 链
  查 PHY(1)/ADAP(4)/USB4(6)，解码 PHY state/disable 得到 link 状态和
  child route（`route | port << depth*8`）。
- `bsp_acio_start()` 在 cable-info 初始化后执行一次拓扑扫描并输出
  `acio: router ... caps ...` 与每端口 summary；`bsp_acio_stop()` 清理
  轮询状态。displayd 的 500 ms PD 线程在 USB4/TB 已启动分支中调用
  `bsp_acio_poll_hotplug()`，检测端口 appeared/link 变化并记录过渡日志，
  为下游路由器发现、TMU/路径/隧道建立留出接口。
- 编译通过并真机回归（镜像 MD5 `00e23319d181bbbabd785b4f3ff57817`）：
  `dcpext0/ATC3` 5K2K 显示、`m4avtest audio`、`m4avtest acio` 三端口
  safe-query/DROM 全部正常；当前无 USB4/TB 设备，真实路由器/隧道验证
  仍需设备。

## 2026-12-26 显示音频 DCP 服务探测

- 实测 M4 外接 `dcpext0` 的 0x29 端点公布截断服务名
  `dispext0:dcpav-video-interface-`（interface 1）与
  `dispext0:dcpav-audio-interface-`（interface 3）；0x2b 实际是
  `dispext0:dcpdptx-hdcp-interface`。AFK compact 匹配增加截断名前缀匹配，
  并修复 compact interface 启动在未匹配到服务时的超时死循环。
- `displayd/dcp/dcp_audio.c` 绑定 0x29 的 video/audio 服务，调用
  Open(4)、GetElements(g1,16)、GetProductAttrs(g1,18) 成功：元素目录
  5840 B（9 个 LPCM stereo 32/44.1/48k × 16/20/24-bit），产品属性 232 B
  （ProductName=`zhuoqian-5k`）；ElementData 前 16 字节为
  `(Format=1, Channels=2, SampleSize, Rate)`。Prepare(6)/Start(7)/Stop(10)/
  Unprepare(11) 对该 cookie 均返回 status 0。
- 真机验证镜像 MD5 `378271971a38eebf21578b1c97e78038`；剩余：SIO DMA
  （dcpext0 对应 audio-controller-1 通道 0x66）RTKit/共享描述符和
  m4soundd 播放路由。


## 2026-12-26 显示音频 SIO DMA 与 m4soundd DP 路由打通

- SIO hardware/boot（T8132，J773g）：
  - SIO DART 为 42-bit 4 级页表（PARAMS3 `va_width=0x2a`，version `0x0202`）。在
    `m4_dart.c` 增加 4 级模式（TCR FOUR_LEVEL BIT3，L1=(iova>>36), L2=(iova>>25),
    L3=(iova>>14)），保留 DCP 上电遗留的 3 级锁定页表路径不变；TLB flush 按
    version>=0x0202 使用 V2 命令。
  - SIO 保留物理窗口按 DT `iommu-addresses` 原样映射：高窗口
    `0x10000000000/0x1000001c000`（ASC firmware）与低窗口
    `0x30000/0x34000/0x54000/0x58000`（tunables/panic/perf/DMA tables）必须
    分属不同 DART 层级；此前误按 36 位截断导致高低窗口重叠，SIO 读到全零
    map-ranges 表，CONFIGURE 无应答。
  - 启动参数按固件顺序发送（`0x0f/0x10,0x1a/0x1b,0x1e/0x1f,0x2a,0x22/0x23,
    0x1c/0x1d,0x30d/0x30e`），跳过 bootloader 自带的 `0x0b/0x0c` 旧响应数组；
    随后分配并发布 `0xaaa×12` 段表与 `0x1cc0×16` 响应数组（keys `1,2,0x0b,0x0c`）。
  - T8132 通道记录为 6 word：`[datashape=2,0,0x800,0x800,0x800,0]`；`CONFIGURE`
    EP=通道号（audio-controller-1 对应 `0x66`），`ISSUE` DATA=slot*4；每槽描述符
    位于段表偏移 56+slot*48（flag=1/iova/size=8192），8 周期循环。开启
    `dpa1`（PMGR 0x418）后才能配置/启动 DPA。
- DCP AV 音频链路：`dcp_audio_stream_open_prepare/start/stop` 按 13.5/27 协议
  执行 Open(4)/Prepare(6)/Start(7)/DidStart(8) 与 WillStop(9)/Stop(10)/
  Unprepare(11)/Close(5)，body+0 为 ElementData cookie（2ch/16bit/48k），
  应答 status 位于 +48；DCP 调用与 `dcp_work_thread` 用互斥锁串行，避免抢走
  RTKit 应答。
- `libdisplayd` 增加可选 `fbdisplayd_set_dev_cntl()` 自定义命令分发；`displayd`
  暴露 `/dev/disp0` 音频命令 `0x1001 OPEN / 0x1002 WRITE / 0x1003 STATUS /
  0x1004 STOP`，维护 256 KiB staging ring，并在 `dcp_work_thread` 中按 REPORT
  将 8 KiB 周期填入 8 槽 DMA 环后重发 ISSUE。
- `m4soundd` 增加输出路由 `dp`（`/tmp/m4soundd.route` 写入 `dp`）：输入 PCM
  经现有重采样器转换为 48k/16bit 立体声 S16LE，通过 `/dev/disp0` 推送；
  `close` 时 drain staging/在途周期后停 SIO 与 DCP 链路。spkr/cout 路径不变。
- 真机验证（镜像 MD5 `407ff7f145e8c322d40e1a59e810cf50`）：
  - 5K2K `mode set 5120x2160`、`published fb geometry 5120x2160`；
    `sysmonitor` 自动运行；
  - `echo dp > /tmp/m4soundd.route; m4avtest pcm 48000 16 1000`：
    Open/Prepare/CONFIGURE(0x66)/Start/DidStart 全部成功，SIO 报
    `reports=34 data_periods=24 data_bytes=192096`（约 1s，48kHz 节拍吻合），
    `WillStop/Stop/Unprepare/Close` 全部返回成功；
  - 切回 `spkr` 48000/16/300ms 写入 57600/57600 B 正常。
  物理听感与显示器音频输出音量仍待现场确认；后续可加自动路由/热插拔事件。


## 2026-12-26 ACIO 下游路由器发现（USB4/TB 连接管理器前置）

- `bsp_acio.h` 的 `struct bsp_acio_topology` 增加 `router_count` 与
  `routers[BSP_ACIO_MAX_ROUTERS]`（每个下游路由器记录 switch 头/能力、
  父端口和最多 8 个端口信息）；`bsp_acio_scan_topology()` 在根端口
  `link_up && child_route!=0` 时递归按路由读取下游 `TB_CFG_SWITCH` 头、
  TMU/Apple VSE 等能力链和 `TB_CFG_PORT`/PHY 状态，二级子路由器沿用
  相同 `child_route = route | (port << depth*8)` 规则。
- `bsp_acio_poll_hotplug()` 初始拓扑日志新增
  `acio: routerN parent_port=... route=... vendor:device ... ports=...`
  以及下游端口摘要。当前无 USB4/TB 设备，安全查询/启动路径保持休眠。
- 真机回归（镜像 MD5 `1456302a892497320f5f8cfa8978ec90`）：
  5120x2160 DP 显示正常，`sysmonitor` 运行，DP 音频 300ms PCM 实测
  `reports=17 data_periods=8 data_bytes=57632` 并完整关闭，`m4avtest acio`
  三端口 DROM 校验通过、`mode=0`；真实 USB4/TB 设备枚举/TMU/隧道仍待硬件。


## 2026-12-26 DP 音频长流 drain 修复

- 5 秒 PCM（`m4avtest pcm 48000 16 5000`，960000 B）初测只消费
  835584 B（102 数据周期），原因是 `m4soundd` DP 路由 `drain_locked()` 沿用
  3 秒上限；由于 1 MiB 软件环 + 256 KiB displayd staging 可缓存约 5.5 秒
  48k/16bit 数据，Close 时尾部约 0.65 秒被截断。
- 将 DP drain 上限改为 15 秒并等待 staging/在途周期排空后再 STOP；
  复测（镜像 MD5 `591a8c307d6f083c347776844442b372`）5 秒写入 960000 B
  对应 `reports=127 data_periods=118 data_bytes=960128`（含重采样器
  128 B 余量，约 5.03 秒），链路正常关闭。


## 2026-12-26 ACIO 下游端口热插拔状态跟踪

- `bsp_acio_poll_hotplug()` 增加下游路由器端口状态表
  （`g_acio_child[BSP_USBPD_PORTS][32]`，键为 router route + port 的
  `port_route`）：首次扫描建立基线，后续轮询比较 link 状态并输出
  `acio: routerN port X appeared/link a -> b ...` 事件，`bsp_acio_stop()`
  一并清理；根端口已有事件逻辑保持不变。
- 真机回归（镜像 MD5 `077e521847798ab79354b7cb00bb3f36`）：
  5120x2160 显示、`sysmonitor`、DP 音频 300ms
  （`reports=20 data_periods=8 data_bytes=57632`）与 `m4avtest acio`
  （三端口 DROM CRC 正常、mode=0）全部通过；USB4/TB 实体设备仍待接入验证。


- 同一镜像上回归 `cout` 路由 5 秒 PCM（960000 B）写入/重采样/AOP 长流正常，
  随后切回 `dp` 路由 300 ms 播放（`reports=17 data_periods=8
  data_bytes=57632`）并正常关闭。


## 2026-12-26 ACIO TMU/Time1 能力解析

- `bsp_acio_switch_info`/`bsp_acio_port_info` 新增 TMU 元数据：每个路由器读取
  TMU capability（`cap_tmu + 0/3`）得到 `tmu_present/tmu_ucap/tmu_freq_window/
  tmu_ts_interval`；每个端口查找 `TB_PORT_CAP_TIME1` 并读取 `TMU_ADP_CS_3/8/9`
  得到 `tmu_port_has/tmu_port_udm` 及补零/重传参数。根路由器与下游路由器
  扫描均填充这些字段，初始拓扑日志追加 `tmu_ucap/tmu_ts/tmu_fw` 与端口
  `time1` 能力；为后续 TMU 模式配置和路径/隧道分配提供基础。
- 真机回归（镜像 MD5 `0b4f57023fb155e6af1459813325150c`）：
  5120x2160 显示、`sysmonitor`、DP 音频 300ms
  （`reports=17 data_periods=8 data_bytes=57632`）与 `m4avtest acio`
  （mode=0、DROM CRC 正常）全部通过；USB4/TB 实体设备仍待接入验证。


## 2026-12-26 DP 音频软件音量钩子

- `m4soundd` 的 `dp` 路由接入 `/tmp/m4soundd.volume`（0-100）：打开流时读取并在
  `feeder_thread` 每 200ms 刷新，`emit_out()` 在转换为 S16LE 输出前对 24-bit
  样本做软件缩放（100 时不缩放）；关闭流恢复默认 100。此前该钩子只作用于
  `spkr`(TAS2764) / `cout`(CS42L84) 硬件音量。
- 真机回归（镜像 MD5 `23d8b8ecbce6a771c079d4c8848c711c`）：
  `/tmp/m4soundd.volume=50` 下 DP 300ms PCM 正常完成
  （`reports=17 data_periods=8 data_bytes=57632`），5120x2160 显示、
  `sysmonitor`、`m4avtest acio` 回归通过。


## 2026-12-26 USB4 路由器操作与下游 DROM 读取

- `bsp_acio` 新增 `bsp_acio_usb4_switch_op()`：按 Linux
  `usb4_native_switch_op()` 通过 `ROUTER_CS_25`（metadata）、`ROUTER_CS_9`
  （数据 dwords，最多 16）、`ROUTER_CS_26`（opcode|OV 启动并轮询 500ms、
  解析 ONS/status）执行 USB4 router operation；并新增
  `bsp_acio_usb4_drom_read()`（DROM 分块读取，地址/size metadata）和
  `bsp_acio_usb4_drom_info()`（读长度后整块读取并复用 CRC8/CRC32C/名称解析）。
- 下游路由器扫描成功后自动读取其 DROM，结果存入
  `bsp_acio_router.drom/drom_valid`，初始热插拔日志输出 router 的 UID/修订/
  CRC/vendor/device/port entries；根路由器仍使用 DT `apple,thunderbolt-drom`。
- 真机回归（镜像 MD5 `1fb3caf8c011a3f999ac6f0b90a6de0a`）：无 USB4/TB
  实体设备时路径保持休眠，5120x2160 显示、`sysmonitor`、DP 音频 300ms
  （`reports=16 data_periods=8 data_bytes=57632`）与 `m4avtest acio`
  （mode=0、DROM CRC 正常）全部通过。


## 2026-12-26 DP 音频打开重试与服务重探测

- `displayd` 的 `DP_AUDIO_CMD_OPEN` 在持 `g_dcp_io_lock` 时先调用
  `dcp_audio_probe()`（已绑定则直接返回），确保显示器晚插/服务重新公布后
  DP 路由仍可建立；`dcp_audio_stream_open_prepare()` 对 Open(4)/Prepare(6)
  失败按 200ms×5（约 1 秒）重试，匹配固件替换服务实例期间的短暂拒绝。
- 真机回归（镜像 MD5 `9d21b16ced22de4d00dbf3d9668f6dd2`）：
  5120x2160 显示、`sysmonitor`、DP 300ms PCM
  （`reports=17 data_periods=8 data_bytes=57632`，Open 返回 status 0）与
  `m4avtest acio` 全部通过。


## 2026-12-26 m4soundd `auto` 音频路由

- `/tmp/m4soundd.route` 支持 `auto`：耳机插入时优先 `cout`（CS42L84），
  否则尝试打开 DP 音频（`/dev/disp0`）；若 DP 打开失败则自动回退内置
  扬声器 `spkr`，并记录 `m4soundd: auto route DP unavailable, using spkr`。
  手动 `spkr`/`cout`/`dp` 语义保持不变。
- 真机验证（镜像 MD5 `3635402539d40b6062eeae8b9fd81527`）：
  `auto` 路由下 48 kHz/16-bit/300ms PCM 选择 `dp 48000`，SIO 统计
  `reports=17 data_periods=8 data_bytes=57632` 并完整关闭；5120x2160 显示、
  `sysmonitor` 回归正常。


## 2026-12-26 ACIO 端口链路属性解析

- `bsp_acio_port_info` 增加由 `LANE_ADP_CS_0/1` 解码的链路属性：
  `supported_width/supported_speed/target_width/link_width/current_speed_code/
  link_speed_gbps/link_gen/link_bonded`（current width 位掩码含 dual/asym 时
  标为 bonded）；根路由器与下游路由器 PHY 扫描均填充这些字段，日志追加
  `speed/gen/width/tw/sw/bond`。
- 真机回归（镜像 MD5 `351cbd0a6025ca5471ffa015314131f3`）：
  `auto` 路由下 300ms PCM 正常，DP 统计
  `reports=17 data_periods=8 data_bytes=57632`，5120x2160 显示、
  `sysmonitor`、`m4avtest acio` 回归通过。


## 2026-12-26 ACIO dual-link 配对与 lane bonding 基础接口

- `bsp_acio_port_info` 增加 `dual_port/link_nr`：扫描后按 Linux
  `tb_switch_default_link_ports()` 规则把相邻编号的 `TB_TYPE_PORT` 端口配对
  （port i <-> i+1），日志追加 `dual=/ln=`。
- 新增 `bsp_acio_port_lane_bonding_enable()` /
  `bsp_acio_port_lane_bonding_disable()`：读取 `LANE_ADP_CS_1` 当前宽度，
  对单链路端口设置目标宽度 dual（TARGET_WIDTH=3），按 Linux 规则在非
  upstream 侧设置 LB 位；失败时回滚目标宽度；disable 清除 LB 并恢复 single。
- 真机回归（镜像 MD5 `8d438a708c59b4212fc9b7e76f9100e3`）：
  `auto` 路由 300ms PCM 走 `dp 48000`（`reports=17 data_periods=8
  data_bytes=57632`），5120x2160 显示、`sysmonitor`、`m4avtest acio`
  全部通过；USB4/TB 实体设备路径仍待硬件验证。


## 2026-12-26 ACIO TMU 当前模式推断

- 新增 `bsp_acio_switch_info.tmu_mode`（OFF/LOWRES/HIFI_UNI/HIFI_BI/
  MEDRES_ENHANCED_UNI）与 `acio_switch_tmu_mode()`：按 Linux
  `tmu_mode_init()` 逻辑，依据路由器 USB4 major version、upstream 端口
  Time1 的 EUDM/UDM 标志和路由器 TMU rate（1000/16）推断当前 TMU 模式；
  根/下游路由器扫描后写入并在初始日志输出 `tmu_mode=`。
- 真机回归（镜像 MD5 `4b294188737f20a9b633ae84522f33b3`）：
  `auto` 路由 300ms PCM 走 `dp 48000`（`reports=17 data_periods=8
  data_bytes=57632`），5120x2160 显示、`sysmonitor`、`m4avtest acio`
  回归通过；USB4/TB 实体设备路径仍待硬件验证。


## 2026-12-26 AVD 视频解码器固件构建与硬件启动

- 从 `AsahiLinux/avd-fw` 源码用 `arm-none-eabi-gcc` 手工构建
  `avd-fw-v5-t1.bin`（73728 B，启用 H.264/H.265/VP9/AV1，`-DAVD_VER=5
  -DAVD_TIER=1`，`avd-cm3.ld` + `--pad-to=0x12000`），并放入 M4
  `firmware/apple/` 与 EFI 打包路径 `/usr/lib/firmware/apple/`。
- 板载 Linux（7.3.0-544.gravity.fc44，含 `apple-avd.ko` 模块）安装固件后
  `modprobe apple-avd` 成功：识别 `booting hw version: 40010`、创建
  `/dev/video0` 与 `/dev/media0`，证明 T8132 AVD 固件可被该模块接受。
- EwokOS 侧新增 `m4avtest avd` 启动探针（`test_avd_boot()`）：
  - PMGR `avd_sys` offset `0x580` 置 active（实测 `0x0f002300 -> 0x0f0023ff`）；
  - 映射 PIODMA/code/sram/mbox/ctrl 窗口（`0x3a1070000/0x3a1080000/
    0x3a1094000/0x3a10a8000/0x3a1100000`），写 PIODMA SRAM base
    `sram_phys>>4` 到 `piodma+0x24`；
  - 从 `/usr/lib/firmware/apple/avd-fw-v5-t1.bin` 读取 73728 B 写入 code，
    写 `MBOX_ENABLE/NOT_EMPTY/RUN_CTRL`，轮询 `FLAG0_SET` 到 1。
  - 真机结果（镜像 MD5 `bd4a5416caff00b5a06352145238f95b`）：
    `ctrl=00040010`、`firmware read 73728 bytes`、`boot flag0=00000001
    mbox_status=00020001 irq_clr=00000155`、`m4avtest: done rc=0`。
- 剩余：AVD DART stream0/1 映射与帧缓冲/指令 FIFO 传输、H.264/H.265 码流
  解析/指令流生成及 EwokOS 播放器集成。


## 2026-12-26 EwokOS M4 视频解码/播放基线（FFmpeg + VideoPlayer）

- 为 M4 构建 `projects/video` 的 FFmpeg 库（`libavcodec/libavformat/
  libswscale/libswresample/libavutil`，H.264/HEVC/VP9/AAC/FLAC/Opus/PCM
  解码器与 mov/matroska 解复用器）和 `libWidgetVideo.a`、
  `/apps/VideoPlayer/VideoPlayer`；因原 48 MiB initramfs 已接近写满，将
  `efi/Makefile` 的 `INITRAMFS_MB` 提升为 64 MiB 并把 VideoPlayer 打包到
  `/apps/VideoPlayer`。
- 镜像 MD5 `20f7791b46e8154f0ce507f08ae3cf43`：启动 EwokOS 后通过 scp 把
  `projects/data/videos/test.mp4`（HEVC + AAC，36 MB）放到 `/tmp/test.mp4`，
  `/bin/bgrun /apps/VideoPlayer/VideoPlayer /tmp/test.mp4` 成功运行：
  `/bin/devcmd /dev/x list` 显示 `VideoPlayer (x:743,y:300,w:840,h:600)
  vis:1 rdy:1`，`/tmp/m4soundd.last` 为 `spkr 48000`（音频流已打开）。
- 该路径当前为 FFmpeg 软件解码基线；下一步在 EwokOS 接入 AVD 硬件解码
  （DART stream0/1、指令 FIFO、H.264/H.265 指令生成）并与 VideoPlayer 解码
  输出对接。


## 2026-12-26 AVD DART stream0/1 与 DMA 映射验证

- `m4avtest avd` 扩展为完整 AVD 启动+DART 探针：在固件 `flag0=1` 后映射
  AVD DART（`0x3a1020000`，live DT size `0xc000`，PARAMS
  `2e313042 301100a3 2a2a0202 00100010`，IAS/OAS=42，16 streams，
  PROTECT=0 解锁），用 `bsp_dart_hw_init/activate` 建立 42-bit 4-level 页表，
  为 decode/PIODMA 共享页表配置 stream1（TTBR/TCR/ENABLE_STREAMS + V2 TLB
  flush），分配 64 KiB DMA 缓冲并映射到 IOVA `0x10000000`。
- 真机结果（镜像 MD5 `046e9b890a98abfb37eed5d589dfef4e`）：
  `dart map rc=0 lookup rc=0 pa=0x100127f4000 want=0x100127f4000`，
  `m4avtest: done rc=0`；镜像同时包含前述 64 MiB initramfs 的
  VideoPlayer/FFmpeg 软件解码播放基线。


## 2026-12-26 AVD H.264/H.265 硬件解码与 VideoPlayer 播放

- 在 EwokOS 实现完整 AVD 老式 open-firmware 指令流路径与 `/dev/avd`
  用户态驱动（`drivers/m4avdd`，root `ipcserv` 启动，懒启动 AVD 固件）：
  - `avd_h264.c`：T8132 42-bit AVD DART 映射、12 MiB VP-PP FIFO、VP/PP
    scratch、H.264 SPS/PPS/切片头解析、DPB/POC/B 帧参考列表、旧式
    `AVD_OP_EXEC` 指令生成与 `0x0c/0x40` VP/PP 提交；HEVC 分支复用
    `hevc/h265.c`（eiln/avd MIT 解析器）解析 VPS/SPS/PPS/切片头、RPS/参考
    列表/DPB、scaling list 映射、WPP/tiles scratch 与指令生成。
  - 修正：HEVC 切片数据偏移必须为 `slice_header_size/8 + 1`（`byte_alignment`
    在已 byte 对齐时仍占 1 字节）；HEVC 帧缓冲 `sizeimage` 需按 256 字节对齐
    后再追加 MV 表；SPS 默认 scaling list 的 DC 系数为 16；HEVC 参考帧按
    RPS 保留/释放 DPB 槽位。
  - `/dev/avd` 命令：`0x2101 OPEN(codec, AnnexB extradata)`、`0x2102
    DECODE(pts, AnnexB access unit)`、`0x2103 CLOSE`、`0x2104 INFO`；
    输出每帧 NV12 线性缓冲（宽/高/stride/bytes/pts）。
- 原始码流真机验证（`/bin/m4avtest avddec` H.264、`avdh265` HEVC）：
  - H.264 960x544 Main/CABAC 21 帧（含 P/B 帧）全部完成 VP DONE/PP DONE；
    解码顺序经 POC 重排后与 macOS VideoToolbox 对比 21/21 帧 Y 平面逐像素
    一致，UV 平面仅少量 ±10 舍入差异。
  - HEVC 960x544 Main/WPP 12 帧（含 P/B 帧）全部完成；显示顺序前 11 帧 Y
    平面逐像素一致，UV 平面少量 ±10 差异；`m4avtest avd` DART 探针保持通过。
- VideoPlayer 硬件播放接入：
  - `WidgetVideo.cc` 对 H.264/HEVC 优先把 avcC/hvcC 与长度前缀包转换为
    AnnexB，调用 `/dev/avd` 硬件解码；带 4 帧 PTS 重排，转 BGRA 后复用原
    X 窗口/时钟/音频同步路径，解码失败或设备不存在时回落 FFmpeg 软件解码。
  - 桌面 `misa` 会话实测（`/etc/x/xinit.rd` 临时自动启动 5s 片段）：
    HEVC `/data/hevctest5.mov` 呈现 108 帧，H.264 `/data/h264test5.mov`
    呈现 106 帧，`/tmp/video_backend=avd`、`/tmp/video_frames` 递增，
    `VideoPlayer` 进程保持运行；测试后已恢复桌面默认 `xinit.rd`。
  - 新增诊断文件：`/tmp/video_backend`（`avd`/`sw`）、`/tmp/video_frames`
    （硬件路径已呈现帧数）；软件解码回落路径保持可用。
  - 流式解码器在 reopen/seek/loop 时复用已映射的 AVD FIFO、scratch 与帧槽
    DMA（`avd_buf_ensure`），避免每次打开泄漏 12 MiB FIFO/帧缓冲与 DART
    映射；连续 3 次打开/关闭 VideoPlayer 硬件解码路径，`/dev/avd` 正常复位，
    进程内存保持稳定（约 634→637 MB）。
  - `avdd` DECODE 对无 extradata 的首个带内 SPS/PPS 包预留 32 MiB 输出缓冲，
    便于 raw H.264/HEVC 流在首帧确定尺寸后继续硬件解码。
  - 额外用完整 `projects/data/videos/test.mp4`（36 MB，HEVC + AAC）真机验证
    硬件解码长流播放：`/bin/bgrun /apps/VideoPlayer/VideoPlayer /tmp/test.mp4`
    后 `/tmp/video_backend=avd`、`/tmp/video_frames` 持续增长（约 8 秒内
    197→394 帧）、`/tmp/m4soundd.last=spkr 48000`、avdd 持续工作且进程内存
    稳定（约 945 MB used / 14.6 GB free），随后终止测试进程。
  - 最终集成镜像（64 MiB initramfs，含 `/dev/avd` 驱动与 M4 VideoPlayer，
    测试片段已移除，部署时注入 WiFi 配置）：MD5
    `5adfa1fdee8a39828d7abeb5c11bd1f9`。


## 2026-12-26 T8132 ACIO 启动序列修复与根交换机枚举

- 按 Linux `apple_cio_t8132_hw`（`lstx_after_boot`、`skip_run`）修正
  `bsp_acio_start()`：RTKit 启动前不写 `M3_CTRL`，RTKit boot 成功后写
  `LSTX_CTRL_ENABLE=0x2`；`M3_STAT` 严格判定 `CODE_VALID || STATE==1`，
  firmware assert 记录 code。真机日志 `rtkit(acio): booting with version 12`、
  `M3_STAT=0x01000000`、`NHI hop_count=12`。
- NHI ring0 控制通道就绪后新增根交换机枚举（`acio_switch_enumerate()`）：
  读取 5 dword switch header，置 `ROUTER_CS_3.enabled=BIT31`，按
  `tb_switch_configure()` 写 `ROUTER_CS_1..4`（`plug_events_delay=0xff`、
  USB4 CMUV 0x10/0x20），随后 unlock ports 并写 Apple VSE cable-info。
  未枚举前 switch space 可读但所有 port space 读取超时（-110）。
- 新增诊断 `bsp_acio_start_forced()`、displayd `0x1005` 命令和
  `/bin/m4avtest acioforce <port> <usb4>`：配置 ATCPHY USB4 模式后强制启动
  ACIO（cable-info=1）并扫描拓扑。真机 Back-middle（ACIO0/ATC0）与
  Back-left（ACIO1/ATC1）均通过：根交换机 `05ac:200e tbver=0x20`、
  `max_port=7`、7 个端口（2×TB_TYPE_PORT、PCIe down、USB3 down、2×DP IN、
  NHI），随后 displayd 在检测到端口非 USB4/TBT 时干净 stop。
- 清理调试输出后最终镜像 MD5 `351b8400c0f2a64629532a23af4ad28d`：
  5120x2160 桌面、安全 `m4avtest acio` 与两端口强制启动均通过。真实
  USB4/TB 外设、软件连接管理器/tunnel 仍待硬件验证。

## 2026-12-26 10-core SMP 驱动回归与 powerd SMC sensors

- 新 10 核 SMP 内核下回归既有驱动探针全部通过：`m4avtest aop`（AOP-RPC
  probe rc=0 stage=18）、`m4avtest avd`（固件 boot flag0=1、42-bit DART
  map/lookup rc=0）、`m4avtest audio`（cs42l84/tas2764 ready/faults=0）、
  `m4avtest pd`（三端口 PMU/DROM/contract 正常，Back-right 已插 DP）、
  `m4avtest usbc`（prepare Back-right rc=0）和 `m4avtest acio`（三端口
  DROM CRC 正常、mode=0 拒绝无 PHY 启动）。
- `powerd` 新增 `/dev/power0 sensors` 只读查询，复用缓存的 SMC 句柄读取
  TH0x/TW0P/F0Ac/F0Mn/F0Mx/F0Tg/PSTR/PDTR/VD0R/ID0R，按 SMC float raw
  解码为 °C/rpm/mW/mV/mA；真机输出如 TH0x 21.99°C、TW0P 20.04°C、
  F0Ac 1001rpm、F0Mx 4900rpm、PSTR 5854mW、VD0R 12590mV、ID0R 465mA。
  该命令仅读取，不写 SMC，也不改变风扇/电源策略。

## 2026-12-26 NVMe 控制器 clean shutdown

- `bsp_nvme` 新增 `bsp_nvme_shutdown()`：提交 NVM Flush，写 CC.SHN=normal
  （bits 15:14=01），轮询 CSTS.SHST；ANS2 实测 CSTS.SHST 始终为 0（不报告
  关机状态），随后写 CC.EN=0 并等待 CSTS.RDY=0 作为完成判据。返回成功时
  `last_cc=0x00460000`、`last_csts=0x00000000`。
- 新增 `/bin/m4avtest nvmeshutdown` 真机验证 rc=0；关机后整机经 powerd WD1
  复位回 Linux，NVMe PCIe/ANS2 随 SoC 复位恢复，Linux 正常启动。

## 2026-12-26 NVMe SMART / Health Log Page

- `bsp_nvme` 新增 `bsp_nvme_smart_report()`：Admin Get Log Page(LID=0x02,
  NUMD=128) 读取 512 B SMART log，经 `_bounce` 解析 critical warning、
  composite temperature(K→°C)、percentage used、available spare/threshold、
  data units/commands、busy time、power cycles/hours、unsafe shutdowns、
  media errors 与 error log 计数；`bsp_sdfsd_cmd smart` 与
  `/bin/m4avtest nvme` 输出一行摘要。
- 真机输出示例：`nvme smart: crit=0x00 temp=19.85 C used=4% spare=100%
  (thr=99%) power_cycles=2303 power_hours=958 unsafe=319 media_err=0
  err_log=0 busy_min=0 read_units=98386399 write_units=109772912
  read_cmds=1376422911 write_cmds=1163384828`。NVMe zero-copy/SG/virtual
  回归同次全部通过。


## 2026-12-26 AVD VP9 硬件解码与 VideoPlayer 播放

- 在 EwokOS AVD 驱动中加入 VP9 支持（`system/bin/avd_vp9.inc` +
  从 Linux V4L2 VP9 helper 移植的概率表/自适应代码 `avd_vp9_probs.inc`）：
  - 解析 VP9 未压缩头与压缩头（key/intra-only/inter、引用槽位、loop filter、
    quantization、segmentation、tile 划分、压缩头概率更新），按 VP9 4 个
    frame context 维护概率并完成前向/后向概率自适应；
  - 基于旧式 open-firmware 指令流生成 VP9 header/tile 指令，使用 AVD VP9
    VP slot 8，单帧可输出线性 NV12；处理 LAST/GOLDEN/ALT 引用槽位、
    `show_existing_frame`、缩放引用校验、参考帧缩放 Q14 参数与不可见帧跳过输出；
  - `/dev/avd` 新增 codec 3，`m4avtest vp9 <in.ivf> <out.yuv> [frames]` 提供
    IVF 硬件解码测试入口；
  - `projects/video` 的 `WidgetVideo` 硬件路径识别 `AV_CODEC_ID_VP9`，直接
    将 WebM 解复用后的 VP9 包送入 `/dev/avd`，VP9 使用 reorder depth 1。
- 真机验证（M4 J773g，320x240 VP9 profile0 8-bit，48 帧，含 key/inter、
  LAST/GOLDEN/ALT 引用和多种 interpolation filter）：
  - `/bin/m4avtest vp9 /data/vp9test.ivf /tmp/vp9_out.yuv 48` 全部 48 帧
    硬件完成（VP/PP done，无 DART fault），输出文件与同机 FFmpeg 软件 VP9
    解码逐字节一致（全 48 帧 FNV 一致，输出 MD5 均为
    `577ae0a310964ba575732610d257b23b`）；
  - 桌面 `misa` 会话运行 VideoPlayer 播放 WPT `test-vp9.webm`：
    `/tmp/video_backend=avd`、`/tmp/video_frames=48`，窗口区 `VideoPlayer
    (x:19,y:927,w:840,h:600) vis:1 rdy:1`，48 帧全部呈现。
- 额外修复 displayd 启动健壮性：M4 外接 5K 屏 DPTX link 协商偶发超过 8s，
  导致 `ipcserv` 以 `not ready after 8000ms` 杀掉 displayd、桌面组件链失败；
  通用 `system/basic/bin/ipcserv/ipcserv.c` 的 ready 预算提升为 20s（仍受
  WD1 77s 守卫约束），真机重启后桌面 `displayd`/`xserverd`/`xsession` 正常。
- DPTX compact 路径修正：M4 固件仅在 AP HPD 置位后才推进 link 配置，
  原 Linux 风格“先等 2s link_configured 再置 HPD”每次启动都超时；
  `dcp_dptx_connect()` 改为 request_display 后立即 `set_hpd(1)`，真机启动
  `displayd` 不再出现 `link config not ready after 2s`，mode set/桌面正常。
- VP9 超帧（superframe，带 `0xC0` marker 的 index）支持：`avd_vp9_decode_file`
  与 `WidgetVideo` 硬件路径均按 FFmpeg `vp9_superframe_split` 规则拆分超帧。
  用前两帧合成的 2 帧超帧 IVF 真机硬件解码 48 帧，输出 MD5 仍为
  `577ae0a310964ba575732610d257b23b`；对应合成 WebM 经 VideoPlayer 播放
  `/tmp/video_backend=avd`、`/tmp/video_frames=48`。
- 当前干净桌面最终镜像：`INITRAMFS.IMG` MD5
  `08048ab234c68d4334221235aa3f49c9`，`KERNEL.BIN` MD5
  `ef331d3273dd1234b826b19bd00ca9af`，`BOOTAA64.EFI` MD5
  `fdf24d8537055ae664d51d8bb269d656`（不含测试流/参考解码器，仅部署时注入
  WiFi 配置）。


## 2026-12-26 BCM4388 PCIe 蓝牙只读探测记录

- Linux 侧确认 BT function `01:00.1` (`14e4:5f72`) 存在，BAR0
  `0xb82010000`/32KB、BAR2 `0xb81000000`/16MB，固件文件
  `brcmbt4388c2-apple,sakhalin-{a,u}.{bin,ptb}` 存在；但 runtime DT 缺少
  `brcm,taurus-cal-blob` / `brcm,taurus-bf-cal-blob`，Linux `hci_bcm4377`
  也未绑定该设备。
- EwokOS 只读探测发现：BT function 配置空间可读，BAR0/BAR2 初值为 0；
  写入 Linux 使用的 BAR 地址（`0x82010004` / `0x81000004`）及 BCM4388
  PCIe backplane window 配置后配置回读正常，但访问 BT BAR2 寄存器会导致
  port0 WiFi/网络失联并需要物理重启恢复。该探测代码已移除；BT 驱动在
  拿到校准 blob 并实现共享 DART 低 32-bit IOVA 映射前暂缓。
- 当前干净桌面最终镜像（不含探测代码）：`INITRAMFS.IMG` MD5
  `08048ab234c68d4334221235aa3f49c9`，`KERNEL.BIN` MD5
  `ef331d3273dd1234b826b19bd00ca9af`。


## 2026-12-27 tg3 PHY loopback TX/RX DMA 数据面验证

- 在 `system/libs/bsp/src/bsp_eth.c` 增加 `bsp_eth_loopback_test()`：
  关闭 PHY APD/auto-MDIX，设置 BCM57765 PHY internal loopback（BMCR `0x4140`，
  1000M full），`MAC_MODE` GMII；发送 1514B 帧（目的 MAC 本机 + `i&0xff` 数据），
  写 TX BD/`TX_HOST_PROD_MBOX` 并轮询 `HOSTCC_MODE_NOW`，校验 TX consumer、
  RX return ring 描述符（std ring/opaque/error/len）与 RX 帧逐字节内容，最后恢复
  PHY autoneg/MAC_MODE。`m4avtest` 新增 `eth`（环回）与 `ethinit`（无载波初始化）
  入口。
- 根因定位：阶段日志显示 `hw_init` 完成、PHY loopback link up、TX mailbox 已被
  `SNDBDI` 接收（`SNDBDI_IN_PROD_IDX=1/2`），但 TX consumer 始终 0 且 DART
  error=0。与 BCM4388 WiFi 相同的 **Apple PCIe 端点使用非默认 DART SID** 问题：
  tg3 只配置 stream1 时描述符读在 DART 中未按预期翻译。把有效 TTBR/TCR 同步
  写入全部 stream 并刷新各 stream TLB 后，环回立即通过。
- 同时按 Linux `tg3` 57766 路径修正：
  - `HOSTCC_MODE` 写 `0x702`（CLRTICK_RXBD|CLRTICK_TXBD|32BYTE；硬件回读
    `0x302`），coalesce ticks 使用 CLRTCKS 默认值
    `RXCOL=0x14/TXCOL=0x48/RXMAX=5/TXMAX=0x35/RXCOAL=5/TXCOAL=5`；
  - 单轮询队列禁用 RSS：`MAC_RX_MODE=0x01000002`；`RDMA_RSRVCTRL |=
    0x4`（FIFO_OFLW_FIX）、`STD_REPLENISH_LWM=128`；
  - 57766 `SEND_RCB`/`RCV_RET_RCB` 不再写保留的 `+0xc` NIC_ADDR 字段；
    `SNDBDC_MODE=6`、`SNDBDI_MODE=6`（硬件回读 `2`/`0x16`）；
  - `bsp_eth_write()` 与环回路径在更新 TX producer mailbox 后 kick
    `HOSTCC_MODE_NOW` 便于轮询拿状态块。
- 真机结果（2026-12-27，干净桌面镜像，无网线）：
  - `/bin/m4avtest eth`：`loopback rc=0 PASS normal tx=1/1 rx=0->1
    txst=00000008 wdm=00000000/00000000 dart=00000000 got=1514/ok api_frames=4/4 tx_prod=5 bad=-1`；
  - `/bin/m4avtest ethinit`：`init rc=-1 not present`，5s 内返回，无挂起；
  - 桌面 `displayd/xserverd/xwm/misa/wland/sshd` 保持正常。
- 最终干净桌面镜像（预注入 WiFi 配置）：`INITRAMFS.IMG` MD5
  `e64fb9dea7a6874f3b0af4712e1a02db`（部署注入后 `09d28ad5c00be3f1bfaaf31507bafe97`），
  `KERNEL.BIN` MD5 `ef331d3273dd1234b826b19bd00ca9af`，`BOOTAA64.EFI` MD5
  `fdf24d8537055ae664d51d8bb269d656`。仍待现场接网线后验证 autoneg link、
  DHCP/ping/TCP 完整有线网络。

- 2026-12-27 Linux 侧复核：运行中 `/proc/device-tree/.../bluetooth@0,1` 仅有
  `name/compatible/brcm,board-type/local-bd-address/reg` 五个属性，仍无
  `brcm,taurus-*-cal-blob`；Linux 自带 `hci_bcm4377.ko` 执行 `modprobe hci_bcm4377`
  同样报 `probe with driver hci_bcm4377 failed with error -2`（-ENOENT）。确认蓝牙
  阻塞点是本机校准 blob 缺失而非 EwokOS 驱动代码；BT function 与 WiFi 共享 DART
  `0x490000000`（Linux `/sys/bus/pci/devices/0000:01:00.1/iommu` 链接确认）。

### 2026-12-27 m1n1 阶段日志确认蓝牙校准缺失

- 临时在 GRUB Linux 启动项加 `iomem=relaxed` 后，通过 `/proc/kcore` 的
  reserved-memory `flash@103e08d0000`（m1n1 `m1n1_stage2.log`，16KB ring）
  与 `flash@...`（ADT，`0x70000`）读取实时启动日志/ADT；确认 m1n1 日志包含：
  `ADT: Failed to get bluetooth-taurus-calibration-bf. Replaced module?`
  `ADT: Failed to get bluetooth-taurus-calibration. Replaced module?`
  `ADT: Failed to get wifi-calibration-msf. Replaced module?`
  实时 ADT 与旧 dump 一致（仅少量 NVRAM 值变化），`/arm-io/bluetooth` 节点无
  任何校准属性。说明本机 iBoot 提供的 ADT 本身未携带蓝牙校准 blob，m1n1 的
  `kboot.c:dt_set_bluetooth()` 已按设计尝试注入 `brcm,taurus-*-cal-blob` 但失败；
  Linux `hci_bcm4377` 同样无法 probe（-ENOENT）。蓝牙驱动需等待本机提供校准
  数据或从 macOS syscfg/其他来源提取，当前 EwokOS 侧无软件绕过方案。
- GRUB 配置已恢复（已移除临时 `iomem=relaxed`）；本次调查未改动 EwokOS 驱动。

## 2026-12-27 BCM4388 PCIe 蓝牙 HCI transport bring-up

- macOS FactoryData 提取的 15040B BTBF 校准已固化入仓
  `firmware/brcm/brcmbt4388c2-btbf-cal.bin`，并随 BT 固件
  `brcmbt4388c2-apple,sakhalin-a.{bin,ptb}` 一起打包；Linux 侧已用补丁 DTB
  （`/boot/m4-btcal.dtb`）验证 `hci_bcm4377` 可 probe 并注册 `hci0`。
- 新增 `system/libs/bsp/src/bsp_m4_dart_shared.c`：WiFi 与 BT 共享
  Port0 DART（`0x490000000`，19 streams，单一 TTBR）的页表与低 32-bit/高
  1TB+ IOVA 分配器放在命名 SysV SHM 段（`SHM_NOCACHE`）中，避免两个进程
  互相覆盖 DART 映射。注意 AArch64 `ldaxr/stxr` 在 NOCACHE SHM 上会触发
  data abort，锁改为普通 volatile + `dsb`/`yield`（驱动启动串行）。
- 新增 M4 `bsp_bt.c`：移植 Linux `hci_bcm4377` 协议（BT function
  `0000:01:00.1` `14e4:5f72`、BAR0 `0x82010000`/BAR2 `0x81000000`、FLR、
  固件 bootstage、RTI/context、9 transfer/6 completion rings、HCI event/ACL
  rings、doorbell/sleep、command/ACL/event H4 桥接）。校准/PTB 固定分块长度
  必须与 Linux 一致（0xfd97 参数固定 233B、0xfe0d 固定 209B，尾块补零），
  否则最后一块返回 status 0x12。
- 共享 `btd` 增加可选弱符号 `bsp_bt_hci_setup()`，M4 实现校准、PTB、
  READ_BD_ADDR（无效时 0xfc01 写 DT local-bd-address）。桌面
  `init.ramfs.rd` 启动 `/drivers/m4/btd /dev/bt0`、`hid_moused /dev/mouse1
  /dev/bt0 bt`、`hid_keybd /dev/keyb1 /dev/bt0 bt`，`xwin/init.rd` 同时启动
  `xmouse /dev/mouse0`+`/dev/mouse1` 与 `xim_none /dev/keyb0`+`/dev/keyb1`。
- 真机验收（M4 J773g，当前桌面镜像含 WiFi 凭据注入）：`/bin/devcmd /dev/bt0 state`
  返回 `powered=1 ready=1 le_supported=1`；`scan 20` 可发现周边 LE 设备，slice
  交替 `LE=2/CLASSIC=1`；WiFi/SSH 与 5120x2160 Type-C DP 桌面保持正常。
  Magic Mouse 在测试窗口内未进入广播/配对态（扫描结果无 Magic Mouse），
  需现场唤醒并切入配对模式后 `pair/connect` 验证 HID 输入。已在桌面镜像加入
  临时 `/bin/m4_btpaird` 后台守护：每 ~12s 调 `scan 10`，发现名称含
  `Magic Mouse` 且未连接的缓存条目后自动调 `pair <bdaddr>`，配合
  `hid_moused /dev/mouse1` 的 BT HID 自动打开；现场打开鼠标即可继续配对。

### 现场物理端口状态（同日复核）

- 当前 Linux 侧：内置 `eth0` carrier 为空/operstate down（未接网线），
  但 EwokOS 当前镜像 `/bin/m4avtest eth` PHY loopback 回归
  `rc=0 PASS ... got=1514/ok api_frames=4/4`；`m4avtest ethinit` 无载波返回
  `not present`，需现场接网线验证 autoneg link/DHCP/ping/TCP。
- 当前显示：monitor 接在 Type-C（Linux `card2-DP-1=connected`），
  `card2-HDMI-A-1=disconnected`；EwokOS desktop `/tmp/displayd.path=dcpext0/ATC3`
  5120x2160@60 正常，HDMI 路径受限于无物理 HDMI 显示器/线缆。
- USB-C：`/tmp/usb_state` `controllers=4 root_ports=8 ... present=1111
  display_atc=0001`，四控制器（front ATC2 hub + 3 rear ATC0/1/3）全部就绪；
  当前只插了一个 USB-C 外设 hub（Realtek USB LAN/读卡器/Rapoo 等挂在单一
  端口），其余 Type-C/HDMI/Ethernet 需现场接设备/线缆逐口确认。
