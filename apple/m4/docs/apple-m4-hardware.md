# Apple M4 Mac mini（Mac16,10 / J773g / T8132）硬件基线与 bringup 记录

> 证据来源：2026-12-20 在 192.168.5.182 实测采集的 `/proc/device-tree`、`/proc/iomem`、
> `/proc/interrupts`、`/proc/cpuinfo`、`/sys/bus/pci/devices`、`sysfs watchdog/rtc` 与
> 182 上 Linux 7.3.0 内核日志。原始采集目录：
> `/Users/tony/work/macos/linux-prep-97/artifacts/validation/hardware-182-01/`
> （设备树抓取：`/Users/tony/work/macos/apple-m4-backup/`）。

## 1. 目标机

| 项 | 值 |
|---|---|
| 机型 | Apple Mac mini (M4, 2024)，Mac16,10，板名 J773g（board_id 0x2a） |
| SoC | Apple M4（T8132，chip_id 0x8132），DT compatible: `apple,j773g` `apple,t8132` `apple,arm-platform` |
| CPU | 10 核：4× `apple,donan-p`（MPIDR 0x10100..0x10103）+ 6× `apple,donan-e`（MPIDR 0..5） |
| 内存 | 16 GiB LPDDR5，Linux MemTotal 16,054,592 kB |
| 页大小 | 现有 Alpine 内核用 16K 页（`+16k`）；EwokOS 也按 16K 实现 |
| 固件 | m1n1 stage1/stage2 + U-Boot EFI（`u-boot,version` 在 `/chosen`），macOS/SFR 27.2.1 |
| 引导 | U-Boot EFI → GRUB（`/EFI/BOOT/grubaa64.efi`，读 `/EFI/BOOT/grub.cfg`）→ Linux EFI stub |
| 根盘 | NVMe `nvme0n1p5` ext4（label `alpine-root`，UUID `7a971325-1644-4e73-a064-000000000097`） |
| ESP | `nvme0n1p4` 512 MiB vfat（`EFI - LINUX`，PARTUUID `eaf09f8e-b8f2-42c3-8449-ed6816844534`） |
| 网络 | 当前用 `wlan0`（BCM4388 PCIe，brcmfmac）DHCP 到 `192.168.5.x`，重启可能换 IP（见 §5） |
| 有线 | PCI `02:00.0` 14e4:1682 tg3（BCM57762），eth0 当前 DOWN/无载波观察 |
| 键盘 | USB Keychron Z7 Max（1-1.1，3434:0404），现场有显示器（DP-1 connected） |

## 2. 内存与地址映射（DT + `/proc/iomem`）

DRAM 基址在 1 TiB 以上，不是 32 位地址：

| 项 | 物理地址 |
|---|---|
| `memory@800000000/reg` | base `0x10001384000`, size `0x3df51c000`（到 `0x103e089c000`），末尾另有 `0x103e08d0000` + `0x4000`（phram flash） |
| 可用 System RAM 起点 | `0x10001384000`（首个 System RAM 区段） |
| 最高 System RAM | `0x103e08d3fff` 附近（`/proc/iomem`） |
| simple-framebuffer（DT chosen） | base `0x103e5300000`, reg size `0x2c6000`；reserved-memory `framebuffer@103e5300000` 预留 `0x854000` |
| 固件保留 | 大量 `asc-firmware@`、`dcp_data@`、`gpu-firmware`、`sio-firmware-data@`、`uat-*` 等，须以 UEFI 内存图为准，不能作为普通 RAM 分配 |

内存图必须从 loader 传给内核的 UEFI 内存图派生；Apple 的 RAM 在 1 TiB 基址上，EwokOS
必须把 `RAM_BASE` 设为 `0x10000000000`（或 `0x10001384000`，取决于链接/直接映射方案），
`MAX_USABLE_MEM_SIZE` 覆盖约 16 GiB（`top - base ≈ 0x3e0000000`），页面表池和
`kmalloc` 布局按 span 计算。

## 3. 关键外设物理地址（来自捕获的 DT）

| 设备 | 物理地址 | 备注 |
|---|---|---|
| AICv3 interrupt controller | core `0x381000000` size `0x1cc000`；event `0x381040000` size `0x4000` | compatible `apple,t8132-aic3` `apple,t8122-aic3`，`reg-names = core,event`；AICv3 `IRQ_CFG` 偏移 `0x10000` |
| Arch timer | ARM generic timer，CNTFRQ 1000 MHz（Linux 日志 `hyp-virt`）；DT interrupt 为 AIC FIQ 源（type=1）：phys=(1,2,4)、virt=(1,3,4)、hyp-phys=(1,0,4)、hyp-virt=(1,1,4) | Apple AIC 的 arch timer 走 **FIQ**，不走 AIC IRQ event；EL1 下走 EL0 定时器索引（GUEST→EL0 映射） |
| Watchdog（Apple SoC Watchdog） | `0x3882b0000` size `0x4000`，compatible `apple,t8132-wdt` `apple,t8103-wdt` | 参考时钟 `clock-ref` = 24 MHz（`0x16e3600`）。寄存器：WD1_CUR `+0x10`、WD1_BITE `+0x14`、WD1_CTRL `+0x1c`（RESET_EN bit2）；WD1 触发整机复位 |
| UART（S5L） | `0x3ad200000` size `0x1000`，IRQ = AIC hwirq 1046（type 0, level high） | compatible `apple,s5l-uart`；Linux 注册为 ttySAC0，但 Mac mini 无外部可接调试串口 |
| NVMe ANS2 | NVMe reg（ADT reg[9]）`0x4c5cc0000`（驱动访问到 `0x24910`，映射 `0x60000`）；NVMMU reg（ADT reg[3]）`0x485cc0000` size `0x60000`；ans mailbox `0x481600000`、`idle 0x483000000`；SART `0x485c50000` | `apple,t8132-nvme-ans2`，依赖 RTKit/固件协处理器，非早期可移植路径；M4 必须分开 reg[9] NVMe 与 reg[3] NVMMU；SPTM `sptm_init_nvme` 佐证 `nvmmu=reg[3]+0x28000`、`TCB_STATUS=+0x1120=0x29120`、`queue_bar=reg[9]` |
| PCIe RC | `0x1cb0000000` ECAM `0x1000000`；BAR 窗口见 `/proc/iomem`：WiFi `b80000000..b821fffff`，tg3 `bc0000000..bc001ffff`；PMGR/PCIe 寄存器 `0x494000000`（rc）、`0x490028000`/`0x492028000`（port0/2）、`0x497020000` 等 | 固件已完成枚举/链路/窗口配置，可作为用户态 PCIe 枚举起点 |
| WiFi PCI | `01:00.0` 14e4:4434（BCM4388，brcmfmac，MSI），`01:00.1` 14e4:5f72（无驱动） | 需 BCM4388 固件（rootfs `/lib/firmware/brcm/*sakhalin*`） |
| 有线 PCI | `02:00.0` 14e4:1682（tg3，MSI） | BAR0 `0xbc0000000` 64K，BAR2 `0xbc0010000` 64K，ROM BAR `0xb82100000` 8K；eth0 目前 DOWN |
| USB | `402280000.usb` / `40a280000.usb` / `412280000.usb` / `41a280000.usb`（DWC3），CIO/PHY 多组 | xhci-hcd.1/2 已由 Linux 接管，Apple DART 在各控制器下 |
| Display | DCP `286e00000` / `30ae00000` / `48ae00000`，DART 多组，I2C `3ad014000`/`3ad01c000`，DP PHY | UEFI/Boot 阶段有 simple-framebuffer；DCP 需 RTKit 协处理器 |
| SMC | `38c600000.smc`（RTKit），macsmc-reboot 负责重启/关机 | 重启路径由 SMC 接管 |
| DART 运行态（Linux 日志） | 显示 DCP/DISP 各 DART 为 `locked=1`、`ias=36`；USB `412f00000/412f80000` 为 `locked=0`、16 streams、`AS 42 -> 42`；tg3 `492000000` 为 `locked=0`、19 streams、`AS 42 -> 42` | 显示用户态用 3 级页表；内核 USB/tg3 用 4 级页表 + `TCR.FOUR_LEVEL` |

### 帧缓冲（早期唯一可靠输出）

DT `/chosen/framebuffer@103e5300000`（`apple,simple-framebuffer`）：
- 物理 `0x103e5300000`，reg 长 `0x2c6000`
- `width=640`、`height=1136`、`stride=0xa00`（2560B）、`format="x8r8g8b8"`（32bpp）
- Linux 日志：`simple-framebuffer ... fb0`；`Console: switching to colour frame buffer device 80x71`
- 该区域在 DRAM 顶端的 reserved-memory 中，EwokOS 内核早期日志与用户态显示驱动器都应使用它

### AIC v3 中断要点（参考 Linux `drivers/irqchip/irq-apple-aic.c`，仅作硬件行为参考）

- IRQ 源（level/edge）经 AIC `EVENT` 寄存器读取：`event = AIC_EVENT`（type = bits[23:16]，num = bits[15:0]；type=1 为 IRQ，type=4 为 IPI）。
- AICv2/v3：`IRQ_CFG` 起始 `0x2000`（v2）/`0x10000`（v3），按 `max_irq` 排布 `IRQ_CFG`、`SW_SET`、`SW_CLR`、`MASK_SET`、`MASK_CLR`、`HW_STATE`；`AIC2_CONFIG`（`0x14`）写 `ENABLE`（bit0）。
- 读 `EVENT` 自动 ack 并 mask 对应 IRQ；处理完需在 `MASK_CLR` 重新 unmask。
- 目标 CPU 由 `TARGET_CPU`（v1）/`AIC2_IRQ_CFG` 字段配置（Linux 对 v2/v3 在 IRQ_CFG 写 target）。
- Apple 的 FIQ 源（arch timer、PMU、fast IPI）走 FIQ 异常；EwokOS 需要 FIQ 向量转发，或架构层提供弱 FIQ 钩子（需记录为公共层改动）。

## 4. 引导链与 one-shot 调试（安全机制）

详细流程与安全纪律见 [`grub-oneshot-guard.md`](grub-oneshot-guard.md)。要点：

- GRUB 实际读取 `/EFI/BOOT/grub.cfg`（ESP 上还有 `/grub/grub.cfg`、`/grub2/grub.cfg`、
  `/EFI/fedora/grub.cfg` 三份同内容副本，部署时保持同步或明确只改 ef boot）。
- 一次性覆盖使用 GRUB 专用环境文件 `/grub/ewokos.env`（1024 字节，`# GRUB Environment Block\n`
  头 + `k=v` 行 + `#` 填充），通过 `load_env -f ($boot)/grub/ewokos.env` 读取。
- 已实测 `load_env/save_env` 可用（2026-12-20 首次验证：`ewk_seen=yes ewk_cfg=efboot` 正确写回）。
- 现行守卫（2026-12-20 复盘后）：由 `EFI/BOOT/BOOTAA64.EFI` dispatcher 实现 one-shot：
  匹配 `/EFI/EWOKOS/request` 后先将其覆写为 `cleared\n` 并回读校验，再关闭 MMU 以物理地址
  武装 WD1（24 MHz × 77s，CUR=0、BITE=ref*77、CTRL=RESET_EN），跳转内核；无/畸形 request
  直接 LoadImage 原始 GRUB。EwokOS 启动后由 `powerd` 每秒写 `CUR=0` 保活，整机卡死或
  powerd 失效时 WD1 自动复位，request 已 cleared → GRUB → 默认 Linux。

## 5. 现场操作注意事项

- 设备重启后 DHCP 可能分配新 IP（2026-12-20 实测从 `192.168.5.182` 变为 `192.168.5.183`）；
  需按无线 MAC `d0:11:e5:7e:b3:22` 在 `192.168.5.0/24` 中扫描定位。
- `vfat` 模块未内置，修改 ESP 前在 182 上先 `modprobe vfat`，再挂载 `/dev/nvme0n1p4`。
- ESP 备份在 `/Users/tony/work/macos/apple-m4-backup/esp-before-20261220.tar`
  （含原始 4 份 grub.cfg、grubaa64.efi、`ubootefi.var`）。
- `ubootefi.var` 是 U-Boot 的 EFI 变量存储文件（ESP 根目录），SetVariable 测试需保留备份。

## 6. Bringup 顺序与状态

| 阶段 | 内容 | 状态 |
|---|---|---|
| 0 | 硬件取证、目录骨架、GRUB one-shot + watchdog 守卫、探测 EFI | 完成（2026-12-20） |
| 1 | kernel：启动握手（EFI loader→kernel）、早期页表、bootinfo、AICv3、CNTV/FIQ、内存图、framebuffer 控制台、WD1 复位 ABI | 真机 + QEMU 验证通过 |
| 2 | ramfs：复用 system/basic 构建 apple/m4 rootfs/initramfs 流程 | 真机 + QEMU 验证通过 |
| 3 | network：BCM4388 WiFi（brcmfmac 等价用户态驱动）/ netd；tg3 有线 | WiFi 真机通过：扫描/关联 WPA2/DHCP `192.168.5.204`/flow ring 收发；tg3 完成 MMIO/PHY 初始化，无网线待接线复测 |
| 4 | other driver：显示/DCP、NVMe、USB Hub/HID、帧缓冲 console、SMC/PMU、GPIO、reboot | 真机验证 DCP/NVMe/双 Hub/SMC init/PMU/reboot/console；HID/MSC 需外设、SMC shutdown 需按键恢复 |

## 6.1 GPU（AGX / Apple9）与 2D/3D 加速

- **驱动位置**：`system/libs/agx`（`libagx.a`，硬件启动/队列/VM/预编译 shader）、`system/libs/bsp`（`bsp_g2d.c` 2D、`bsp_g3d.c` portablegl 3D）、`system/libs/m4pglc`（portablegl 的 Apple9 后端，固定几何 GLSL 文本映射到预编译 kernel id）。
- **硬件路径**：PMGR 上电 -> ASC/SGX RTKit 握手与 initdata -> UAT 16 KiB 页表 -> 固件 work/microseq 队列（outer ring + notifier）；固件完成事件位于 256 项共享事件环 `0xfffffc200003f1c0`/`0xfffffc200003f440`，驱动每次派发/轮询排空并推进读游标，避免第 256 次提交时队列停摆。
- **预编译 kernel**：`agx_shaders_gen.h` 内嵌 2D fill/fill_alpha/copy/blend/scale、ARGB→DCP `w30r` 扫描转换 `copy_w30r`、3D color/lit/tex/texcol/inst 变换与光栅 kernel，以及合并 fb+depth 清屏 `clear2`；geometry kernel 的 root-word 采用按用途独立的 128 MiB 级 VA 槽（VOUT/FB/DEPTH/POS/ATTR2/TEX/UNIFORM/GEAR），同帧复用不再反复 remap/TLBI。光栅内核（gouraud）使用深度字 bit24 作逐像素所有权位，将 fb 颜色写入与 24-bit 深度发布原子化，修复并行 lane 下 `atomicMin(depth)` 后普通写 fb 的深度/颜色竞争（茶壶破洞/闪烁）。
- **2D 验证**：`make -C hardwares/apple/m4/efi bundle PROFILE=g2d`（`init.g2d.rd` 启动 g2dd + `m4g2dtest`）；已通过 fill、blit、fill_alpha、blit_alpha、scale、pgl_clear（像素逐个校验）、双缓冲交替重映射、640x480 大图与 25x17 奇数尺寸校验，300 次连续派发无超时。`bsp_g2d_blt_phy` 走 `copy_w30r` 内核输出 w30r，恢复 `displayd` 的 GPU scanout，避免 ARGB 直写 w30r 导致花屏，也消除 CPU w30r 转换与桌面合成并发造成的画面跳动。
- **3D 验证**：`libGLESv2.a` 以 `PGL_G3D=yes`、`PGL_G3D_FRONTEND=no`、`PGL_G3D_COMPILER_DIR=.../libs/m4pglc` 构建；`hardwares/apple/m4/system/bin/m4g3dtest` 对 color/lit/tex/texcol 四类路径做 `glGpuActiveEWOK()==1` 与 `glReadPixels` 像素校验；`teapot`（lit）在全桌面 640x480+HUD 下 GPU 路径无 `PGLG3D: mesh draw FAIL`/超时，帧率采样 204–227 FPS（典型 221–223）。取证探针与测试工具已从最终镜像清理。
- **性能口径**：clear2 + xform + raster 已融合进单个 CDM 流 / 单个固件 Work（三组独立 group-count 偏移与 UBO 缓冲，compute-only barrier 连接各 launch）；640x480、18816 顶点/6272 三角形网格完整帧（含客户端 staging/IPC）约 1.0 ms，纯小图元派发约 0.40 ms/次（单 Work 固件固定等待约 0.34 ms 已接近下限）。全桌面 `teapot` 640x480+HUD 实测约 204–227 FPS（深度锁与 GPU w30r 扫描均在路径内）。三角网格较大时（如全屏双三角形）单 lane 三角形扫描仍会成为瓶颈，可按需增加多 lane 光栅 kernel。
- **共享代码依赖**：3D 路径本身只改 `hardwares/apple/m4/` 内代码；portablegl 现有首帧 clear 色在首次 GPU bringup 前被重置、以及每帧 `pgl_Clear` 仍 CPU 清深度等客户端开销属于共享层待审批优化项，记录在 `shared-code-changes.md`。

## 7. 真机与 QEMU 的关键差异检查（离线整理）

- **物理地址宽度**：M4 DRAM 在 1TiB 以上，`TCR_EL1.IPS` 必须 ≥42 位。已在共享
  `boot.S` 改为从 `ID_AA64MMFR0_EL1.PARange` 动态设置（见 `shared-code-changes.md`）。
- **16K granule**：QEMU 必须用 `-cpu max`；`cortex-a72` 不支持 16K 会报 level1
  translation fault。
- **定时器**：Apple 走 AIC FIQ，不经过 AIC IRQ event；`boot.S` 默认只清 DAIF.I，
  Apple BSP 在 `timer_set_interval()` 武装 TVAL 后单独 `daifclr #1` 解 FIQ。
- **内核 VM 中的 UEFI runtime**：为了 `SetVariable` 日志，把 memmap type 5/6、
  runtime/system table 页和 `EFI_IO_PHYS` 参数页在 kernel_vm 中按 VA==PA 映射
  （地址落在 1TiB 附近的未使用高半区 slot 16）；映射失败时 `apple_m4_efi_runtime_ok=0`，
  `uart.c` 自动关闭 EFI 变量日志，不会调用未映射的 runtime。
- **loader 保留区**：loader 用 `AllocatePages(AllocateAddress)` 预留
  `[BOOTINFO_PHYS, KERNEL_PHYS+32MB)`（覆盖 kernel BSS、页表池与 kmalloc bootstrap
  预计 ~18MB）；若该段不是 Conventional 会 `fatal_reset` 回 Linux。
- **内核加载地址**：`APPLE_M4_KERNEL_PHYS` 必须与 `kernel/config.mk` 的 `LOAD_ADDRESS`
  一致（当前真机 `0x10011384000`）；loader 与 kernel 均加了编译期断言防止漂移。
- **看门狗策略**：WD1 不在 UEFI MMU 开启时直接写（U-Boot 页表未必映射 SoC MMIO）；
  在 `jump_no_mmu` 关闭 MMU/缓存后、跳转内核前以物理地址武装 77 秒守卫。EwokOS 启动到
  `powerd` 后每秒写 `CUR=0` 保活（loop 线程），系统整体卡死或 powerd 停止时停止喂狗，
  WD1 复位后 request 已为 `cleared`，自动回到 Linux。
