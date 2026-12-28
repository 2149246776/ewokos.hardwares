# 从 macOS 独立安装 EwokOS（Mac mini M4）

本文只使用 macOS 自带工具和 Homebrew 工具完成构建、制作 ext3 rootfs、写入 NVMe 分区及部署 ESP，不依赖其他系统环境。

## 0. 前提

- 目标机：Apple M4 Mac mini（Mac16,10 / J773g / T8132），分区布局见 [partition-layout.md](partition-layout.md)。
- 目标盘已存在 8 GiB rootfs 分区（基线为 p5，典型设备号 `disk0s5`，卷标目标 `ewokos-root`）和 512 MiB ESP（p4，典型 `disk0s4`，FAT32，卷标 `EWOKOS`）。若尚未建立 8 GiB 分区，请先在 macOS 磁盘工具的空闲空间上创建 8 GiB 非 APFS 分区；不要缩小或改写已有 APFS 系统卷，也不要碰恢复分区。
- 目标盘已有可加载 `/EFI/BOOT/BOOTAA64.EFI` 的 Apple Silicon UEFI 固件环境（m1n1/U-Boot EFI 链）；若已有 `/EFI/BOOT/BOOTAA64.EFI`，先备份到本机。
- 警告：向 `/dev/rdiskXsY` 写入会覆盖该分区全部数据。务必用 `diskutil list` 和容量核对设备号。

## 1. macOS 工具准备

```bash
xcode-select --install
brew install e2fsprogs e2tools
export PATH="/opt/homebrew/opt/e2fsprogs/sbin:$PATH"
```

确认交叉工具链在 `PATH` 中：

```bash
which aarch64-none-elf-gcc aarch64-none-elf-ld aarch64-none-elf-objcopy
which mke2fs debugfs e2fsck e2cp
```

## 2. 构建设备产物

```bash
REPO=/path/to/ewokos
cd "$REPO"

make -C hardwares/apple/m4/kernel -j"$(sysctl -n hw.ncpu)"
make -C hardwares/apple/m4/system desktop
make -C hardwares/apple/m4/efi bundle
```

说明：

- `kernel`：生成 `hardwares/apple/m4/kernel/kernel.bin`（默认 10 核 SMP 构建）。
- `system desktop`：生成完整用户态与桌面，最终整理到 `hardwares/apple/m4/system/build_aarch64/`。
- `efi bundle`：生成 `BOOTAA64.EFI`、`KERNEL.BIN` 和 16 MiB ext3 `INITRAMFS.IMG`（bootstrap-only）。

检查启动目录中的 `/etc/kernel/kernel.conf` 必须为：

```text
rootfs = nvme
```

检查 `/etc/init.ramfs.rd` 为最小 bootstrap，持久服务与 X 桌面在 `system/build_aarch64/etc/init.rd` 中启动。

## 3. 在 macOS 上制作 8 GiB ext3 rootfs 镜像

```bash
REPO=/path/to/ewokos
STAGE="$REPO/hardwares/apple/m4/system/build_aarch64"
WORK="$HOME/ewokos-m4-install"
mkdir -p "$WORK"
IMG="$WORK/ewokos-rootfs.ext3"

# 8 GiB 原始镜像
dd if=/dev/zero of="$IMG" bs=1m count=8192

# 创建与 EwokOS 兼容的 ext3 并填入完整 rootfs
mke2fs -q -t ext3 -b 4096 -I 128 -J size=4 -L ewokos-root -d "$STAGE" "$IMG"

# macOS 下把全部目录/文件归一化为 uid=0、gid=0
( cd "$STAGE" && find . -mindepth 1 | LC_ALL=C sort | while IFS= read -r p; do
    printf 'sif "%s" uid 0\nsif "%s" gid 0\n' "${p#.}" "${p#.}"
  done ) > "$WORK/fix-owner.debugfs"
debugfs -w -f "$WORK/fix-owner.debugfs" "$IMG" >/dev/null

# 校验文件系统完整性
e2fsck -f -n "$IMG"
```

检查关键权限与特性：

```bash
debugfs -R 'stat /tmp' "$IMG"
# 期望 Mode: 01777，User/Group: 0/0
debugfs -R 'stat /bin/m4bootarm' "$IMG"
# 期望 Type: regular，Mode: 0755，User/Group: 0/0
dumpe2fs -h "$IMG" | grep 'Filesystem features'
```

文件系统特性应为 `has_journal ext_attr resize_inode dir_index filetype sparse_super large_file` 的组合，不能包含 `64bit`、`metadata_csum` 等 ext4-only 特性。

### 可选：注入本地 WiFi 配置

仓库内的 `/etc/wlan/network.json` 是空模板，凭据不得提交到仓库。需要在首次启动即联网时，将本机生成的配置注入镜像（按 wland 支持的 JSON 格式填写），文件留在 `$WORK`：

```bash
e2cp "$WORK/network.json" "$IMG:/etc/wlan/network.json"
e2fsck -f -n "$IMG"
```

不联网时保留空模板即可，启动后可通过桌面或本地配置再写入。

## 4. 将 rootfs 写入目标分区

先用 `diskutil list` 确认目标卷：

```bash
diskutil list
# 找到 8 GiB 的分区，例如 /dev/disk0s5；确认其容量为 8,589,934,592 B
diskutil info /dev/disk0s5 | grep -E 'Device Node|Disk Size|Volume Name'
```

确认无误后写入（将 `disk0s5` 替换为实际设备号）：

```bash
diskutil unmount /dev/disk0s5 2>/dev/null || true
sudo dd if="$IMG" of=/dev/rdisk0s5 bs=4m
sync
```

## 5. 部署 ESP 载荷

挂载 p4（FAT32，卷标 `EWOKOS`；将 `disk0s4` 替换为实际设备号）：

```bash
diskutil mount /dev/disk0s4
# 正常挂载点为 /Volumes/EWOKOS；若不存在用 diskutil info /dev/disk0s4 查看 Mount Point
ESP=/Volumes/EWOKOS

sudo mkdir -p "$ESP/EFI/BOOT" "$ESP/EFI/EWOKOS"

# 若目标盘已有原 BOOTAA64.EFI，先备份
if [ -f "$ESP/EFI/BOOT/BOOTAA64.EFI" ] && [ ! -f "$WORK/BOOTAA64.EFI.bak" ]; then
  cp "$ESP/EFI/BOOT/BOOTAA64.EFI" "$WORK/BOOTAA64.EFI.bak"
fi

sudo cp "$REPO/hardwares/apple/m4/efi/BOOTAA64.EFI" "$ESP/EFI/BOOT/BOOTAA64.EFI"
sudo cp "$REPO/hardwares/apple/m4/efi/KERNEL.BIN" "$ESP/EFI/EWOKOS/KERNEL.BIN"
sudo cp "$REPO/hardwares/apple/m4/efi/INITRAMFS.IMG" "$ESP/EFI/EWOKOS/INITRAMFS.IMG"
sudo sh -c "printf 'ewokos\n' > '$ESP/EFI/EWOKOS/request'"

sync
md5 "$ESP/EFI/BOOT/BOOTAA64.EFI" "$ESP/EFI/EWOKOS/KERNEL.BIN" "$ESP/EFI/EWOKOS/INITRAMFS.IMG"
cat "$ESP/EFI/EWOKOS/request"
diskutil unmount "$ESP"
```

说明：启动器在加载 EwokOS 前会清空 request；如果 `EFI/BOOT` 下保留了原有的回退引导入口，request 清空后会转交该入口。

## 6. 首次启动与验证

1. 保持显示器/键盘连接，正常重启目标机。
2. 固件加载 `BOOTAA64.EFI`，消费 request 后进入 EwokOS，bootstrap 挂载 NVMe ext3 rootfs 并启动持久桌面。
3. 首次启动若在显示就绪前失败，77 秒 WD1 守卫会整机复位；此时 request 已清空，会回到回退启动路径。修复 rootfs/ESP 后从 macOS 重新写入 `request=ewokos`。
4. 桌面成功后 `m4bootarm` 会在后台重新写入 `request=ewokos\n` 并生成 `/tmp/boot_default`，下一次复位仍进入 EwokOS；`powerd` 持续喂 WD1。
5. 可在 EwokOS 终端执行 `/bin/uname -a` 验证系统标识，`/bin/ps` 确认桌面相关服务存活。

## 7. 切回 macOS / 恢复

- 在 EwokOS 内切回其他启动路径：

  ```sh
  /bin/m4bootarm clear
  /bin/reboot
  ```

  该命令把 ESP request 写为 `cleared\n`，并停止后续自动重新标记；随后重启由固件/回退启动路径决定，可在启动选择器中选 macOS。

- 在 macOS 上重新启用 EwokOS：挂载 ESP 后重新执行

  ```bash
  sudo sh -c "printf 'ewokos\n' > '/Volumes/EWOKOS/EFI/EWOKOS/request'"
  sync
  diskutil unmount /Volumes/EWOKOS
  ```

- 若 ESP 写坏或需要恢复原引导程序：在 macOS 中把 `$WORK/BOOTAA64.EFI.bak` 复制回 `/EFI/BOOT/BOOTAA64.EFI`，并保持 `request` 为 `cleared\n` 或删除 request。
- 修改 rootfs 后必须重新制作镜像再用 `dd` 覆盖 p5，并重新运行 `e2fsck -f -n` 确认干净；不要在旧分区上增量涂抹未同步的数据块。
