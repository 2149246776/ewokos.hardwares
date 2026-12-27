# Apple M4（Mac mini / J773g）设备驱动优化任务清单

目标：更新上游最新代码；继续调试优化 Mac mini M4 平台设备驱动；保证所有驱动可自动加载、自动识别连接参数、速度与延迟最优。

## 纪律（每项执行前核对）

1. 不根据当前连接写死参数（MAC/时序/EDID/速率/双工/PHY 地址/端口方向/PCI 位置/拓扑等必须从 DT、PCI 配置空间、EDID、PHY 状态或协商结果动态获取）。
2. 可能卡死的操作（固件加载、控制器/环复位、显示模式切换、总线/端口扫描、长时间压测、重启切换）先启动硬件看门狗守卫（loader WD1 + `/tmp/m4_watch.sh`）。
3. 网络任务（WiFi/Bluetooth 固件联调、Ethernet/netd 联调）放到最后；准备固件异常导致失联时的 WD1/断电恢复路径。

## 状态标记

- `[ ]` 未开始
- `[~]` 进行中
- `[x]` 完成（附验证证据）
- `[!]` 阻塞（记录原因与下一步）

## P0：上游同步与基线保护

- [x] P0-1 `hardwares` 上游同步：已 `git fetch origin` 并合并 `origin/main` `1834fcf4`（新增 `qcom/8gen3/3rd/robokala/etc/init.rd.nsh`），本地提交 `733bfa65`/`8c14493e` 与未提交驱动改动保留，merge commit `d487491c`。
- [~] P0-2 基线构建记录：
  - 2026-12-27 生产镜像：`BOOTAA64.EFI` md5 `b931277a48d91ad5f7877afbfedd2bb4`；`KERNEL.BIN` md5 `88e2c7d623874c8efd32c485c6577719`（bootinfo v6）；`INITRAMFS.IMG` md5 `47cf9202f94928c70581146ee508bbca`（desktop；WiFi 凭据部署时注入，未入库）。
  - 2026-12-27 M4 AGX 2D fill/clean 修复后部署镜像：`INITRAMFS.IMG` md5 `defa8faafc9782fb18dd13710b4a67bd`（含 WiFi 凭据注入；`BOOTAA64.EFI`/`KERNEL.BIN` 不变），ESP 备份 `/root/m4-esp-backup-20261227-0614`。
  - 2026-12-27 真机部署备份位于板端 `/root/m4-esp-backup-20261227-2144`、`/root/m4-esp-backup-dtbus-2230`。
  - `make -C efi qemu-test` -> `QEMU_TEST_PASS`。
  - `[!]` `PROFILE=qemu qemu-usb-test` 仍失败：USB 键盘/存储枚举和 claim 成功，但当前源码树缺少 `m4mscprobe`/`m4kbdprobe` 探针二进制（既有测试夹具缺口，待补）。

## P1：驱动自动加载与硬件发现审计（先非网络）

- [~] P1-1 盘点 M4 全部驱动/BSP/init 脚本与自动加载缺口：
  - 当前 `init.ramfs.rd` 自动加载 timerd/piped/ramfsd/nulld/logd/sessiond/wland/netd/m4soundd/avdd/sshd/g2dd/displayd/usbhostd/hid_keybd/hid_moused/btd/BT HID/powerd；`net`（内置 tg3）只在 `PROFILE=net` 加载，桌面未自动加载。
  - 2026-12-27 已清理：`logpersist`、`m4_btpaird` 源码/Makefile/init/EFI 打包项已移除；`powerd` keepalive 恢复 120s；`init.wifi.rd` 恢复原版；生产启动后 `/bin/ps` 无调试进程。
  - 2026-12-27 GUI 打开 app 失败修复：根因是 M4 desktop 镜像只打包了 `/bin/x/cube` 等 OpenGL app，未构建/打包 xlauncher 配置指向的 `/apps/xterm/xterm`、`/apps/xapps/xapps`、`/apps/xfinder/xfinder`、`/apps/setup/setup`、`/apps/utils/xcores/xcores`。已将 `xwin/apps` 纳入 M4 `desktop_sys` 构建，并在 EFI desktop bundle 中按目录打包上述 app；真机 `bgrun` 启动 xapps/xterm/xfinder/setup/xcores 均能创建可见 ready 窗口，测试后已清理临时窗口。
  - 剩余：`/drivers/m4/net`（tg3）自动加载需等物理网线/链路验收后处理（无网线时 `bsp_eth_init` 会等待 link 5s；按网络任务最后收口）。
- [x] P1-2 平台数据/loader 动态发现：bootinfo v6；loader 从 FDT 解析 `local-bd-address`、framebuffer 实际尺寸、Ethernet 所在 PCIe parent `bus-range`，经 kernel `platform_data` 下发。
  - 证据：真机 `m4bt: platform bt_mac d0:11:e5:83:dd:c1` -> `write bdaddr ... st=0`；`apple-m4 eth: PCI bus range from DT 2..2`；displayd 动态读取/分配真实 framebuffer。
- [~] P1-3 存储链路审计：NVMe ANS2、sdfsd 4Kn/GPT、缓存/队列参数动态化与吞吐基线。
  - 2026-12-27 真机自测：`m4avtest nvme` 通过 zero-copy n=1/2/3/16/240、virtual path、read_sg；rootfs 由 NVMe ext3 正常启动。剩余吞吐/队列深度基线待做。
- [~] P1-4 显示链路审计：已移除 displayd 固定 FB 物理地址/固定 58MB alloc/800x480/5120x2880/60 上限；按 EDID/DCP timing 动态选择并动态分配/映射 framebuffer，优先真实 sink timing。
  - 证据（真机 Back-right Type-C DP，5120x2160@60）：`/tmp/displayd.path=dcpext0/ATC3`；`displayd: timing 5120x2160 valid=1 fps=60.00`；`dynamic fb va=4430c74000 pa=1001b0fc000 size=44236800`；`mode set 5120x2160` + `surface set ret=0`。
  - 剩余：主 HDMI 路径、其他 Type-C 口及多屏热插拔需现场设备/线缆验证。
- [~] P1-5 USB-C/PD/ACIO/xHCI 审计：4 控制器/8 root ports、PD 方向/角色、DP/USB2 共存、端口自动探测与热插拔。
  - 2026-12-27 优化：`usbhostd` 集线器最大层级 2→5（与 xHCI route string 0..5 深度对齐），真机验证 depth=2 级联 hub（2109/0bda）及 depth=3 鼠标（24ae:2013）成功枚举，`hub too deep` 计数 0；无媒体读卡器/可移动 MSC 的空盘就绪探测由 20×100ms 缩短为 3×100ms，且 TEST UNIT READY 失败不再逐条刷日志；hub 端口失败重试加入 500ms→30s 指数退避，并修复失败 attach 重新置位 CONNECT_CHANGE 导致的 500ms 热插拔循环。
  - 证据：`/bin/ps` 中 `usbhostd` 空闲 CPU 从 33% 降至 0%，日志 `msc` 重试噪声降至启动期 10 行内；`/tmp/usb_state` 仍为 `controllers=4 root_ports=8 present=1111 display_atc=0001`。
  - 剩余：PD 角色互换/5 个物理口逐一验证需现场设备；USB LAN `0bda:8153` 当前无驱动被标为 unsupported（不在本轮五项主目标内）。
- [~] P1-6 音频/GPU/传感器/电源审计：codec/amp I2C 地址、AOP/ADMAC、AOP/AVD、GPU 2D/3D 参数动态化与延迟优化。
  - 2026-12-27 真机自测：`m4avtest audio` -> `cs42l84 rc=0 ready=1`、`tas2764 rc=0 ready=1 faults=0`；`m4avtest aop` -> `bsp_aop_probe rc=0 stage=18`；`m4avtest smp` -> core[3..9] 全部 active stage=7（10 核在线）。
  - GPU 诊断与优化（2026-12-27 最终结论）：
    - `g2dd` 高 CPU 根因（两项）：
      1. 2D 角色槽（SRC/DST/TMP）只有一个固定 GPU VA，cube/合成/扫描输出每帧交替占用不同 44MB 画布（5K 帧 2700 个 16KB 页），每个请求都要软件 UAT unmap+map 并 TLBI，实测约 1.3ms CPU/请求；改为每槽 16 个 alias VA 窗口，并在每次派发时修补 compute launch 的 root-word literal（`agx_patch_launch_resources`；Mesa compute launch 把 root_words 编成 literal 指令，不从 `g_data_cpu` 读取）。仅对 SRC/DST/TMP 启用 alias，3D 的 FB/VOUT/TEX/POS/DEPTH/UNIFORM 等槽保持固定 VA，避免破坏 3D 纹理/顶点绑定。稳态后 UAT 重映射命中率 ~100%。
      2. AGX 完成等待原先用 `usleep(10)` 推进，EwokOS `usleep<=200us` 实为 fine-counter 忙等；改为 `syscall(SYS_USLEEP, 1)` 停靠到下一个 tick，并将 M4 `kernel.conf` 的 `timer_freq` 提高到 8192Hz（~122us tick），实现零忙等 CPU 与 <0.2ms 级唤醒延迟；同时缓存固件事件环 CPU alias、去掉每派发 16KB params 清零。
    - 最终实测（真机 5120x2160@60 Type-C DP）：不限制 app 自身刷新率，`cube` `/tmp/cube.fps` 约 `163-184 GPU 1280x960`（`xinit.rd` 已移除 `fps:60`；`fps_async:1`），`pgl_draw` ~348/s，`g2dd` CPU 约 6%（优化前 54-65%）；`m4avtest g2dscale/g2dsa/g2drot/g2dtri/g2dblur` 全部 `bad=0`；桌面画面/窗口经截图核对正常。
    - 2026-12-27 setup 黑底/切页重影修复：`AGX_SHADER_FILL` 在真机上 rc=0 但无 store（152B/186B 两个 kernel 均复现），导致 opaque fill 与 clean（`graph_clear`/`graph_set`）静默失效；`bsp_g2d.c` 中 opaque `bsp_g2d_fill` 改走 `AGX_SHADER_FILL_ALPHA`（alpha=0xff 等价 raw overwrite），`bsp_g2d_clean` 改走 16×16 DMA 纯色源 + `AGX_SHADER_SCALE`（pu=pv=0）保留任意 alpha。`m4avtest g2dfill` 新增 `graphclean alpha0` 用例，真机 `g2dfill` 及 scale/sa/rot/tri/blur 全部 `bad=0`，setup 截图黑底/重影消失。部署镜像 md5 `defa8faafc9782fb18dd13710b4a67bd`（见 shared-code-changes.md）。
    - 最终上屏帧率限制：保留/修正 server 侧限帧并在 displayd 增加按 EDID/DCP 实际 timing 计算的最终呈现节拍闸门（`fbdisplayd_set_frame_period_us`，5120x2160@60 -> 16667us）：xserverd 改为绝对微秒 deadline 步进且过载不补发突发，displayd 在 `do_flush` 中把物理 scanout push 节拍限制在面板刷新周期内；app 自身刷新率不受限，仅最终上屏受限。
    - 2D GPU 收敛（保留）：新增离线编译 Apple9 2D kernels（`agx_shaders_gen.h` / `agx_fs_shaders_gen.h`：`blur`、`rotate`、`triangle`、`scale_alpha`，IDs 37..40），BSP 全部接通；2D 像素测试全部通过。仍回落 CPU 的 2D 路径：`graph_blt_fit` / mask blit、horizontal gradation、非 shm/dma canvas、小尺寸/部分 clip 拒绝、非 identity bilinear `scale_tof`、AA outline triangle。
    - 3D CPU 回落清单：GPU 已覆盖 fixed geometry color/lit/tex/texcol/inst/instlit、fused color/texcol 与 19 个全屏 compute kernel；仍回落 CPU 的有：未命中 `m4pglc` 精确源码/哈希的 GLSL（如 cubemap mesh samplerCube、sphere `l` Phong 模式）、未编译固定管线 primitive（`PGL_G3D_FIXED_FUNCTION=0`：SOLID/GOURAUD/TEX_MOD 无 compiled program、points/lines）、非 RGBA8/非三角形分发，以及 OpenCL（`bsp_cl.c` stub，libOpenCL 走 CPU）。
    - `m4avtest pcm` 曾返回 `hw 48000Hz 16bit rc=-11`，后续排查音频流启动路径/时钟。
- [~] P1-7 PCIe/IOMMU/DART 公共发现审计：WiFi/BT 已共享 DART page table（SysV SHM，低/高 IOVA 分配），tg3 独立 DART；Ethernet PCI bus 已改为 DT `bus-range` 动态下发，避免盲扫 ECAM 导致 WiFi/BT 失联。
  - 剩余：WiFi/BT BAR/桥窗口固定值（0x8200_0000 窗口、0x8100_0000 等）与 FLR 资源仍需由 DT/硬件能力推导；高风险网络项放最后。

## P2：连接参数自动识别专项

- [~] P2-1 Bluetooth：已移除 `bsp_bt.c` 硬编码 `_bt_mac`，改由 DT/platform_data 下发并修复平台数据首字节误判；`.5f72` 总线/transport/calibration/PTB/BDADDR 写入已验证。
  - 证据：真机日志 `m4bt: platform bt_mac d0:11:e5:83:dd:c1` / `write bdaddr ... st=0`；`/dev/bt0 state` -> `powered=1 ready=1 le_supported=1`；`scan 8` 发现 4 台 BLE 设备（L3350/s20pro/hoto.timer/显示器），设备列表/class/rssi 自动解析正常。
  - 剩余：Magic Mouse 现场配对/连接（当前扫描未发现 Magic Mouse，需鼠标进入配对模式）；配对后 HID 输入验证。
- [~] P2-2 Display：动态 timing + 动态分配/映射 framebuffer 已在 Type-C DP 5120x2160@60 验证（见 P1-4）；HDMI 主路径因无 HDMI 线/显示器未现场验证。
- [~] P2-3 Ethernet（最后）：已改为从 DT `bus-range` 动态定位 Ethernet PCI bus；MDIO 扫描 0..31 发现 PHY 并按有效 BMSR 选择（实测 addr=1 id=0362:5e40 bmsr=7949）；BMSR/ESTATUS 动态生成 advertise `05e1/0300`；保留 loopback 验证。
  - 证据：`ETH loopback rc=0 PASS normal ... got=1514/ok api_frames=4/4`；测试后 WiFi/SSH/watchdog 仍正常。
  - 剩余：当前无网线（Linux `eth0 carrier empty`），链路建立/DHCP/ping/TCP 需现场接网线后验收；桌面自动加载 `net` 放最后。
- [ ] P2-4 WiFi（最后）：固件/board-type/射频参数从硬件/DT 读取，避免写死当前连接；保留凭据由 `/etc/wlan/network.json` 注入。
- [!] P2-5 USB-C/PD/HDMI 物理口验证：当前仅 Back-right Type-C 接 USB-C hub + DP 显示器（PD `plug=1 flip=1 dp=1 pin=2 hpd=1`）；其余 Type-C/HDMI/Ethernet 物理设备/线缆未接入，无法完成现场验收。
  - 已有自动探测状态：4 xHCI/8 root ports，PD Back-middle/left/right 均自动扫描；`/tmp/usb_state` 曾记录 `present=1111 display_atc=0001`。

## P3：速度与延迟优化

- [~] P3-1 归档基线：显示帧率/模式切换时间、USB/xHCI 枚举时间、蓝牙连接/HID 延迟、NVMe/GPU/音频基准。
  - 已记录：BT scan 8s 发现 4 BLE 设备；USB 4 控制器/8 root ports、depth=3 鼠标枚举；Ethernet loopback PASS；displayd 5120x2160@60 动态模式；NVMe/audio/AOP/SMP 自测通过。具体耗时/吞吐数值基线待补。
- [~] P3-2 根据基线逐项优化（中断/轮询间隔、DMA 缓存属性、队列深度、display mode set 重试、BT 扫描/连接延迟）并留证。
  - GPU 已完成：2D SRC/DST/TMP alias-VA 缓存 + compute launch literal 修补，消除 UAT remap CPU；AGX 完成等待改为 8192Hz tick 下 `SYS_USLEEP(1)` 停靠（g2dd CPU 6%）；opaque/alpha scaled blit、rotate/rotate_phy、fill_triangle、gaussian blur 全部 GPU 化并通过像素校验；最终上屏由 xserverd 精确微秒限帧 + displayd 按 EDID timing 的 scanout 节拍闸门限制，app cube 保持不限帧（163-184 GPU 1280x960）。后续优先：减少 5K 合成请求数（当前约 4 blit+1 alpha+1 phy/帧）、补齐剩余 3D GLSL/OpenCL 路径。
  - 已完成 USB 侧优化：hub 深度扩展 + 端口指数退避 + 可移动 MSC 快速就绪探测（见 P1-5），`usbhostd` CPU 33%→0%，避免空读卡器热插拔风暴影响输入/存储延迟。
  - 待做：display mode set 时间、BT 扫描/连接延迟、NVMe/GPU/音频基准与逐项优化。
- [ ] P3-3 网络优化（最后执行）：Ethernet/WiFi 吞吐延迟、队列/ring/中断合并、link generation/gratuitous ARP，所有改动先看门狗守卫。

## P4：整机验收与收口

- [ ] P4-1 冷启动自动加载全部驱动；`/bin/ps` 与 `/dev/*` 节点逐项核对。
- [ ] P4-2 自动识别结果与 Linux/硬件实际能力对拍（EDID/timing、PHY 速率/双工、BDADDR、PCI/DART、设备树 MAC）。
- [ ] P4-3 性能/延迟无回归；文档与 md5 产物更新；清理临时调试逻辑与写死参数。
- [ ] P4-4 高风险操作均经过 WD1 守卫；确认异常时能自动回 Linux，并保留物理恢复步骤。

## 当前进度

- 2026-12-27：上游 `origin/main` 已合并（`d487491c`）。
- 2026-12-27：完成非网络去写死改造（BT platform MAC、framebuffer size、Ethernet DT PCI bus、动态 MDIO PHY/ability、displayd 动态 timing/framebuffer），已部署真机验证 BT/Display/Eth loopback/WiFi 共存；清理临时调试工具与日志。
- 2026-12-27：完成 USB 多级 hub 与 MSC 重试优化（见 P1-5/P3-2）并部署真机验证。
- 2026-12-27：完成 GPU 全链路优化与 g2dd CPU 根因收敛（UAT alias + launch literal 修补、8192Hz tick/SYS_USLEEP(1) 等待、displayd EDID timing 最终上屏节拍 + xserverd 精确微秒限帧、移除 app `fps:60` 限制；cube 实测 163-184 GPU 1280x960，g2dd CPU ~6%，`m4avtest g2dscale/g2dsa/g2drot/g2dtri/g2dblur` 全部通过）；最终镜像 `INITRAMFS.IMG` md5 `47cf9202f94928c70581146ee508bbca`，QEMU_TEST_PASS、BT/Display/Eth loopback/WiFi 保持正常。
- 观测记录：WD1 硬件兜底可自动从 EwokOS 断网/挂起恢复到 Linux，实测约 4 分钟量级（疑似 `WDT_REF_HZ` 标称 24MHz 与实际分频不一致）；后续在 P3/P4 校准守护窗口并保留远程 watcher 路径。
- 现场阻塞（2026-12-27 Linux 只读复核）：板载 `eth0` down/无 carrier；USB hub 下 RTL8153 `0bda:8153` 在 Linux 加载 `r8152` 后出现 `eth1` 但同样 down/无 carrier（无网线）；Linux 无 `/sys/class/bluetooth` HCI；`lsusb` 仍只有单一路径 USB-C hub 链（Apple/VIA/Realtek/读卡器/Rapoo 鼠标），其余 4 个 Type-C 口与 HDMI 无设备。Magic Mouse 未处于配对模式，EwokOS 扫描仅见 4 台 BLE 周边。上述物理接入后才能完成 P2-5/P4 最终验收；另外 USB LAN `0bda:8153` 当前在 EwokOS 无 RTL8153 驱动（Linux 也需先接网线确认链路）。
