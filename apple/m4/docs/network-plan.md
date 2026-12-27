# 网络 bringup 方案（阶段 3，离线资料整理）

> 状态：仅资料整理与路线评估，未在真机执行任何网络相关测试（真机高风险操作需用户许可）。

## 硬件与 DT 证据

| 设备 | PCI BDF | ID | 驱动（Linux） | DT / IOMMU 映射 |
|---|---|---|---|---|
| 有线以太网 | `0000:02:00.0`（pcie port2 / bus 2） | `14e4:1682`（BCM57762，tg3） | tg3 内建；日志识别 Tigon3 rev 57766000，PHY 57765 千兆 | `ethernet@0,0` 在 `pci@2,0` 下；`iommu-map` 0x200 → DART `0x492000000`（19 streams），输出 stream 1；MAC `d0:11:e5:8f:1e:36` |
| WiFi | `0000:01:00.0`（pcie port0 / bus 1） | `14e4:4434`（BCM4388/6） | brcmfmac（固件 `brcmfmac4388c2-pcie.apple,sakhalin-*`，rootfs `/lib/firmware/brcm`） | `wifi@0,0` 在 `pci@0,0` 下；`iommu-map` 0x100 → DART `0x490000000`，输出 stream 1；MAC `d0:11:e5:7e:b3:22` |
| BT | `0000:01:00.1` | `14e4:5f72` | 无驱动（hci_bcm4377 not active） | 同 port0 |

PCIe 根复合体 `pcie@1cb0000000`（`apple,t8132-pcie`）：
- ECAM `0x1cb0000000` 16MB；RC reg `0x494000000`，port0 `0x490028000`，port2 `0x492028000`，PHY0/2 `0x497020000`/`0x497028000`，axi `0x496000000`；
- ranges：`0xb_c0000000` → `0xb_c0000000` size `0x20000000`（tg3 BAR 区 `0xbc0000000..0xbc001ffff`）；`0x0_80000000` → `0xb_80000000` size `0x40000000`（wifi BAR 区 `0xb80000000..0xb821fffff`）；
- 固件/U-Boot 已点亮链路并分配好 BAR（Linux 日志 PCIe Link up，tg3/brcmfmac probe 正常）；EwokOS 侧无需重新训练 PHY，只需 ECAM 访问 + BAR 映射 + DART。

## 关键约束：Apple DART

tg3/wifi 的 DMA 都经过各自 port 的 Apple DART（IOMMU，4KB 页表）：
- tg3：DART `0x492000000` 的 stream 1（`iommu-map` 0x200 → out 1）；
- wifi：DART `0x490000000` 的 stream 1。
- 参考 Linux `drivers/iommu/apple-dart.c`：DART 寄存器包括 `PARAMS/TLB/STREAM_CMD` 与 per-stream 的 `TCR`/`TTBR`/`DART_STREAM_*`；需要为设备 stream 分配页表，把 DMA 描述符/缓冲区物理页（EwokOS 页是 16KB 粒度？DART 页 4KB）映射到设备 IOVA。
- 由于 EwokOS 物理页 16KB 对齐且内核 DMA 缓冲区在 DRAM 高地址（1TiB+），DART 表项必须用实际物理地址（48-bit 输出地址）建立映射；DART 页表本身放在普通 RAM 并用 SYS_MEM_MAP_NOCACHE/直写可见。
- 先决条件：需要先只读映射 DART 寄存器（`0x492000000`/`0x490000000` 各 0x4000）了解固件/冷启动后的初始状态，确认是否需要重新编程；warm reset 后 Linux 留下的配置不可依赖。

## 路线对比

| 路线 | 优点 | 难点 | 结论 |
|---|---|---|---|
| A. 有线 tg3（BCM57762） | 无外部固件下载；驱动轮询模型清晰（TX/RX/MBUF 描述符环 + MAC 模式）；用户态 EwokOS 已有 `bsp_eth_*` 轮询契约（8gen3 `drivers/net/net.c`） | tg3 寄存器面很大（18k 行内核驱动），需参考 `drivers/net/ethernet/broadcom/tg3.c` 实现最小 TX/RX ring + PHY link；需要处理 DART stream | **优先尝试**（前提：现场确认网线已插且 link up；当前 eth0 DOWN，未知载波） |
| B. WiFi brcmfmac BCM4388 | 当前 Linux 就是靠 wlan0 上 `192.168.5.x`，无需网线 | 需要 PCIe 枚举 + DART + 从 rootfs/固件加载 `brcmfmac4388c2-pcie.apple,sakhalin-*.bin/clm_blob`（经 PCIe firmware download）+ 802.11 关联/WPA2（cfg80211 等价物，工作量远大于网卡 DMA） | 后置，若有线不可用再评估最小 STA 方案 |
| C. USB 网卡 | 复用 xhci 栈 | 现场只有 Keychron 键盘，无 USB 网卡 | 不具备条件 |

## EwokOS 侧接口与脚手架（待阶段 3 实现）

- 参照 8gen3：`system/drivers/net/net.c`（已共享自 qcom 8gen3，可复制到 `hardwares/apple/m4/system/drivers/net/`）+ `libs/bsp` 的 `bsp_eth_*` 契约：
  `bsp_eth_init/poll/read/write/read_mac/can_write/pending_rx/stats`。
- 用户态网络栈：`system/network` 的 `netd`/`socket` 等已由共享构建提供；只需启动 `/drivers/m4/net /dev/eth0` 与 `/drivers/netd /dev/net0 /dev/eth0`。
- 需要新增的用户态 MMIO：
  - ECAM `0x1cb0000000`（读 PCI config：vendor/device/class/BAR）；
  - BAR0 `0xbc0000000`（64KB，MAC/PHY 寄存器）、BAR2 `0xbc0010000`（64KB，MSI/杂项）；
  - DART `0x492000000`（0x4000）。
  均通过 `SYS_MEM_MAP`（Device）映射；内核 `platform_user_mem_window_ok` 弱默认允许，无需公共改动。
- DMA 缓冲：当前内核 `arch_dma_range` 默认覆盖 allocable RAM（1TiB+ 高地址）；DART 页表映射 4KB 粒度即可。用户空间 `bsp_eth` 可通过 `ewoksys/dma` / shm 获取物理地址（需要确认 `SYS_SHM_PHY_ADDR` 与 DART 衔接）。

### DART2（t8110）关键格式（Linux apple-dart/io-pgtable-dart 参考）

- DT compatible `apple,t8132-dart` `apple,t8110-dart`；DART 日志 `pagesize 4000`（hex=16KB，
  与 EwokOS 16K 页一致），`AS 42 -> 42`（ias/oas 42 位，四层页表）。
- 寄存器（相对 DART base）：`PARAMS1 0x00`、`PARAMS2 0x04`、`PARAMS3 0x08`、`PARAMS4 0x0c`、
  `ERROR 0x100`、`ERROR_ADDR_LO/HI 0x170/0x174`、`PROTECT 0x200`、
  `ENABLE_STREAMS 0xc00`/`DISABLE_STREAMS 0xc20`、`TCR 0x1000 + sid*4`、
  `TTBR 0x1400 + (sid*ttbr_count + idx)*4`（t8110 ttbr_count=1）。
- `TCR`：bit0 TRANSLATE_ENABLE，bit1/2 BYPASS_DART/BYPASS_DAPF，bit3 FOUR_LEVEL。
- `TTBR`：bit0 VALID；地址字段 = `(paddr >> 14) << 2`（即 `>>12`，16KB 对齐）。
- `APPLE_DART2` PTE：bit0 VALID，bit1 NO_CACHE，bit2 NO_WRITE，bit3 NO_READ；
  PADDR 字段 bits[37:10] = `paddr >> 4`（即实际物理地址 bits[41:14]，16KB 页对齐）；
  子页保护 bits[63:40] = start 0 / end 0xfff（整页允许）。
- 页表也是 16KB 粒度的表（2048×u64），可用 EwokOS 16KB 页直接分配；表本身物理地址填入
  上级表项同样按 `paddr>>14` 编码。42 位 IOVA 索引：top `(iova>>36)&0x7ff`（有效 0..63）、
  mid `(iova>>25)&0x7ff`、leaf `(iova>>14)&0x7ff`。
- 已实现纯页表构造器 `system/libs/bsp/src/bsp_dart_pt.c`（`bsp_dart_pt_init/map/lookup`，
  与硬件寄存器解耦，表分配由回调提供）；主机单测 `tests/dart_pt_test.c` 覆盖 PTE 编码、
  42 位高端 IOVA 索引、重复/未对齐拒绝，已 PASS（`cc -I include tests/dart_pt_test.c
  src/bsp_dart_pt.c && ./a.out`），并已编入 libbsp.a。
- 已实现 PCIe ECAM 配置空间访问层 `system/libs/bsp/src/bsp_pci.c`（`bsp_pci_map_ecam/find/bar_addr/enable`，供 tg3/brcmfmac 发现设备与映射 BAR）。
- 已实现用户态硬件层 `system/libs/bsp/src/bsp_dart_hw.c`
  （`bsp_dart_hw_init/map/activate`）：映射 DART 寄存器、校验 pagesize=16K/IAS=42、
  用 dma_alloc 分配 16K 页表、按 Linux 顺序清 TCR/TTBR、全流 ENABLE_STREAMS、
  清 ERROR、逐流 TLB flush、为指定 sid 写 TTBR=`1|(top_phys>>12)` 与
  TCR=`0x9`（TRANSLATE_ENABLE|FOUR_LEVEL）；仅离线编译，待获许可后由 hwprobe 数据与真机验证。
- 初始化流程（Linux `apple_dart_hw_reset` 参考）：确认 `PROTECT` 未被固件锁
  （lock bit0）、清全部 stream TCR/TTBR、向 `ENABLE_STREAMS` 写全 1 全局使能
  （TCR=0 保持隔离）、清 ERROR/ERROR_MASK、逐流 `TLB_CMD` op=FLUSH_SID 刷 TLB、
  再写目标 sid 的 TCR/TTBR（`TTBR=1|(top_phys>>12)`，`TCR=0x9`）。
  tg3 无 `dma-coherent` 属性，leaf PTE 设置 `NO_CACHE`（与 Linux
  `io-pgtable-dart` 对非相干设备一致）。tg3=0x492000000 sid1；
  wifi=0x490000000 sid1。

## 只读探测工具（已离线准备）

`system/bin/hwprobe/hwprobe.c`（打包进 initramfs，但默认 profile 不执行）通过
`SYS_MEM_MAP` 只读映射 ECAM `0x1cb0000000`、DART `0x490000000/0x492000000`、
tg3 BAR0 `0xbc0000000`，把 PCI 配置、BAR、DART params/TCR/TTBR、tg3 MISC_HOST_CTRL/MAC_MODE
经 `SYS_KPRINT` 打到内核日志（真机即帧缓冲 + EwokLog）。真机使用时构建
`make -C hardwares/apple/m4/efi HWPROBE=1 bundle`，将 `init.hwprobe.rd` 作为 profile，
且必须获得用户许可后才可在真机运行。

## 已实现的轮询 tg3 驱动（真机 MMIO/PHY/环回 DMA 已验证，link/DHCP 待网线）

- `system/libs/bsp/src/bsp_eth.c`：BCM57762（14e4:1682，ASIC rev 0x57766）轮询驱动：
  - ECAM 查找 bus2 device0、映射 BAR0、DART stream1（`bsp_dart_hw`）映射全部 DMA 页，
    16KB 对齐的 status/TX ring/RX producer/RX return ring/512 TX 缓冲/200 RX 缓冲；
  - 按 Linux tg3 的 57766 路径做 core reset、GRUB/CPMU/DMA/bufmgr 初始化、MAC 地址/接收规则、
    host coalescing、TX/RX ring 寄存器配置，不启用中断/TSO/checksum offload/EEE 固件；
  - PHY addr 1 MII 自协商（10/100/1000 半双工/全双工），轮询 BMSR/AUX_STAT 后按速率设置
    MAC_MODE（GMII/MII + 半双工）；`bsp_eth_poll` 轮询 TX consumer、回收并补发 RX 缓冲。
- MAC 地址经 loader 从 DT `ethernet@0,0/local-mac-address`、`wifi@0,0/local-mac-address`
  写入 bootinfo/platform_data（bootinfo version 2），`m4probe` 会打印两个 MAC 供上板核对。
  实测 ADT 的 `mac-address-ethernet0/wifi0` 为全零，m1n1 生成的 FDT 也可能是全零；
  `bsp_eth.c` 因此在 DT MAC 无效时按 Linux `tg3_get_device_address` 回退读取
  tg3 SRAM MAC mailbox（`NIC_SRAM_MAC_ADDR_HIGH/LOW_MBOX`）及 `MAC_ADDR_0_HIGH/LOW`
  寄存器，真机 MAC 以硬件读取结果为准。
- `system/drivers/net/net.c`（8gen3 轮询契约适配）+ `init.net.rd`：
  `make -C hardwares/apple/m4/efi PROFILE=net bundle` 生成带 `/drivers/m4/net`、`netd`、
  `ipconfig` 的网络 profile（默认 profile 不启动网络，必须获许可后再上板运行）。
- 已知未验证点：代码仅通过交叉编译与寄存器对照，尚未在真机跑过任何写寄存器/DART 操作。

## 建议的上板顺序（获用户许可后）

1. 只读：用户态程序映射 ECAM/BAR/DART，打印 PCI 配置、tg3 寄存器、DART TCR/TTBR、PHY 链路状态（不写寄存器、不重启）。
2. 若网线 link up：DART stream 映射测试 + tg3 最小复位/初始化 + 轮询收发包（不启用中断）。
3. 接入 `drivers/net` + `netd`，在 rootfs=self ramfs 中 ping 网关/SSH 验证。
4. 若只有 WiFi 可用，再评估 brcmfmac 固件加载路径。

### Linux 运行态寄存器对拍与 tg3 初始化修正（2026-12-23）

在 192.168.5.204 上将 Linux `eth0` 临时 `ip link set eth0 up`（无载波），用
`ETHTOOL_GREGS` 读取 tg3 运行态寄存器（随后恢复 down），确认 57766 的基线：
`MAC_MODE=00e04808`、`MAC_TX_MODE=00000102`、`MAC_RX_MODE=01ff0002`、
`HOSTCC_MODE=00000302`、`WDMAC_MODE=200003fe`、`RDMAC_MODE=188303fe`、
`SNDBDI_MODE=00000016`、`SNDBDC_MODE=00000002`、
`DMA_RW_CTRL=01f802d0`、`GRC_MISC_CFG=20081082`、`GRC_LOCAL_CTRL=01009218`、
`MAC_RCV_RULE_0/1=42000000/06000004`、`MAC_HASH_REG_0=80000000`。

据此修正驱动初始化：`MISC_HOST_CTRL` 低 16 位 0x298、清零内部 SRAM
0x300..0xb4c、SEND_RCB 标志 0x4000（RCV_RET 标志 0）、`HOSTCC` 字段/
模式 0x302 与 0x3c44=0xb00、`MAC_RX_MODE=01ff0002`、`SNDBDC_MODE=2`、
`SNDBDI_MODE=0x16`、`MAC_LED_CTRL=0x800`、`MAC_HASH_REG_0=0x80000000`、
`STD_REPLENISH_LWM=0`、`BUFMGR_DMA_LOW/HIGH=0`、`DMA_RW_CTRL=0x01f802d0`、
`GRC_LOCAL_CTRL=0x01009218`，tg3 DART IOVA 基址使用低窗口 0x40000000。
DART 关联寄存器核对：`TCR=0x9`、`TTBR=0x100126cd`、ERROR/ERROR_MASK=0。
邮箱写统一为双写+读回刷新（IRQ/TX/RX producer、return consumer），覆盖 Linux
按芯片标志选择双写或 flush 的差异。本机寄存器与 Linux 运行态已一致；无网线时
PHY 回环（BMCR 0x4140/0x6100）
仍不推进硬件 TX 描述符消费（`hwtx=0`），与此前记录的 57762 无链路环回限制
一致，接线后再验证链路/TX/RX/DHCP。临时探针已全部移除。

### BCM4388 WiFi bringup（2026-12-23 真机通过）

WiFi 路线已跑通到关联、DHCP 与 TCP 日志回传，可在 EwokOS 运行期间不切 Linux 抓日志：

- 驱动位于 `system/drivers/wlan/`：`m4_wifi.c`（硬件/DART/固件下载/msgbuf/scan/flow/TCP 数据面）、
  `main.c`（`/dev/wl0` vdevice、JSON devcmd、自动扫描/连接）、`brcm/command.c`（dcmd/iovar/
  connect）、`utils/`（PBKDF2/config/log），复用 `displayd` 的 SMC/ASC/RTKit/DART 平台实现。
- 上电与枚举：SMC PMU `gP13`（key `0x67503133`）写 `0x01000001` 打开 port0；枚举需重试约 2s；
  endpoint BAR0=`0x82000004`（CPU `0xb82000000`）、BAR2=`0x80000004`（16MB TCM）。
- DART：phys `0x490000000`，16KB 页，IAS/OAS 42；仅配置 stream 1 会导致固件 `TRAP`/DMA 数错，
  必须为 **全部 19 个 stream** 写同一套 TTBR/TCR（`0x9`），IOVA 取高窗口 `0x20000000000`。
- 固件：DMP/CA7 释放跳过 TCM[0]，SYS_MEM rev12 bank 布局；Apple RTLV footers
  （fe51/fe54/fe53/0e2d）+ `.sig` 载荷 + random seed；CLM/TXCAP `dload_data_le` 必须为
  12-byte flexible header，单块≤1400 字节，长度=`sizeof(header)+chunk`。
- msgbuf：flags `0x78010007`（version 7），common ring 深度 `{64,2048,64,1024,2048}`，
  item 尺寸 `{40,32,24,24,40}`；H2D/D2H 索引区、flow ring 2（512×48）、event 8/ioctl 8（8KB）
  与 1791 个 RX 缓冲；`repost` 必须保留 pktid `used` 状态，否则控制缓冲泄漏后固件报 GEN_STATUS 9。
- 控制面：`event_msgs_ext` 需 28 字节 mask（ver=1, command=3 SET_MASK）；`bus:txglom` 为 SDIO-only
  跳过；`escan`/`scan_params` 版本均为 3；ESCAN_RESULT (code 69) 的 `status=8` 为 partial，
  `status!=8` 表示扫描完成；`SET_WSEC_PMK` (268) 必须发送与目标驱动一致的 **262 字节** 定长载荷
  （key_len/flags/二进制 PMK 起始 offset 4，其余补零，旧 70 字节返回 BCME_BADLEN -24）；
  `join_pref` 与 `bw_cap` 的固件错误为可选提示可忽略。
- 数据面：关联后创建 flow ring 2，`TX_POST`/`TX_STATUS` 与 `RX_CMPLT` 正常收发；
  `netd` 自动 DHCP 得到 `192.168.5.204`。
- 实时取日志：`init.wifi.rd` 以 `m4logd -p 8080 &` 启动（`m4logd` 映射内核 scratch 日志并起
  HTTP 线程）。EwokOS 运行窗口内执行 `curl http://192.168.5.204:8080/` 即可拿到当前启动日志；
  77s WD1 守卫超时后仍自动复位回 Linux。仓库内 `etc/wlan/network.json` 保持为空，真机测试时在
  部署阶段把本地凭据注入 `INITRAMFS.IMG:/etc/wlan/network.json`，不把密码写入源码。


### tg3 PHY loopback TX/RX DMA 真机验证（2026-12-27）

- 新增 `bsp_eth_loopback_test()` 与 `/bin/m4avtest eth`：关闭 PHY APD/auto-MDIX，
  设 BCM57765 PHY internal loopback（BMCR `0x4140`，1000M full duplex），MAC_MODE
  GMII，发送 1514B 模式帧，轮询 `HOSTCC_MODE_NOW` 推进状态块，校验 TX consumer、
  RX return ring 描述符（std ring/opaque/error/len）与收到的完整帧数据，最后恢复
  PHY autoneg 与 MAC_MODE。
- 根因与修复：
  - **DART 全 stream 映射**：与 BCM4388 WiFi 相同，tg3 端点 DMA 可能携带非默认
    SID；只配置 `sid=1` 时 mailbox 已被接收（`SNDBDI_IN_PROD_IDX=1/2`）但 TX
    描述符从未被消费且无 DART error。将有效 TTBR/TCR 写入全部 stream 并全部刷 TLB
    后环回立即通过（`tx=1/1 rx=0->1`；随后公共 BSP API 连续 4 帧 `api_frames=4/4`）。
  - `HOSTCC_MODE` 写 `0x702`（CLRTICK_RXBD/TXBD+32BYTE；硬件回读 `0x302`），
    coalesce ticks 对齐 Linux CLRTCKS 默认 `RXCOL=0x14/TXCOL=0x48/RXMAX=5/TXMAX=0x35/RXCOAL=5/TXCOAL=5`。
  - 单队列不使用多队列 RSS：`MAC_RX_MODE=0x01000002`（原 `0x01ff0002` 为 Linux
    MSI-X/RSS 运行态）；`RDMA_RSRVCTRL |= FIFO_OFLW_FIX(0x4)`、
    `STD_REPLENISH_LWM=128`；57766 `SEND_RCB`/`RCV_RET_RCB` 不再写保留的 `+0xc`
    NIC_ADDR 字段；`SNDBDC_MODE=6`、`SNDBDI_MODE=6`（硬件回读分别为 `2`/`0x16`）。
- 真机验证（干净桌面镜像，无网线）：
  - `/bin/m4avtest eth` → `loopback rc=0 PASS normal tx=1/1 rx=0->1 txst=00000008
    wdm=00000000/00000000 dart=00000000 got=1514/ok api_frames=4/4 tx_prod=5 bad=-1`；
  - `/bin/m4avtest ethinit` → `init rc=-1 not present`（5s 无载波返回）；
  - 测试后桌面 `displayd/xserverd/xwm/misa/wland/sshd` 继续存活，无系统挂起。
- 最终干净桌面镜像（预注入 WiFi 配置）`INITRAMFS.IMG` MD5
  `e64fb9dea7a6874f3b0af4712e1a02db`（部署注入后 `09d28ad5c00be3f1bfaaf31507bafe97`），
  `KERNEL.BIN` MD5 `ef331d3273dd1234b826b19bd00ca9af`，`BOOTAA64.EFI` MD5
  `fdf24d8537055ae664d51d8bb269d656`。
