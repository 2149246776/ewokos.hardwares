# Apple M4 Mac mini（Mac16,10 / J773g / T8132）EwokOS 基线

本目录是 EwokOS 在 Apple M4 Mac mini 上的基线移植，目标机为 10 核 M4（4P + 6E）、16 GiB 内存、256 GB 级 NVMe。系统从 ESP 上的 UEFI 启动器引导，由最小 bootstrap initramfs 挂载 NVMe ext3 持久 rootfs，再在持久根中启动完整桌面和服务。

## 文档

- [docs/partition-layout.md](docs/partition-layout.md)：目标机 GPT 分区布局、ESP 文件与 rootfs 文件系统参数。
- [docs/macos-install.md](docs/macos-install.md)：从 macOS 独立完成构建、rootfs 镜像制作、写入分区、部署 ESP 与启动验证。
- [docs/driver-progress.md](docs/driver-progress.md)：各驱动/子系统真机验证进度与待完成项。

## 目录结构

```text
docs/       基线文档（分区、macOS 安装、驱动进度）
include/    平台共享头文件 apple_m4_platform.h
efi/        UEFI 启动器与 bootstrap 构建
              main.c      -> BOOTAA64.EFI
              Makefile    -> KERNEL.BIN + 16 MiB INITRAMFS.IMG
kernel/     EwokOS 内核（默认 10 核 SMP，16K 页）
system/     板级 BSP（libbsp、libagx、m4pglc）与用户态服务
              drivers/    wlan/netd/displayd/powerd/m4soundd/m4avdd/ttyd
              etc/        启动 profile、kernel.conf、桌面配置
```

## 启动链

1. Apple Silicon 固件环境加载 ESP 的 `/EFI/BOOT/BOOTAA64.EFI`。
2. `BOOTAA64.EFI` 检查 `/EFI/EWOKOS/request`：
   - 内容为 `ewokos` 时，读取并清空 request，加载 `/EFI/EWOKOS/KERNEL.BIN` 与 `/EFI/EWOKOS/INITRAMFS.IMG`，武装 77 秒 WD1 守卫后跳转内核。
   - 无匹配 request 时交给原有 EFI 回退程序（如果目标盘存在）。
3. `INITRAMFS.IMG` 只包含最小 bootstrap：读取 `/etc/kernel/kernel.conf` 的 `rootfs = nvme`，启动 `timerd`、`ramfsd /tmp`、`sessiond`、救援终端 `ttyd`，由 `sdfsd -n /` 挂载 NVMe ext3 分区并 `switchroot`。
4. 持久 rootfs 的 `/etc/init.rd` 启动网络、音频、视频解码、GPU/显示、USB/蓝牙、电源管理、字体与 X 桌面；显示就绪后 `m4bootarm` 回写 `request=ewokos`，使下一次复位仍进入 EwokOS。

完整 rootfs 与 bootstrap 镜像严格分离：bootstrap 约 37 个启动文件，持久 rootfs 承载全部服务和桌面应用。持久 rootfs 必须包含 mode 1777 的 `/tmp` 目录（`make -C hardwares/apple/m4/system desktop` 会自动创建）。

## 构建（macOS）

前置工具：

```bash
xcode-select --install
brew install e2fsprogs e2tools
export PATH="/opt/homebrew/opt/e2fsprogs/sbin:$PATH"
```

还需要 `aarch64-none-elf-gcc` / `aarch64-none-elf-ld` / `aarch64-none-elf-objcopy` 在 `PATH` 中，并检出本仓库的 `hardwares` 与 `projects` 子模块。

```bash
make -C hardwares/apple/m4/kernel -j"$(sysctl -n hw.ncpu)"
make -C hardwares/apple/m4/system desktop
make -C hardwares/apple/m4/efi bundle
```

产物：

- `hardwares/apple/m4/efi/BOOTAA64.EFI`：UEFI 启动器；
- `hardwares/apple/m4/efi/KERNEL.BIN`：EwokOS 内核；
- `hardwares/apple/m4/efi/INITRAMFS.IMG`：16 MiB ext3 最小 bootstrap；
- `hardwares/apple/m4/system/build_aarch64/`：完整持久 rootfs 目录树。

## 安装与使用

安装步骤见 [docs/macos-install.md](docs/macos-install.md)。安装完成后首次启动会消费 ESP 上的 request 标记；桌面启动成功由 `m4bootarm` 重新标记。需要切回其他启动项时，在 EwokOS 中执行：

```sh
/bin/m4bootarm clear
/bin/reboot
```

WiFi 凭据不进入仓库：`system/drivers/wlan/network.json` 保持空模板，由部署者在本地注入。
