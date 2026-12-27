# 公共/架构层改动清单（Apple M4 移植）

原则：硬件/平台相关代码尽量放在 `hardwares/apple/m4/`。以下改动位于共享的
`kernel/platform/aarch64/` 架构层或 `system/basic/` 公共系统层，单独列出原因，
提交前需要用户批准。

## 1. FIQ 向量转发（arch timer 需要）

文件：
- `kernel/platform/aarch64/arch/common/src/interrupt.S`
- `kernel/platform/aarch64/arch/common/src/irq.c`

改动：
- 四个异常组里的 FIQ 向量由 `b _undef_exception_entry` 改为 `b fiq_entry`；
- 新增 `fiq_entry`：`SAVE_IRQ_CONTEXT` -> `bl arch_fiq_handler` -> `RESTORE_IRQ_CONTEXT` -> `eret`；
- `irq.c` 增加 `__attribute__((weak)) void arch_fiq_handler(context_t*)` 默认实现
  （打印 `kernel: unexpected FIQ` 并 `wfi` 停住）。

原因：
- Apple AIC 把 arch timer 作为每核 FIQ 源（不是 GIC 那样的普通 IRQ）。此前共享
  向量表把 FIQ 直接送进 `_undef_exception_entry`，定时器一到期内核就会停机/崩溃；
- 用弱默认实现保证其余平台（8gen3/orin/raspi5/virt）不需要改 BSP 即可继续链接，
  且行为与原来（未定义异常停机）一致但输出更明确；
- Apple BSP 在 `hardwares/apple/m4/kernel/bsp/irq.c` 提供强符号 `arch_fiq_handler`，
  将 timer FIQ 通过统一 `irq_handler()` 派发为 `IRQ_TIMER0`，复用调度/计时逻辑。

影响评估：
- 非 Apple 平台只有真的收到 FIQ 时才走新路径，此前这些平台 FIQ 本来也未实现；
- 未改动 `sync_entry`/`irq_entry`/`serror_swallow`。

## 2. TCR.IPS 按 PARange 动态设置

文件：`kernel/platform/aarch64/arch/v8/boot.S`

改动：
- `TCREL1VAL` 不再硬编码 `IPS=2`（40 位物理地址）；`load_boot_pgt` 读取
  `ID_AA64MMFR0_EL1.PARange`（字段 [3:0]），截断到 48 位（编码 5，避免 52 位需
  DS=1），左移 32 位写入 `TCR_EL1.IPS`。

原因：
- Apple M4 的 DRAM 从 `0x10001384000`（1TiB+）开始，超过 40 位物理地址上限。
  原硬编码 IPS=2 在真机上会导致启用 MMU 后取指/访存产生 translation fault；
  QEMU 1GB RAM 在 0x40000000 上无法暴露该问题。
- 对所有平台都是正确性修正：硬件实际支持多宽就配多宽，8gen3/QEMU 仍取原值。

## 4. 公共 sdfsd 支持 4Kn NVMe 命名空间

文件：`system/basic/sys/rootfs/sdfsd.c`

原因：
- 真机 GPT 取证（`identity-gpt-validation.json`）确认 M4 内置 NVMe 命名空间
  `sector_size=4096`，GPT 的 `efi_first_lba_4k`/`backup_lba` 均为 4K LBA；
- 原共享 NVMe rootfs 路径的 `nvme_read_sector64()` 固定按 512 字节扇区调用
  `bsp_nvme_read(lba, buf, 1)`，在 4Kn 设备上会读 4096 字节写进 512 字节栈缓冲，
  且 GPT/分区起始位置按 512 单位解析，ext3 superblock 也固定读 `start_lba+2`；
  `nvme_ext_*_blocks()` 还要求 `fs_block % lba_size == 0`，导致 4K 盘上
  `ext3_probe` 的 1024 字节探测块直接失败。这会让 M4 的 NVMe rootfs 路线
  无法工作并可能破坏栈。

改动：
- 新增按字节寻址的 `nvme_read_range()`/`nvme_write_range()`（按 `lba_size`
  对齐走直接多 LBA，非对齐做 4K 读改写 bounce）；
- `nvme_ext_read/write_blocks()` 改为按字节区间读写，兼容 512/4K LBA 与
  1024/2048/4096 字节 ext3 块；
- GPT 表按设备 LBA 解析（`entry_lba * lba_size`、分区起止保持设备 LBA 单位）；
  MBR 仍按 512 字节单位解析后换算为设备 LBA；ext3 superblock 探测按
  `start_lba * lba_size + 1024` 读取，512 字节 LBA 下行为与原来一致。

影响评估：
- 512 字节 LBA 平台路径保持等价（换算系数为 1，对齐读写走同一 `bsp_nvme_read/write`）；
- 仅扩展了对 4Kn NVMe 与任意 ext3 块尺寸的支持；不改变其他存储后端；
- 待用户审批后再提交。

## 3. 计划中的后续架构层改动（尚未实施）

- SMP 阶段：Apple 的 MPIDR 为 E 核 0..5、P 核 0x10100..0x10103（含 Aff1/Aff2），
  共享 `v8/system.S` 的 `__core_id` 仅合并 Aff0|Aff1，无法直接映射到 0..9；届时应
  仿照 Orin 增加弱钩子（如 `arch_core_id()`）并在 Apple BSP 实现，同时处理 boot
  core 不一定是逻辑 core 0 的问题（UP 阶段用 `SMP=no` 绕过）。

## FIQ 向量前导 `DEBUG` 破坏 x28/x29 修复

文件：
- `kernel/platform/aarch64/arch/common/src/interrupt.S`

问题：
- 向量表各入口在 SAVE_IRQ_CONTEXT 之前执行 `DEBUG #<code>`，该宏使用
  x28/x29 作为临时寄存器写 `_exc_debug_mark`。EL0_64 FIQ（`#0x3A`）与
  EL1h FIQ（`#0x36`）路径在每次定时器 FIQ 时都会先覆盖被中断上下文的
  x28/x29，随后才保存上下文；Apple M4 上用户态 `ext3_read_inner` 以
  w28 保存 `nruns`，被定时器 FIQ 清零前的 `nruns` 变垃圾值，最终在
  `use_sg==0` 时误入 `ext3->read_runs_phys(NULL)` 调用，PC=0 稳定崩溃
  （即此前 displayd/init 阶段"加载 /sbin/core 时 x28 被破坏"的真正根因）。

修复：
- 将向量表里的 `DEBUG #...` 全部注释/禁用，保证进入任何异常时在保存
  上下文前不写任何通用寄存器；`_exc_debug_mark` 数据仍供 SError 处理使用。

影响评估：
- 仅移除诊断标记写入；同步/IRQ/FIQ/SError 的正常处理与上下文布局不变，
  且修复了所有在真实硬件/其他平台以 EL0 FIQ 或 EL1h FIQ 抢占时可能
  破坏 x28/x29 的隐患。

## 5. usbhostd 读取 SuperSpeed Hub 描述符改为 12 字节（待审批，真机已验证）

文件：
- `system/gui/drivers/usbhostd/usbhostd.c`（`usb_enumerate_hub`）

原因：
- Apple USB3 Gen2 Hub（05ac:800c）在 SuperSpeed 下必须使用 USB3 hub
  descriptor 类型 `0x2A`（`USB_DESC_SS_HUB`），且 descriptor 长度为 12 字节；
  原代码只请求 `0x29`/9 字节，真机上 `GET_DESCRIPTOR(HUB)` 返回失败，
  报 `hub dev=1 get_hub_desc_failed` 后反复重枚举。
- 共享 `usbhostd` 的 `usb_dev_t` 增加 `speed` 字段，按 `speed >=
  BSP_USB_SPEED_SUPER` 选择 `0x2A`/`0x29`，并请求 12 字节、以 `>=9` 判定
  成功（兼容 USB2 hub 返回 9 字节短包）；`bNbrPorts`/`wHubCharacteristics`/
  `bPwrOn2PwrGood` 偏移不变。
- M4 本地 `bsp_usb.c` 的 `configure_hub` 同步按 xHCI speed 选择 `0x2A`/`0x29`
  并请求 12 字节。
- 真机验证（2026-12-22）：`05ac:800c` 成功读取 hub descriptor 并打印
  `hub dev=1 ports=2 depth=0`，`root port=2 enumerate_ok`；USB2 Hub 仍正常。
- 同时补充 SuperSpeed Hub 下游端口速度解码：父 Hub 为 SS/SS+ 时按
  `wPortStatus & 0x3800`（10Gbps=`0x2000`）选择 `BSP_USB_SPEED_SUPER` 或
  `BSP_USB_SPEED_SUPER_PLUS`，不再误用 USB2 low/high-speed 位（`usb_defs.h`
  新增 `USB_SS_HUB_PS_SPEED_MASK/10GBPS`）。USB2 路径不变，下游 SS 设备待
  外设接入验证。

## 6. init rescue shell 对 bgrun 使用同步等待（待审批）

文件：
- `system/basic/sys/init/init.c`（`rescue_shell`）

原因：
- rescue shell 用 `run_before_vfs("/bin/bgrun /bin/session ...")` 启动 `session`，
  而 `run_before_vfs()` 要求 `ipc_wait_ready()` 收到子进程 ready 才视为成功；
  `bgrun` 把 `/bin/session` detach 后立即退出，从未保证 init 能在进程退出前
  ping 到 ready，因此每次启动都会误报
  `init: /bin/bgrun /bin/session -r -t /dev/tty0 [failed]!`，但 session 已启动
  （`ttyd: first console write pid=42 size=162` 可证）。
- 将 bgrun 这一行改为 `run_before_vfs_sync()`，等 bgrun 完成 detach 并退出后
  继续；不再把正常的 helper 退出误判为失败。QEMU 日志可验证该错误行消失且
  `/dev/tty0` login 提示仍出现。`bgrun.c` 本身不改。
- 真机验证（2026-12-22）：`init: starting rescue shell` 后不再出现
  `[failed]!`，`ttyd: first console write pid=42 size=162` 正常。

## 7. GPU 性能相关共享层改动建议（尚未实施，待审批）

以下问题在真机 GPU 性能测量中确认，均位于共享 `projects/opengl/libs/gles` 或
`system/gui`，当前实现未改动这些文件：

- **首帧 clear 色丢失（portablegl）**：应用在首次 GPU draw 之前调用
  `glClearColor/glClear` 时，`pgl_g3d_init()` 在首次 bringup 中把
  `_clear_rgba` 重置为不透明黑色并设置 `_first_frame=1`，导致首帧背景色与
  glClearColor 不一致（后续帧正常）。建议在 `pgl_g3d_init()` 保留
  `pgl_ClearColor` 已写入的上下文状态，或让 `pglGpuBegin()` 不覆盖既有 clear 色。
- **每帧 CPU 清深度（portablegl）**：`pgl_Clear()` 在 GPU 接管 back buffer 后
  仍对 depth/stencil buffer 做全量 `clear_depth_span`；3D 应用每帧 `glClear`
  受此影响。建议 GPU 路径下把深度清屏完全委托给 `first_frame`/`clear2`，
  仅在 CPU fallback 帧清理。
- **每帧客户端顶点 staging（portablegl）**：`pgl_g3d_draw_mesh_compiled()` 每次
  draw 都把完整顶点流 memcpy 到 NOCACHE shm，18816 顶点约占 0.6 ms/帧；建议对
  VBO 未变且 mesh slot 稳定的场景缓存 staging 或直接从 VBO shm 绑定。
- **固定 work 延迟（已部分在 M4 驱动内缓解）**：单个 compute Work 的固件完成等待约
  0.34 ms；M4 驱动已把 clear2 + xform + raster 融合为单个 CDM 流的多个直接 launch
  （compute-only barrier 串联），单次小图元派发从 ~0.95 ms 降到 ~0.40 ms，16k 顶点
  网格帧从 ~1.7 ms 降到 ~1.0 ms。进一步大幅降低延迟需要共享层减少客户端 NOCACHE
  staging（见上条）或 2D 批量提交协议。

## 8. WiFi + SSH/NFS 基线与 GPU 优化改动（待审批）

### 8.1 公共 libc：移除 AArch64 NEON memcpy（修复 M4 WiFi 崩溃）

文件：
- `system/basic/libc/libgloss/compat.c`（`memcpy`）

原因：
- 工作区已有 AArch64 NEON `ld1/st1` 64 字节 `memcpy` 路径（同文件另有未提交的
  x86/mmap 优化，本次未动）。M4 内核异常入口未保存完整 SIMD 上下文，且
  `st1` 写入 BCM4388 BAR2 Device/TCM 内存会在固件启动后 external abort：
  `wland` 在 `m4wlancpu core released` 后读取 TCM sentinel 触发
  `fault=0xb804dfffc`。对比正常镜像 `wland` 符号仅 `memcpy` 长度不同
  （328 vs 396 字节）。
- 本次只移除 AArch64 NEON 块，保留原有 GPR word 拷贝路径；x86 改动保持不变。
- 真机验证：wland 正常完成 firmware boot、关联 home、DHCP 192.168.5.204，
  SSH/NFS 可用。

### 8.2 公共示例：cube 支持远程 FPS 文件与 GPU 提交优化

文件：
- `projects/3dapps/opengl/cube/cube.cpp`

原因：
- 桌面 ImGui 叠加层只画在屏幕上，SSH 无法读取；增加 `fpsfile:<path>` 参数，
  每秒写 `<fps> <GPU|CPU> <W>x<H>`（与 teapot/ocean 的 fps 文件约定一致），
  正常桌面启动不带参数时行为不变。
- 背面剔除在应用侧完成：用与光栅 kernel 相同的屏幕空间缠绕测试（CCW 正面、
  y-down 屏坐标下 `area > 0`）跳过背向三角形，再把可见三角形压紧进单个
  `glDrawArrays`。M4 的 `bsp_g3d` 细分与派发因此只处理可见的 6 个三角形，
  不再为随后会被光栅丢弃的另一半付费；结果与开启 `GL_CULL_FACE` 的像素输出
  一致。
- 增加 `nohud` 诊断参数（同 teapot/ocean），并让 `x_run` 的渲染回调每次连续
  渲染 4 帧：M4 上 `x_get_event` 的 xserverd IPC 往返约 0.3–0.9 ms/次，摊销后
  HUD 模式 idle 从约 0.95 ms/帧降到约 0.71 ms/帧，输入延迟仍小于一个刷新周期。
- 真机实测（640×480，direct present，隔离运行且关闭 PGL/EGL 采样）：
  带 HUD 默认路径 187 → 240–256 FPS（多秒取样均值约 242，+30–37%），无 HUD
  300–354 FPS（均值约 318）。剩余瓶颈是每帧两次固定 GPU 派发等待（cube 与
  HUD 各一次）及细分/派发分项。

### 8.3 M4 平台内改动（非公共层）

- `system/libs/bsp/src/bsp_g3d.c`（2026-12-24 真机部署验证）：自适应细分的
  输出缓冲改用 `dma_alloc_cached` 并在派发前按实际顶点范围执行
  `sys_cache_op(CLEAN)`；细分输入读取的客户端 pos/col 物理缓冲改为按
  `(pbase, msize)` 缓存固定角色 VA 映射，不再每帧 map/unmap。cube 抓帧回读
  验证像素正确（背景色与可见面颜色符合预期）；干净窗口帧率与改动前持平
  （差异在噪声内），保留为后续 g2dd/内核侧优化的基础。
- `efi/Makefile`（2026-12-24 真机部署验证）：`PROFILE=desktop` 的
  initramfs 默认创建 `/home/root/pgl_direct`，使 EGL direct present 在每次
  启动默认生效（此前重启后该文件丢失，所有应用退回 ws_g 二次拷贝呈现）。
  实测 shadertoy effect 0 关闭时 568–612 FPS，开启后 847–868 FPS；新镜像
  one-shot 启动后该文件自动存在，桌面 cube 默认 240 FPS（上一镜像无该标志
  启动为 230 FPS）。
- `system/libs/agx/src/agx_boot.c`（2026-12-24 真机部署验证）：每次派发
  缓存的固定固件命令页 CPU 别名（work/microseq/notifier/priv/stamp/ptrs/
  ring/aux/outer ring），消除逐字段 `agx_translate` 软件页表遍历；把十几个
  逐字段 `dsb sy` 合并为发布 ring 前与敲门铃前两次屏障；完成戳轮询从
  100 µs 细化到 10 µs 并保持前 10 ms 精细窗口、之后沿用 tick 睡眠与超时
  （期间曾因精细窗口仅 1 ms 导致 ~1.2 ms 的 cube 派发退化到 tick 睡眠而回退，
  扩回 10 ms 后修复）。真机实测：shadertoy effect 0 1521–1562 → 1849–1862
  FPS；bricks 856–870 → 886–902 FPS；cube 带 HUD 236–267、无 HUD 316–366
  FPS；11 个 shadertoy effect 的 `check` 校验和均有效非零。
- `system/libs/bsp/src/bsp_g3d.c`：低面数大面积三角形自适应细分。M4 预编译
  raster kernel 为“一个 GPU lane 负责一个三角形并串行扫描屏幕包围盒”，
  cube（12 个大三角形）单帧 g2dd IPC/GPU 约 64 ms。对
  `XFORM_COLOR` 且三角形数 <256 的绘制，按 uMVP 投影包围盒在 CPU 侧做
  重心网格细分（目标子三角形最大边 16 px，输出上限 65536 顶点），再走原
  xform/raster kernel 并行光栅；多面体 teapot 等不进入此路径。
  真机实测 cube：18 FPS → 约 150–163 FPS（无 HUD 约 185 FPS），teapot 约
  219 FPS 无回归。仅改 M4 后端，未改公共 GLES/portablegl。
- `system/drivers/wlan/main.c`：硬件 bring-up 移到 `device_run` 之前，避免
  ipcserv 提前并行启动后续 daemon 造成资源竞争。
- `system/drivers/powerd/powerd.c`：增加 `/tmp/wd_ping` 远程刷新 token，每个
  token 消费一次 WD1 keepalive；本地停止刷新后由 loader 77s WD1 守卫自动复位。
- `system/bin/wdping.c`、`system/bin/Makefile`：本地 SSH 调用写入
  `/tmp/wd_ping`。
- `system/etc/basic/init.ramfs.rd`、`m4-nfs.rd`、`system/etc/xwin/init.rd`、
  `system/etc/xwin/x/xinit.rd`：桌面 + WiFi + sessiond/sshd + NFS 客户端（延迟
  20s 在后台挂载避免早于 DHCP）+ cube fpsfile 的测试基线 profile。
- `efi/Makefile`：基线打包 sshd/sftp-server/SSH host key/nfsfsd/wdping、诊断
  工具与 `m4-nfs.rd`。

## 9. 全屏 GPU 计算内核与 3D 应用 GPU 收敛（待审批）

### 9.1 背景与目标

本轮目标是把原先在 M4 上只能落到 portablegl CPU 解释器/CPU JIT 的
fullscreen shader 3D 应用改到 Apple9 GPU 上执行，并保证 3D 应用默认路径
落到 GPU。M4 后端采用离线预编译方式（不移植 mesa/LLVM 片上编译器）：
在开发机 mesabuild 容器内用 glslangValidator -> SPIR-V -> Gravity
`a9glsl`（`agx_compile_apple9_tiny`）生成 Apple9 compute `.main/.launch`，
由 `hardwares/apple/m4/system/libs/agx/src/agx_fs_shaders_gen.h` 与
`m4pglc/m4_fs_kernels_gen.h` 嵌入 libagx/m4pglc。

M4 平台内改动（非公共层）：
- `system/libs/agx/src/agx_boot.c`、`include/agx/agx.h`：
  code VA 区扩到 1MB；接入 19 个全屏内核（bricks/colorglass/grass/macgl/
  ocean/pixar/rainwin/shadertoy_0..10/tuner）；支持按 job 覆盖 local size
  （用于定标，最终按 kernel 固化）；支持 AGX_SHADER_TOTAL 描述表查找。
- `system/libs/m4pglc/m4_pglc.c`：按 fragment shader 源码 FNV-1a 64bit 哈希
  匹配预编译全屏 compute 内核，导出统一 UBO 布局（固定前缀：dword 0
  为 fb stride；dword 4..19 为 4 个 ivec4 纹理 w/h/stride_bytes/filter），
  支持 geom_kind==0 的 program blob 序列化；`pglc_tex_sampler_cube_supported`
  改为 true，使 cubemap 纹理可经 ctex 6-face raster 布局上传。
- `system/libs/bsp/src/bsp_g3d.c`：新增全屏 compute 路径
  `bsp_g3d_draw_fs`：绑定 fb/纹理 SSBO/UBO 资源槽，写入纹理元数据前缀，
  按 blob local 派发；程序表接受 geom_kind==0。
- `hardwares/apple/m4/include/m4_pgl.h`：定义全屏 shader id 基址/数量与
  UBO 纹理元数据前缀约定（blob 结构不变，复用 raster_shader 字段存 tex_mask，
  保持与既有磁盘缓存几何 blob 兼容）。
- `system/make.inc`：移除临时 `PGL_SHADER_JIT=yes`（GPU 路径已覆盖全屏，
  不再启用 CPU NEON shader JIT）。
- `system/etc/xwin/init.rd`：`sleep 86400` 在 32-bit 微秒延时下溢出，会
  在约 505s 后退出 init 进入 rescue shell；改为 24 条 `sleep 3600`。
- `efi/Makefile`：按运行时 `/data/media/textures` 约定打包 shadertoy/cubemap
  资源纹理（约 4.5MB）。
- 离线 shader 类型转换约定（平台工具链，非公共层）：原生 GLSL ES 1.00
  fragment 中的 uniform 转为 std140 UBO（固定前缀 + 原 uniform 顺序），
  texture2D/Cube/texture() 转为 raw SSBO 采样 helper（RGBA8/ARGB 兼容
  portablegl `Color` 字节序，支持 REPEAT/CLAMP 与 NEAREST/LINEAR，cubemap
  6-face 对齐；gl_FragCoord/gl_FragColor 映射到 compute 全局变量，y 翻转
  与 portablegl 一致），输出打包为 fb 的 0xAARRGGBB floor(p*255+0.5)。
  纹理来自 `gpu_ctex_slot` 的便携式 raster 6-face/2D 布局，不依赖 TMU。

### 9.2 公共代码改动（提交前需批准）

1. `projects/3dapps/opengl/{colorglass,grass,macgl,ocean,pixar,rainwin,tuner}/Makefile`
   与 `projects/opengl/libs/demos/Makefile`：
   - 在 `GPU_HWS` 白名单加入 `m4`，使 `-DPGL_G3D` 与
     `pglc_compile_set_cs_local_size` 符号在 M4 上一致启用。原因：M4 现在
     提供 GPU backend，但 app 侧 Makefile 的 HW 过滤未包含 m4，导致 GPU
     分支被编译掉或链接失败。
2. `projects/opengl/libs/glcommon/src/gltools.c`：
   - `load_texture2D` / `load_texture_cubemap` 先 `file_open_read` 整文件再
     `stbi_load_from_memory`，避免 NFS 上 stb_image 逐小块 fread 卡顿
     （pixar/colorglass 的 JPEG 资源）。仅改善加载路径，像素结果不变。
3. `projects/3dapps/opengl/cube/cube.cpp`（已在 §8.2 记录，随本轮一并待批）：
   - 增加可选 `fpsfile:<path>` 参数，写 `<fps> <GPU|CPU> <W>x<H>`，便于
     SSH 远程测量；默认桌面启动行为不变。
4. `projects/opengl/libs/demos/grass.cpp`：
   - 让 grass demo 默认走 GPU 固定 gouraud-color 内核：顶点改为 8 float
     交错 pos4+aColor4(0,1,0,1)，VS/FS 改为 `vColor=aColor; gl_Position=
     uMVP*aPosition;` / `gl_FragColor=vColor;`，绑定 aPosition/aColor 到
     loc 0/1。原 shader 只启用 loc0 且用 uColor 常量，被 GPU 路由判为
     CPU-only；改后像素视觉等价（全部绿色草叶），完整 49k 顶点在 GPU。
5. `projects/opengl/libs/demos/balls.c`：
   - 原 `glDrawElements` 无纹理路径在共享引擎中只能 CPU 解释；且
     `uNormalMat` 为 mat3、光照 uniform 名不匹配 M4 固定 lit-gouraud 内核
     的 mat4/uLightEye/uShade 合约。改为非索引 `glDrawArrays` 展开，VS 改为
     uNormalMat(mat4)+uLightEye/uShade/uMaterial 的标准 lit-gouraud 形式，
     CPU/GPU 使用同一公式；球体物理与几何不变。
6. 说明：先前为排查全屏应用临时加入的 CPU shader-JIT 相关公共改动
   （gles/neoncompiler/shaderjit 的 cube sampler 与 PGL_G3D+PGL_SHADER_JIT
   构建分支）已回退，M4 不再依赖 CPU shader JIT；`compat.c` NEON memcpy
   修复见 §8.1。

### 9.3 已知限制

- `projects/opengl/libs/demos/cubemap` 仍走 portablegl CPU 解释器：其 mesh
  samplerCube VS/FS 需要任意顶点/片元着色器光栅化，M4 当前只有固定几何
  内核与 fullscreen compute 两条路径；其他 GPU 平台的 mesh cube 路径同样
  为 CPU（原注释明确）。默认 `sphere` demo 为 gouraud GPU，`l` 切换的
  Phong 逐像素模式仍为 CPU 解释器。
- M4 上 `pglc_compile_set_cs_local_size()` 目前为 no-op：全屏内核的
  workgroup 形状已按应用固化在离线编译产物中（ocean/grass/pixar/bricks/
  macgl/shadertoy 8x8；rainwin 16x8；colorglass/tuner 8x16）。应用 argv
  的 `WxH` A/B 旋钮在 M4 上暂不改变 local size。

## 10. 全屏 GPU 应用与示例移除每帧固定休眠（待审批）

文件：
- `projects/3dapps/opengl/{colorglass,rainwin,pixar,macgl,tuner,bricks}/*.cpp`
- `projects/opengl/libs/demos/{shadertoy.cpp,sphere.cpp,balls.c}`
- `projects/opengl/libs/glcommon/src/hud.c`

原因：
- 这些应用的 `x.on_loop` 渲染回调在每帧末尾调用 `usleep(1000)`；EwokOS 的
  延时按 tick 量化，实际会白白停掉约 1–2 ms/帧，在 GPU 路径提速后占比很高。
  移除渲染回调末尾的固定休眠，保持单帧渲染逻辑和画面不变。

真机实测（隔离运行、关闭 PGL/EGL 采样；`balls` 用 PGL_PROFILE 的
5 s 窗口）：
- colorglass：120–121 → 149–166 FPS（1280×720）
- rainwin：104–105 → 156–191 FPS（1280×720）
- pixar：93–98 → 141–144 FPS（1280×720）
- macgl：210–234 → 357–404 FPS（1280×720）
- tuner：94.8–99 → 123–145 FPS（1280×720）
- bricks：394–404 → 856–870 FPS（608×400）
- shadertoy（effect 0）：407–416 → 846–945 FPS（640×480）；把
  `glcommon/src/hud.c` 的片元着色器从两条语句（局部 vec4 再乘 uColor）改为
  单语句 `gl_FragColor = vColor * texture2D(uAtlas, vUV);`、颜色由 VS
  `vColor = uColor` 传入后，命中引擎 native `match_texblit` fast-path，
  shadertoy effect 0 进一步到 **1521–1562 FPS**（无 HUD 约 1827–1868 FPS）；
  像素语义不变。
- sphere：80–94 → 93–108 FPS
- balls：PGL_PROFILE 176.8–200.6 → 227.1 FPS
- ocean（循环里是 `sched_yield`）实测中性，未改；grass 的 `usleep(1000)`
  实测中性，已回退未保留改动。

## 11. HUD texcol 光栅 kernel 8x8 → 16x16（待审批）

- 文件：
  - `projects/opengl/libs/gles/pglcompiler/include/geom_raster_cs.h`
    （`geom_raster_texcol_cs_glsl` 的 `local_size` 改 16x16，包围盒扫描步长
    同步从 8 改 16；像素遍历集合与 CAS 混合算法不变）。
  - `hardwares/apple/m4/system/libs/m4pglc/m4_pglc.c`（RASTER_TEXCOL 的
    local 元数据 16x16）。
  - `hardwares/apple/m4/system/libs/agx/src/agx_shaders_gen.h`（索引 13 的
    main 二进制与表项 local 更新；launch 块与原版一致）。
- 原因：texcol 内核每三角形一个 workgroup，原 8x8 只有 64 lane 串行扫包围盒；
  ImGui HUD 的大矩形三角形成像延迟高，各全屏应用 HUD 约 0.7–1.2 ms/帧。
  16x16（256 lane）将每 lane 迭代数降到 1/4，不改变 UI 外观或绘制批次。
- 离线重编校验：用容器的 `glslangValidator -V -R -S comp --auto-map-bindings`
  + Mesa `a9glsl` 重编原版 `geom_raster_texcol_cs_glsl`，得到与旧表项逐字节
  一致的 main/launch；修改版仅 main 中两处循环步长立即数不同。
- 构建陷阱：`system/build_aarch64/m4/include/geom_raster_cs.h` 是 pglcompiler
  安装到 SDK 的副本，主源改动后旧副本可能未刷新，导致 app 侧光栅源码仍为
  8x8、而 g2dd 已是 16x16，启动日志报
  `geom kernel compile failed: m4pglc: unsupported compute shader` 并回退 CPU。
  需同步更新该安装副本后重编 `libGLESv2.a` 与全部 GPU 应用。
- 真机实测（2026-12-24，镜像 e3958c95 验证；随后仅移除 g2dd 中临时
  `/tmp/g3dprof` 采样代码并临时清空仓库 Wi-Fi 配置，功能与内核不变；隔离运行）：
  - teapot（640×480，带 HUD）：约 222 → **294–305 FPS**（多秒 295/294/302/305）。
  - ocean（1280×720）：带 HUD 193–223 → **207–237 FPS**；无 HUD 260–294 FPS；
    HUD 净开销约 1.47 ms → **0.73 ms/帧**。
  - cube（640×480）：桌面带 HUD **246–307 FPS**（GPU 路径）；无 HUD 基线
    316–366 FPS。
  - shadertoy：effect 0 **1865–1887 FPS**；11 个 effect 的 `check` 校验和
    均有效非零，HUD 显示正常。
  - 全部 M4 GPU 应用与 demos 已按新头文件重编并同步到 NFS 与打包暂存树。

## 12. M4 几何派发融合与缓存 staging（2026-12-25，待审批）

### 12.1 全流程剖析（真机，640×480）

- GPU 侧固定成本：单次 compute launch 的固件完成等待约 350–360 µs（全屏
  compute 单 launch 实测 360 µs）；几何两段路径每次 draw 两次 launch
  （xform+raster），bsp_g3d 内总耗时约 1.10 ms/draw，其中 dispatch 等待约
  850 µs（77%），uniform 预置与锁约 110 µs，低面数细分约 120 µs，绑定约
  12 µs，缓存发布约 8 µs。
- 每帧 2 次几何 draw（场景 + HUD），g2d/PGL 提交占整帧约 80%；
  EGL 直写呈现约 0.12–0.14 ms/帧；应用 idle 约 0.3 ms/帧。
- 结论：最大收益来自减少每帧 GPU launch 次数；其次是把客户端 staging 与
  驱动 uniform 从 NOCACHE 写改为可缓存写 + 显式 cache clean。

### 12.2 改动

- 共享框架 `projects/opengl/libs/gles/portablegl/src/pgl_g3d.c`（全平台）：
  - GPU staging shm（pos/col/uv/nrm/instances）在支持 `sys_cache_op(CLEAN)`
    的平台改为可缓存映射，提交前显式 clean；x86 保持原 cacheable+clflush；
    无范围 cache 维护能力的平台自动回退 `SHM_NOCACHE`（运行时探测一次）。
  - `prof_now()` 增加 `/apps/pglprof` 开关，与 pgl_engine 的现有 profile
    旗标一致，便于采集 stage/ipc 分项。
- M4 驱动层 `hardwares/apple/m4/system/libs/bsp/src/bsp_g3d.c`：
  - xform/raster/clear/fused uniform DMA 缓冲改 `dma_alloc_cached`，每次提交
    前 `sys_cache_op(CLEAN)` 发布；新增融合合并 uniform 缓冲。
  - 新增融合内核 `fused_color`（XFORM_COLOR+RASTER）与 `fused_texcol`
    （XFORM_TEXCOL+RASTER_TEXCOL）：单次 16x16 launch 在光栅 lane 内完成
    顶点变换并直接光栅化，省掉 vout 往返与一次 launch；与 clear2 同批提交
    （fused geom_off=0xd0，clear2=0xe0，互不冲突）。
  - `agx_shaders_gen.h` 追加两个离线编译的 Apple9 compute（entry 0xfc0 /
    0x1ec0，main 0x22000 / 0x24000，launch 0x32000 / 0x32200），
    `AGX_SHADER_FUSED_COLOR=35`、`AGX_SHADER_FUSED_TEXCOL=36`。
  - 评估并放弃 fused_lit：虽可提速，但 LIT 内核重算深度与本机两段路径存在
    浮点舍入差异，在茶壶重叠补丁处产生可见 z-fighting 暗斑，未保留。
  - 评估并放弃细分结果缓存：旋转场景每帧顶点颜色变化导致缓存不命中，实测
    中性，未保留。
- 正确性验证：同镜像 `fused_color` 首帧与关闭融合的两段路径逐像素比较
  0 像素差异；`fused_texcol` HUD 抓帧文字/混合正常；shadertoy `check` 11 个
  effect 校验和有效。
- 干净镜像（无诊断代码）真机实测：
  - 桌面 cube（640×480，带 HUD，默认自启）：**434–453 FPS**；
    隔离 cube（应用侧剔除+4 帧批处理）：**423–490 FPS**（本轮融合前同机
    两段路径约 354 FPS；文档旧基线 246–307 FPS）。
  - teapot（640×480，带 HUD）：**321–335 FPS**（旧基线 294–305）。
  - shadertoy effect 0（640×480）：check 实测约 **1666–1698 FPS**。

## 2026-12-26 M4 10-core SMP bring-up (shared changes)

- `kernel/kernel/src/kernel.c` slave bring-up order: AP idle task is installed as
  `_current_proc` and `proc_account_resume_current()` runs **before**
  `timer_set_interval()` unmasks the local FIQ; `actived` is published only
  after timer/IRQ setup (`cpu_core_ready` on M4 no longer unmasks IRQ early).
  Prevents an early timer FIQ from scheduling with a NULL current proc and
  restoring the idle proc's inherited, never-run context.
- `hardwares/apple/m4/kernel/bsp/timer.c`: `timer_init()` only disables CNTV and
  reads the frequency; `timer_set_interval()` writes `CNTV_TVAL` before
  enabling `CNTV_CTL`, with `ISB` after timer/DAIF system-register writes.
- `hardwares/apple/m4/kernel/bsp/start.c` + `arch/v8/boot.S`: add M4
  `arch_el2_boot_init()` zeroing `CNTVOFF_EL2`, and an `ISB` after the EL2
  `HCR_EL2` write before `ERET`.
- `arch/v8/system_arch.c` M4 idle wait: P0 uses `WFI`; secondary cores use
  `WFE` because the arch-timer FIQ stalled WFI on E1; core 0's timer FIQ
  broadcasts `SEV` so APs wake within one tick (shared spinlock WFE already
  depends on this event stream). `arch/common/src/irq.c` M4 `arch_irq_idle()`
  returns without a masked WFI in the FIQ tail; APs park in `halt()`.
- M4 release-slot address table comes from the loader v4 bootinfo (`cpu_count`,
  `cpu_mpidr[]`, `cpu_release[]`); all 10 cores were verified stage 7 active.

## 2026-12-26 NVMe zero-copy client cache sync (shared sdfsd/devcmd)

- `system/basic/sys/rootfs/sdfsd.c`: internal RA window and metadata scatter
  bounce use `dma_alloc_cached()`; add `SYS_CACHE_OP_CLEAN_INVAL` before
  `ext3_read_phys`/`bsp_nvme_read_sg` and `INVAL` after the DMA write so
  cached DMA buffers stay correct on non-coherent platforms. Reject a
  client `buf_phys` read with `EINVAL` when offset/EOF-clamped size is not
  block-aligned (the server has no client VA for the sub-block tail).
- `system/basic/libc/libewoksys/ewoksys/src/devcmd.c`: zero-copy client
  read/write only for 4 KiB-aligned requests, clean+invalidate the caller
  DMA buffer around the device write and clean before a zero-copy write;
  on `EINVAL` from the server retry the same read through the ordinary
  buffered path. Coherent platforms remain functionally unchanged.
- M4 BSP `bsp_nvme.c` implements `read_phys`/`write_phys`/`read_sg` and
  reports `BSP_NVME_CAP_PHYS | BSP_NVME_CAP_SG`; virtual bounce path and
  error/recovery behavior unchanged.


## 2026-12-26 VP9 VideoPlayer + ipcserv displayd readiness budget

- `projects/video/libs/widget++/src/WidgetVideo/WidgetVideo.cc`: recognize
  `AV_CODEC_ID_VP9` in `video_decode_hw_run()` and select `/dev/avd` codec 3;
  keep the packet path raw for VP9 (no Annex-B conversion) and use reorder
  depth 1 for VP9 so decoded frames are presented in decode order. VP9
  superframes (0xC0 marker with FFmpeg-compatible index) are split into their
  component frames before each `/dev/avd` decode RPC. H.264/HEVC hardware
  paths are unchanged.
- `system/basic/bin/ipcserv/ipcserv.c`: raise `IPCSERV_READY_BUDGET_US` from
  8s to 20s. M4 `displayd` performs DCP/DPTX bringup before announcing IPC
  readiness; when 5K Type-C link training takes the 2s `link_config` fallback
  plus retries it can exceed 8s, and ipcserv SIGKILLs it mid-DCP-init, leaving
  no `displayd`/`xserverd`/`xsession` desktop at boot. 20s remains bounded and
  well inside the M4 77s WD1 guard; slower/broken drivers still fail boot
  cleanly with ERR.

## 2026-12-27 GPU 等待/映射与最终上屏节拍（M4 实测）

- `projects/3dapps/opengl/cube/cube.cpp`：移除 app 级 `fps:<N>` 限帧（保留 `fpsfile`/`nohud`），app 自身刷新率保持不限，作为 GPU 测量指标；最终上屏仅由 server/display 路径限制。
- `hardwares/apple/m4/system/libs/agx/src/agx_boot.c`：2D SRC/DST/TMP 槽使用 16 个 alias VA 窗口避免 5K 画布反复软件 UAT remap/TLBI；每次派发修补 compute launch 的 root-word literal（Mesa compute launch 把 root_words 编成 literal，`g_data_cpu` 的资源表对 compute 不生效）；3D 槽保持固定 VA。完成等待去掉 `usleep(10)` 忙等，改为 `syscall(SYS_USLEEP,1)` 停靠 tick；缓存固件事件环 CPU alias，取消每派发 16KB params memset。
- `hardwares/apple/m4/system/etc/basic/kernel/kernel.conf`：`timer_freq` 1024 → 8192Hz（~122us tick），为驱动等待提供低延迟、零忙等唤醒；QEMU regression PASS。
- `system/xwin/drivers/xserverd/xserver_dev.c`+`xserver.h`：放宽/修正帧步进为绝对微秒 deadline，避免 ms 截断漂移与过载补发突发，保持 app `fps_async` 不限帧。
- `system/gui/libs/displayd/src/displayd.c`+`include/displayd/displayd.h`、`hardwares/apple/m4/system/drivers/displayd/displayd.c`：增加按 EDID/DCP timing 推导的最终呈现节拍闸门 `fbdisplayd_set_frame_period_us()`（5120x2160@60 → 16667us），在 `do_flush` 限制物理 scanout push 节拍；app 渲染刷新率不受影响。
- 真机结果：cube `163-184 GPU 1280x960` 不限帧，`g2dd` CPU ~6%（原 54-65%），`m4avtest g2dscale/g2dsa/g2drot/g2dtri/g2dblur` 全部通过，桌面截图正常。
- `hardwares/apple/m4/system/Makefile` + `hardwares/apple/m4/efi/Makefile`：desktop profile 构建全部 `xwin/apps` 并将 `xterm/xapps/xfinder/setup/utils/xcores` 打包进 `/apps`（配合 VideoPlayer），修复 xlauncher GUI 点击因目标可执行文件缺失导致的启动失败；真机逐项启动验证窗口可见。


## 2026-12-27 M4 AGX 2D 不透明 fill/clean 修复（setup 黑底/切页重影）

- 现象：真机桌面 `cube`/`sysmonitor` 正常，`setup` 窗口背景全黑、切换页面残留旧页面文字（重影）；`m4avtest g2dfill` 显示所有不透明 fill/clean 请求 `rc=0` 但目标画布像素完全未变，`fill_alpha` 正常。
- 根因：`hardwares/apple/m4/system/libs/bsp/src/bsp_g2d.c` 中 `bsp_g2d_fill`/`bsp_g2d_clean` 都派发 `AGX_SHADER_FILL`；该 Apple9 kernel 在真机上返回成功但无任何 store（`fill`/`clean` 路径静默失效，`graph_fill_rect` 见 rc=0 不回退 CPU）。`graph_clear`/`graph_set` 也复用同一 clean 路径。对比实验：`agx_shaders_gen.h` 中 152B（NIR 路径生成）与 186B（a9glsl GLSL→SPIR-V 路径生成）两个 `fill` kernel 均复现失效，问题不在单个 kernel blob 版本；`AGX_SHADER_FILL_ALPHA`、`AGX_SHADER_SCALE` 已验证正常。
- 修复（M4 平台内，不改共享层）：
  - `hardwares/apple/m4/system/libs/bsp/src/bsp_g2d.c`：`bsp_g2d_fill`（opaque，alpha=0xff）改走 `AGX_SHADER_FILL_ALPHA`（a=255 时混合公式与 raw overwrite 完全等价）；`bsp_g2d_clean` 改走 `g2d_fill_solid()`：惰性分配 16×16 DMA 纯色源画布 + `AGX_SHADER_SCALE`（pu=pv=0 全采样源像素 0）向目标矩形写入原始 32-bit 像素，保证任意 alpha（含 `graph_clear(g,0)` 的透明清屏）逐位一致。`AGX_SHADER_FILL` 不再被 2D fill/clean 使用（`bsp_g3d_clear` 的 pgl probe 仍引用该 shader，仅检查 rc）。
  - `hardwares/apple/m4/system/bin/m4avtest.c`：`test_graph_fill_sentinel` 增加 `graphclean alpha0` 回归（`graph_clean_g2d(..., 0x00000000)` 逐像素校验透明 raw 写入）。
- 真机验证（5120x2160@60，192.168.5.204）：
  - `/bin/m4avtest g2dfill`：`fill small/large`、`graphfill full/part`、`graphfill alpha`、`graphclean full`、`graphclean alpha0`、`fill graph` 全部 `bad=0`，`g2dfill: bad=0 rc=0`。
  - `g2dscale`/`g2dsa`/`g2drot`/`g2dtri`/`g2dblur` 回归全部 `bad=0`。
  - 桌面截图：`setup` 侧栏浅紫、内容区浅灰白卡片正常显示，切换页面背景可完整覆盖（无黑底、无重影）；`cube`/`sysmonitor` 保持正常。
  - 部署镜像：`INITRAMFS.IMG` md5 `defa8faafc9782fb18dd13710b4a67bd`（已注入 WiFi 凭据；`KERNEL.BIN` md5 `88e2c7d623874c8efd32c485c6577719` 与 `BOOTAA64.EFI` md5 `b931277a48d91ad5f7877afbfedd2bb4` 未变）；部署前 ESP 备份 `/root/m4-esp-backup-20261227-0614`。
