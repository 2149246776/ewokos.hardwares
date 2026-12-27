# Apple M4 audio / speaker / Type-C bring-up

## Hardware map (from `t8132-j773g.dtb` and the J773g ADT)

| Function | Hardware | Driver in EwokOS |
| --- | --- | --- |
| Headphone codec | CS42L84 @ i2c1 `0x3ad014000`, addr `0x4b`, reset GPIO bank0 pin17 | `bsp_cs42l84.c` |
| Speaker amp | TI SN012776/TAS2764 @ i2c3 `0x3ad01c000`, addr `0x38`, speaker-enable GPIO bank3 pin15 (flat 122) | `bsp_tas2764.c` |
| I2C controllers | Apple PASemi I2C `i2c1` (PMGR0 `0x290`) and `i2c3` (PMGR0 `0x2a0`), 24 MHz ref | `bsp_i2c.c` |
| AOP audio fabric | `aop@390c00000` (RTKit) + mailbox `0x390608000`, audio service `aop-audio` on AFK ep `0x22` ch `0x10000004` | `bsp_aop.c` + shared `rtkit.c`/`afk.c`/`parser.c` |
| AOP DART | `0x390f00000`, stream 0 for firmware/RTKit, stream 8 for ADMAC | `m4_dart.c` (`dart_add_stream`) |
| Audio DMA | ADMAC `0x393800000` (26 ch, evolved TX/RX layout); jack TX2 = ch 4, speaker TX0 = ch 0 | `bsp_admac.c` |
| Type-C PD | 3 x SN201202X on `spmi@388908000`, USID `0x0c` Back-middle, `0x0a` Back-left, `0x08` Back-right | `bsp_spmi.c`, `bsp_usbpd.c` |
| USB-C controllers | DWC3 `0x402280000`/`0x40a280000`/`0x41a280000` + ATC0/ATC1/ATC3; front hub on `0x412280000` + ATC2 | `dwc3.c`, `bsp_usb.c`, `bsp_usbc.c` |

## Audio path status (hardware verified)

- `bsp_i2c.c`: Apple PASemi I2C (100 kHz, polled), PMGR + pinmux setup.
- `bsp_cs42l84.c`: reset/probe (`DEVID=0x42a84`, `REVID=0x36`), tip-sense
  plug detection setup (Linux register sequence, 550 ms debounce), CTIA/OMTP
  headset microphone detection (HSBIAS 2.7 V level detect on both legs,
  `HS_SWITCH_CTL` GND_HS3/GND_HS4 selection (tip-sense read failures keep
  the last known plug state instead of forcing unplug); bare headphones drop HSBIAS to
  0 V and restore CTIA `0xa6` as Linux does, reserving `0xf3` for unplug), 48 kHz I2S IB_IF / 3.072 MHz
  PLL configuration (HP_VOL_CTL zero-cross only, per-channel slot MSB cleared,
  BUS_DAC_SRC=0xed mapping DACA/DACB to ASP RX CH1/CH2; every config write is
  now error-checked and PLL lock-error bit is logged), DAC unmute/mute. Playback power-up enables
  DAC/BUS/ASP/BCLK and waits 20 ms before starting the PLL, then unmutes the
  DAC last. Verified on the board: no plug -> `plugged=0 hs=0`; `cap` path
  runs with ADC/I2S capture enabled.
- `bsp_tas2764.c`: multi-page register access, SN012776 probe/init quirks,
  J773g ADT brownout-prevention block (`BOP_CFG0..23`), DC blockers
  (`DC_BLK0=0x01`, `DC_BLK1=0x41`) and `speaker-config.amp_gain=15`
  (`CHNL_0` gain field), 48 kHz I2S IB_IF 32-bit / 250-BCLK
  configuration (matches Linux AOP headphone DAI accepted fmt `0x1401`:
  TDM_CFG0 FRAME_START=0, TDM_CFG1 RX falling + start slot 1, TDM_CFG4 TX
  rising, sense slots disabled; `m4avtest audio` readback after configure:
  `tdm0=48 tdm1=03 tdm2=0e tdm4=12 tdm5=02 tdm6=00` confirming the IB_IF
  frame-start/slot/edge and sense-bits), DVC volume, mute/unmute with Linux
  MUTE→ACTIVE unmute staging and 6.5 ms ramp-down + 2.5 ms settle on
  shutdown. `bsp_tas2764_read_faults()` reads the
  six latched fault registers (INT_LTCH0..4/1_0); `bsp_tas2764_clear_faults()`
  pulses `INT_CLK_CFG.IRQZ_CLR` (0x5c bit2) per Linux `tas2764_irq`.
  `m4avtest audio` prints both faults and clear rc (all 0x00 / clear=0 on a
  healthy board). While playing to `spkr`, `m4soundd` polls the latches every
  ~200 ms; on LTCH0 over-temp/over-current (bits 0/1) it mutes/shuts down the
  amp and clears latches, then resumes only after 5 consecutive clean polls.
  Verified `m4avtest play spkr 150`: `tx_started=1`, reports/residue advancing,
  rc=0; long PCM playback stays fault-free after the clear path was added.
- `bsp_aop.c`: maps AOP SRAM/ASC/DART, patches bootargs (`EC0p=0x10000000000`,
  `alig=64`, `nCal=1`, `AOPt=0`), maps DRAM firmware segments through AOP DART,
  runs RTKit v12 HELLO/EPMAP/AP-power handshake, starts AFK endpoints
  `0x20..0x24`, registers `aop-audio`, implements EPIC wrapped-call RPC.
  Verified: `AudioAttachDevice("spkr"/"cout"/"cin ")` -> rc 0; property 200
  reads `idle`; property 202 `pw1 ` -> `pwrd` transitions return rc 0 and
  read back the requested state.
- `bsp_admac.c`: T8132 TX/RX channel setup (TX even channels at
  `0x8000 + ch/2*0x200`, RX odd at `0xc000 + ch/2*0x200`), 2 KiB TX/RX SRAM
  carveout, cyclic descriptors, report-ring polling/replenishment
  (`bsp_admac_tx_service`). Verified TX2 (`cout`) reports/residue over a
  500 ms tone, TX0 (`spkr`) full-buffer fetch, and RX2 (`cin`, ch 5) capture:
  300 ms → 7 reports at 48 kHz (period 0x2000), buffer stays silent with no
  headset mic attached.
- CS42L84 capture path (`bsp_cs42l84_capture_on/off`): I2S ASP-TX 32-bit
  slots, SDOUT1 mux = ADC, ADC PGA +24 dB (`ADC_CTL1=0x18`), ADC/BUS/ASP/BCLK
  + PLL enable (all config writes error-checked with capture_off rollback;
  PLL lock-error bit logged); `m4avtest cap` exercises AOP `cin` service + ADMAC RX2 +
  CS42L84 ADC (300 ms -> 5-7 reports; silence without a headset mic).
  Capture stream open/close also drives `cin` `pw1`->`pwrd(1)` and
  `pw1`->`idle`; verified playback then capture in one soundd session
  (`pcm 48000 16` -> `mic 48000 16 1`, 40960 bytes/400 ms). The older
  `bsp_aop_capture_probe()` now delegates to the same stream API (200 ms ->
  5 reports, 0/10240 nonzero, ended with cin pw1->idle).
- 96 kHz jack output: `bsp_aop_set_cout_rate()` reads/writes AOP property 701
  (`mclk = (sync+1) * div * rate`) by dropping the shared MCA services to idle,
  then restoring `pw1 ` → `pwrd`; CS42L84 switches `CCM_SAMP_RATE=5` and PLL
  reference divider (`CCM_CTL3` prediv=1) for 6.144 MHz BCLK. Verified
  `m4avtest rate96`: stream open rc=0, period 0x4000/8-byte frames, 15 ADMAC
  reports in 300 ms; closing and reopening 48 kHz switches MCA property 701
  back (mclk 6144000 -> 3072000), reopen rc=0 and 5 reports in 200 ms;
  opening capture afterwards also succeeds (3 reports) after powering `cin`
  before starting the CS42L84 capture PLL (BCLK reference requirement).
  `bsp_aop_set_cout_rate()` reads property 701 back after writing and rejects a
  mismatched MCLK instead of continuing with a stale clock.
  During playback `m4soundd`'s feeder also refreshes CS42L84 plug state every
  ~200 ms and, unless `/tmp/m4soundd.route` forces a route, reopens the AOP
  stream on the matching route when a headset is plugged/unplugged (dropping
  the queued ring; 96k/cout vs 48k/spkr MCA/rate is reconfigured by
  `hw_params_locked`). Verified auto spkr playback (no headset) stays on
  `spkr 48000` across the polling interval; the hotplug reopen path was also
  exercised with a temporary simulated-plug hook during a long (10 s) playback:
  logs showed `hotplug route -> cout`, `-> spkr`, `-> cout` with the final
  `/tmp/m4soundd.last = cout 48000` (hook removed afterwards).
  `m4soundd` selects 96 kHz only for the `cout` path when the input rate is
  96 kHz; otherwise it resamples to 48 kHz. Because `spkr`/`cout`/`cin` share
  the MCA clock domain, `bsp_aop_audio_stream_open_rate()` now restores the
  MCA to the target rate (48 kHz for `spkr`) before every open through an
  internal `aop_mca_set_rate()` helper that leaves the shared services idle;
  each stream then powers only its own target service (previously the shared
  helper always restored `cout` power even for spkr/capture opens).
  Playback and capture BSP streams are now mutually exclusive (`g_stream`/
  `g_cap` cross-checks) so a direct caller cannot corrupt the shared MCA/ADMAC
  state; sequential capture→playback remains verified.
  `bsp_aop_audio_stream_open_rate()` also propagates CS42L84/TAS2764 init,
  configure and unmute errors back to `m4soundd` (muting/closing AOP services
  and freeing the RTKit buffer on failure), so the user-space route fallback
  actually triggers when a codec/amp is unavailable; the same cleanup now runs
  when RTKit buffer allocation or ADMAC TX/RX startup fails (amp muted, AOP
  service pw1/idle cleared). Powering the target AOP service (`pw1`/`pwrd`)
  is also checked now; failure aborts the open instead of starting ADMAC on
  a silent service. Verified
  switching a 96 kHz `cout` stream to a 48 kHz `spkr` stream restores MCA mclk
  to 3.072 MHz with readback confirmation (`spkr 48000`). A file `/tmp/m4soundd.route`
  containing `cout` or `spkr` overrides auto jack routing (useful for forcing
  headphone output without a plug-detect event); `/tmp/m4soundd.last` records
  the chosen route and output rate. An optional `/tmp/m4soundd.volume`
  (integer 0–100) maps to TAS2764 DVC (`1..201`, -100..0 dB) for `spkr` or
  the CS42L84 signed 9-bit DAC code (0..-40 dB) for `cout`; absent file keeps
  the default (-20 dB / DVC 0xa1), and the feeder re-checks the file every
  ~200 ms so volume changes apply live during playback (only on value/route
  change; cache cleared when a stream closes; applied changes are logged via
  `m4soundd: volume N% -> route`). Verified `cout 48000` with volume 50,
  `spkr 48000` with volume 75, and `spkr` volume 70 with `/dev/log` showing
  `m4soundd: volume 70% -> spkr`. Verified forced `cout 96000` with
  `m4avtest pcm 96000 24`: 288000/288000 bytes, status file `cout 96000`.
- **User-space PCM device** (`m4soundd`, [m4soundd.c](file:///Users/tony/work/ewokos/hardwares/apple/m4/system/drivers/m4soundd/m4soundd.c))
  - Serves `/dev/sound0` with the EwokOS PCM vdevice protocol
    (`CTRL_PCM_DEV_HW` 0xF0 / `PREPARE` 0xF2 / `BUF_AVAIL` 0xF3 / `write`).
  - Accepts 16/24/32-bit interleaved PCM, linear-resamples to 48 kHz, packs
    into the AOP 32-bit-slot format (6 slots for `spkr`, 2 for `cout`, chosen
    from CS42L84 tip-sense jack detection), and feeds the cyclic ADMAC periods
    from a 1 MiB software ring.
  - Verified with long 48 kHz and 44.1 kHz 1500 ms PCM streams (72000/132300
    frames, crossing the 1 MiB software ring) and 96 kHz 24-bit `cout` 1500 ms
    (864000 bytes): hardware params/prepare rc=0, all bytes accepted while the
    feeder continuously drained/refilled periods and woke blocked writers via
    `VFS_EVT_WR`. AOP RTKit firmware is effectively single-owner per boot:
    `m4avtest play`/`rate96` (which call `bsp_aop_probe()` directly) must run
    before `m4soundd` opens its first stream; the runtime owner is `m4soundd`.
    `/tmp/aop.lock` (pid+uuid+booted) now detects a second owner and returns
    busy (stage 20) gracefully instead of re-running RTKit/DART init.
  - Capture mode: opening `/dev/sound0` `O_RDONLY` serves the BSP `cin` stream
    through `read()` (16/24/32-bit, 1/2 channels) with linear software
    resampling from the 48 kHz hardware capture rate to any requested
    8–192 kHz rate. Verified `m4avtest mic 48000 16 1` (40960 bytes in 429 ms),
    `44100 16 1` (37632 bytes), `96000 24 1` (114684 bytes) and
    `44100 16 2` (71832 bytes). High-rate capture now flushes the 16 KiB
    resampler output buffer into the ring instead of dropping the remainder of
    a 48 kHz input period (one period can expand up to ~64 KiB at 192 kHz
    stereo 32-bit); verified `mic 192000 24 2` (446442 bytes/426 ms),
    `96000 24 2` (225270 bytes/426 ms), `192000 32 1` (298996 bytes/428 ms)
    and `48000 16 1` (40960 bytes/428 ms); 32-bit output shifts via uint32
    to avoid signed-shift UB.
    `sound_read()` now returns `VFS_ERR_RETRY`
    when the capture ring is empty and the feeder wakes it with `VFS_EVT_RD`,
    so blocking reads wait for data instead of returning 0/EOF; capture then
    playback in the same soundd session also works (`mic 44100 16 2` followed by `pcm 96000 24`:
    288000 bytes accepted). CS42L84 PLL lock wait is now 20 ms so first
    capture after codec reset initializes reliably.
- `m4avtest` modes:
  - `m4avtest audio` — I2C/codec/amp probe;
  - `m4avtest pd` — three SN201202X snapshots;
  - `m4avtest aop` — AOP RTKit/AFK/audio service attach + power-state probe;
  - `m4avtest play cout 500` / `m4avtest play spkr 250` — 440 Hz test tone
    through CS42L84/ADMAC TX2 or SN012776/ADMAC TX0;
  - `m4avtest pcm [rate] [bits] [ms]` — `/dev/sound0` PCM playback (default
    48 kHz 16-bit stereo, 500 ms); `m4avtest mic [rate] [bits] [ch]` —
    `/dev/sound0` capture read; `m4soundd` is started by `init.ramfs.rd`.
    `wavplayer`/`mp3player`/`oggplayer` are built for M4 and included in the
    image (`/bin/wavplayer`, `/bin/mp3player`, `/bin/oggplayer`). Verified
    `/bin/wavplayer /etc/test48.wav`, `/bin/mp3player /etc/start.mp3` and
    `/bin/oggplayer /etc/short.ogg` all reach `spkr 48000` and complete.
  - `m4soundd` implements `check_poll_events` plus `VFS_EVT_WR`/`VFS_EVT_RD`
    wakeups from the feeder thread (`vfs_wakeup`), matching the other EwokOS
    soundd drivers; sub-frame/un-aligned tail writes return 0 instead of
  parking forever on WR readiness; `ring_in_need()` accounts for `_rs_t` up
  to `ratio` so
    high-ratio downsampling (e.g. 192 kHz -> 48 kHz) wakes only when the ring
    can accept a full resampler step. This lets blocking `write()`/`read()` survive a full 1 MiB
    ring instead of parking forever on `VFS_ERR_RETRY`; verified long 48 kHz and
    44.1 kHz 1500 ms streams plus full MP3/WAV/OGG playback. The soundd feeder
    sleeps 20 ms while no stream is configured and 2 ms while active.

## USB-C status

- `bsp_usbpd.c`: six-state SPMI polling driver; per-port snapshot (VID, mode,
  STATUS, POWER_STATUS, PD_STATUS, DATA_STATUS, RDO/PDO, DP SID, USB4 status);
  role helpers (`SWUF/SWDF`, `SWSk/SWSr`, `SSPS`, `USBw`). `DATA_STATUS`
  diagnostics decode DP connection, DP sink, USB2/USB3/USB4, HPD IRQ/level,
  the DP spec pin assignment (C/D/E), CC connection state, VBUS switch state,
  USB host-present and over-current (all exposed by `m4avtest pd`; a latched
  over-current also logs from `bsp_usbc_poll`). `bsp_usbpd_probe()` now
  parses the full Linux CD321x status layout: DP `mode_status/status_tx/
  status_rx/configure/mode_data`, TBT `INTEL_VID_STATUS` (mode, enter/device
  VDO, attention VDO) for TBT-only connections (previously misread as USB4
  status), USB4 `mode_status/eudo`, plus power-status `conn/srcsnk/opmode` and
  PD port type. `bsp_usbpd_set_power_role()` now matches Linux
  `tps6598x_pr_swap()`: if the `SWSr/SWSk` command reports a timeout, it keeps
  polling STATUS through the 1.4 s PS_RDY settle window before failing.
  All exec commands now read the DATA1 result byte like Linux
  `tps6598x_exec_cmd_tmo()` (`1` timeout → -7, `3` rejected → error) so
  HChk/SSPS/USBw internal failures are no longer treated as success.
  Also reads `TPS_REG_VERSION`, `RX_IDENTITY_SOP` (partner ID
  header/cert/product/VDOs) and decodes fixed PDO voltage/current from the
  active contract. Multi-process access (usbhostd's 1 Hz poll vs displayd /
  m4avtest probes) is serialized by a recursive `/tmp/spmi.lock` storing
  magic+pid+uuid+timestamp; live owners (pid/uuid alive) are never broken by
  age (dp_info may hold the outer lock across multi-second HPD/role-swap wait),
  only dead/mismatched/malformed locks are reclaimed; the SPMI RX pre-drain and init flush loops now have
  `SPMI_TIMEOUT_NS` bounds + recover (no unbounded RX-empty busy wait), and
  snapshots retry on invalid mode/firmware-version/power (also fixed the
  probe's 17-byte stack buffer overflow when reading the 25-byte
  RX_IDENTITY_SOP block: buffer enlarged to 32 bytes)
  invariants (mode must be one of `APP / APP1 / PTCH / BOOT` per Linux
  `tps6598x_check_mode()`, rejecting BIST/DISC; all-zero mode from a failed
  read rejected); any failure
  reading core MODE/VID/STATUS/POWER/PD/SYS_PWR/DATA/VERSION registers rejects
  the snapshot (probe retries) so a half-read cannot masquerade as unplug/no-DP;
  if all retries are invalid the probe now returns -6 instead of the last 0
  attempt's success code. Overcurrent logging
  is edge-triggered once per assertion rather than repeated every poll. Verified
  with three back-to-back `m4avtest pd` runs while usbhostd polls: all report
  `mode=APP`, `version=00306800`, `pwr=0x0f0d conn=1 opmode=3`, contract
  `5000mV/1500mA`, partner `id=6c0004b4 prod=21200000`, DP `dprx=0x8a
  dptx=0x1 dpcfg=0x406 dpmode=0x405`, `dp=1 pin=2 hpd=1`. SN201202X boot
  power-state exit implemented per Linux/macOS: wait CMD1 idle → `HChk` with
  64×0xfe → `SSPS 0x00`. Verified on all three rear ports: `sp=00` (S0, was
  `0x07`), `mode=APP`, VID `0x28`.
- `dwc3.c`: generalized per-ATC config for ATC0/1/2/3 (PMGR offsets,
  PHY/USB2/pipehandler/axi2af addresses, PD orientation lane swap via
  `dwc3_host_prepare_atc`).
- `bsp_usb.c`: four xHCI controllers (front ATC2 + three rear USB-C ports),
  four USB DART pairs mapped to a shared xHCI DMA window; `xhci.h` now allows
  4 controllers and display-owned ATC3/ATC1 ports run a USB2-only host path
  (`dwc3_host_prepare_atc_usb2`, skips ATC core/lane/pipehandler config so DP
  PHY is untouched) so DP Alt Mode Pin C/D can still carry USB2 devices.
  Boot-time attached rear-PD host ports also get data-role host, power-role
  source and `USBw 0x00` during `xhci_bring_up()` instead of waiting for the
  first 1 Hz poll, so a device already plugged at boot enumerates on the
  initial scan. State is written to `/tmp/usb_state` (verified: `controllers=4 root_ports=8
  x0=2 x1=2 x2=2 x3=2 present=1111 display_atc=0001` with DP still on
  `dcpext0/ATC3` 5120x2160; current monitor exposes no USB2 device on ports
  7..8 yet). Probes PD at boot
  for cable orientation and attempts host data-role swap on attached ports;
  Orientation reinit (`bsp_usb_reorient_pd_port`) now runs only while the port
  is attached, so an unplug's flip-field reset does not trigger a pointless
  xHCI rebuild. `bsp_usbc_poll()` runs from `bsp_usb_prescan` before each root-port scan to
  log plug/flip/host/DP/USB4 transitions, wait the 500 ms attach debounce
  (macOS/XNU cable sequence; J773g has no `apple,cable-change-ssps` quirk),
  retry host data-role + source-role swaps, send `USBw 0x00` once after host
  attach, and rebuild the affected
  rear ATC/DWC3/xHCI controller when a new plug has the opposite orientation
  (only while that controller has no attached device); stale flat-port
  attach state for the rebuilt controller is cleared before the next scan.
- `displayd` runtime DP reconnect: `dcp_work_thread` polls PD HPD every
  500 ms (only for external `pwrd`/PD ports), requiring `PLUG && DATA_DP`
  alongside the DP HPD bits so stale DP SID status cannot mask an unplug;
  on a 0→1 transition it waits for
  DCP HPD + timing/color counts and reuses the initialized DCP/iBoot via the
  shared `displayd_program_mode()` helper to re-select mode/color and call
  `set_mode`/`set_surface` with the saved framebuffer IOVA. A boot-owned
  display stays on its original path (no extra iBoot commands unless HPD
  detaches/re-attaches). The reprogram path was exercised on hardware with a
  temporary trigger file (removed afterwards): it re-queried timing/color,
  set 5120x2160, and `set_surface ret=0` succeeded; physical unplug/replug
  validation still pending.
- `bsp_usbc.c` / `m4avtest usbc`: per-port ATC/DWC3 bring-up check. Verified
  on the live Back-right DP path (`dcpext0/ATC3`): `m4avtest usbc` reports
  `prepare Back-right flip=1 rc=0 dwc3=33313130 xhci_cap=01100020` using the
  USB2-only prepare (DP untouched, PD still reports `dp=1 pin=2 hpd=1`).
- AOP cross-process owner lock: `bsp_aop_probe()` claims `/tmp/aop.lock`
  (magic + pid + uuid + `booted` flag). If m4soundd already owns the
  AOP/RTKit/DART state, a second direct BSP user (e.g. diagnostic `m4avtest
  rate96`) gets a graceful `aop: busy owned by pid N` / `probe rc=20` instead
  of attempting a second RTKit/DART initialization. Once RTKit boot succeeds
  the lock is permanently marked booted for this boot cycle, so even after the
  owner process exits a later process fails busy rather than re-booting the
  already-running AOP; this also blocks a same-process retry after a
  post-boot init failure from re-booting AOP; partially written/malformed
  lock files are waited ~500 ms before reclaiming so a concurrent creator is
  not broken. Verified m4soundd playback `96000/96000` → `rate96`
  busy rc=1; reverse order `rate96` then `pcm` fails fast (`hw rc=-11`,
  `done rc=1`) without hanging; fresh normal `pcm` still plays `96000/96000`
  (`spkr 48000`).
- Test note: EwokOS procinfo command length is `PROC_INFO_MAX_CMD_LEN=256`;
  sshd rejects longer exec requests with `session_packets: session setup`.
  Keep remote test commands short (or split them) when batching audio/USB tests.
  Verified on ATC0: DWC3 ID `33313130`, xHCI CAP `01100020`;
  all three PD ports answer with `status=10000000` when empty.


## Boot order with a Type-C display attached

Switching the monitor from HDMI to Type-C changes displayd's bring-up path
(primary HDMI unavailable -> dcpext0/ATC3 fallback) and made a full init that
started displayd/usbhostd before wland fail to bring up WiFi/SSH. The SMC/SPMI
bring-up of wland must complete before displayd's DCP/PMGR path and usbhostd's
USB-C PD poll start. `init.ramfs.rd` now starts `wland` -> `netd` -> `m4soundd` -> `sshd`
before `g2dd`/`displayd`/`usbhostd`/`powerd`; mounting `/dev/sound0` before
SSH removes the early-session device-node race while still keeping the
WiFi/SSH bring-up ahead of displayd and usbhostd. Verified repeatable EwokOS
boot and SSH with the Type-C display connected (`m4avtest pd` and
`m4avtest audio` both pass). Note: `efi bundle` stages an empty
`/etc/wlan/network.json`; inject the board WiFi config after bundling or
EwokOS boots without WiFi/SSH (displayd still succeeds and WD1 resets back to
Linux later). displayd records its selected bring-up path in
`/tmp/displayd.path` (`primary`, `dcpext0/ATC3`, or `dcpext1/ATC1`) for field
diagnostics. displayd now knows both Type-C DP fallbacks: Back-right uses
`dcpext0` + `atc-phy3` + crossbar `0x41b04c000` state 2, Back-left uses
`dcpext1` + `atc-phy1` + crossbar `0x40b04c000` state 4; ATC PHY DP init is
parameterized by ATC index, with matching PMGR domains, DARTs, ADT segments and
mapper IDs. When displayd records an ATC3/ATC1 fallback in
`/tmp/displayd.path`, bsp_usb marks that ATC as display-owned: it skips the
matching DWC3/xHCI host controller init and skips only the ATC lane
reorientation rebuild so the DP PHY is not overwritten; PD data-role host,
source-role and `USBw` policy still run so a Type-C display partner is powered
and negotiated as host/source. When the
primary display is unavailable, displayd checks the Back-right (PD port 2) and
Back-left (PD port 1) attach state to try the matching dcpext0/ATC3 or
dcpext1/ATC1 fallback first. ATC1/ATC3
DP PHY init also queries the matching SN201202X port orientation (first moving
a boot-state SN201202X to S0 via HChk/SSPS when needed) and applies
the Linux swapped crossbar route (`DP_SINGLE_PMA=0x008`, `BOTH_PMA=0`) when
the plug is flipped, otherwise the normal `0x100 + BOTH_PMA` route.

## Type-C DP monitor bring-up fixes (J773g Back-right)

With a Type-C DP monitor on Back-right, PD reports `plug=1 flip=1 pin=C (2) dp=1`
(source/host, DP SID `status_rx=0x0a`, HPD bit7 still 0). Bring-up fixes made:
- `bsp_usbpd_dp_info()` waits up to 2 s after boot->S0 for plug/DP state instead
  of returning on the first post-S0 probe; displayd checks Back-right first and
  records diagnostics in `/tmp/displayd.log` + `/tmp/displayd.path`. Its boot
  attach path now orders data-role host → power-role source → `USBw 0x00`
  (matching XNU boot-host order) before waiting for DP/HPD, with failed
  data/power role-swap retries spaced 200 ms apart instead of being re-sent
  every 25 ms poll.
- displayd PMGR now maps both windows (`0x380700000` common, `0x388280000` ATC
  USB aon/usb); ATC1/ATC3 domains power in parent order
  `common -> usb_aon -> usb`.
- AFK compact service matching accepts `dispextE:` wildcard for
  `dispext0:`/`dispext1:`.
- ATC DP init ports Linux T8132 order: lanes/crossbar -> PHY reset -> CFG0
  common start + RCAL -> LPDPTX AUX power; DPTX connect asserts HPD after
  request_display and bounds compact link wait.
- dpxbar now follows the T8132 T6030 flow (T602x map): 0x030 mux select
  routes only, 0x000/0x004/0x00c/0x014/0x018/0x01c/0x024/0x028/0x02c/0x034
  link-up/down clocks FIFO/OUT PCLK; DPTX ACTIVATE/WILL_CHANGE/DID_CHANGE
  drive link up/down so the DP PHY gets its crossbar pixel clock.
- Type-C DP monitor now works on EwokOS. With the monitor on Back-right,
  PD reports `plug=1 flip=1 pin=C(2) dp=1`, `status_rx=0x8a` (HPD high).
  displayd brings up `dcpext0/ATC3` with crossbar selector 2:
  `hpd=1 timing=57 color=12`, DCP/DPTX configures 4 lanes at HBR3 8100 Mb/s.
  `displayd` allocates a 58,982,400-byte (0x3840000) contiguous framebuffer via
  `dma_alloc`/`dma_phy_addr` for external DP, maps it into DCP/disp DART and
  selects the native sink timing (EDID flags != 0x40, 5120x2160@60, pixel clock
  ~730.59 MHz): `mode set 5120x2160`, `surface set ret=0`, published fb geometry
  `5120x2160`. `/tmp/displayd.path` contains `dcpext0/ATC3`; xserverd/xwm/statusbar
  run on the Type-C display (g2dd software rendering at 5120x2160 is CPU heavy,
  ~90%).
- Key fixes: Linux confirms fixed route mapping display-port-3 ->
  286e00000.dcp (dcpext0) source 2 + ATC3 and display-port-1 -> 48ae00000.dcp
  source 4 + ATC1; `bsp_usbpd_dp_info()` waits for sink HPD high before DCP
  connect; DPTX asserts HPD after compact link wait; dpxbar implements T6030
  link-up/down clocks; and critically ATC DP AUX uses the T8122-generation core
  sequence at `0x16400/0x16000` (`atc_t8122_dp_aux_on`), not the newer LPDPTX
  registers, with lane/crossbar config after AUX.
- The earlier `wavplayer` `pcm_open` failure was an init ordering race:
  `sshd` became reachable before the `m4soundd` ipcserv had mounted
  `/dev/sound0` (the `open()` error only went to `slog`). `m4soundd` now starts
  before `sshd` in `init.ramfs.rd`, and `wavplayer` prints open/hw_params
  failures to stdout; `/bin/wavplayer /etc/test48.wav` reaches `spkr 48000`.
## Still open

- Audio: real headset-mic and headphone audible validation (no physical headset
  attached during tests), speaker sense (J773g has none).
- Display audio (HDMI/DP): DTS defines three `apple,t8132-dpaudio` controllers
  (SIO DMA channels `0x64/0x66/0x68`, PMGR `dpa0/dpa1/dpa2` at `0x410/0x418/0x470`)
  graph-linked to primary HDMI DCP / `dcpext0` / `dcpext1`; Linux exposes them
  through `appledrm`'s `dcp-dp-audio` driver as `Apple DisplayPort` sound cards.
  EwokOS's AOP/ADMAC path only covers `spkr`/`cout`/`cin`, so HDMI/DP monitor
  audio is not implemented yet.
- USB-C: physical cable/device validation of the hot-plug orientation rebuild
  and VBUS policy details, plus a USB2 device on a DP-occupied port (the
  USB2-only xHCI controllers are up, current monitor has no USB2 partner).
- USB4/Thunderbolt: each USB4 Type-C port has an `apple,t8132-usb4-acio`
  block at `0x401ac0000` / `0x409ac0000` / `0x419ac0000` (rc + sram;
  ACIO0 sram `0x401080000` 0x20000, ACIO0 mailbox `0x401108000` IRQs
  0x524-0x527, ACIO DART `+0x1a80000..`, NHI at `+0x1f00000` 1 MiB + PDF at
  `+0x1db0000` 0x30004, 12 tx/rx rings, Thunderbolt DROM embedded), and a
  PCIe tunnel root complex (`0x1c50000000` / `0x1c60000000` /
  `0x1c80000000`, iommu-map to 128-entry DART). PMGR domains per port:
  ACIO0 `atc0_cio@3a8`, `atc0_cio_pcie@3b0`, `atc0_cio_usb@420`,
  `atc0_pcie@3a0` (PMGR0 `0x380700000`); ACIO1 `@430/@438/@440/@448`,
  ACIO3 `@498/@4a0/@4b0/@4b8`; reset controller `syscon@380780000+8`.
  Reference source: GravityLinux `drivers/thunderbolt/apple.c` (branch
  `integration/apple-silicon-7.3-20261118-525`), key hardware constants:
  `M3_CTRL=0x0c/START=BIT(1)`, `M3_STAT=0xa8/STATE=GENMASK(30,24)`,
  `SRAM_IOVA_BASE=0x10000000`, NHI `HOP_COUNT=0x0`, TX ring desc
  `0x10000`, RX `0x80000`, stride `0x4000`, PDF stride `0x4000`,
  `IRQ_STATUS=0xd0000`, `IRQ_ENABLE=0xd0010`, `IRQ_THROTTLE=0xd004c`,
  `NHI_BOOT_TIMEOUT=10s`, host-router VSE cable-info capability.
  Initialization order is strict: Type-C PHY configured for USB4/TB mode via
  `typec_mux_set` → cable details via `typec_thunderbolt_switch_set` →
  ACIO PM domains on + reset deassert + `M3_CTRL START` → ACIO RTKit
  init/boot (shmem mapped into ACIO SRAM IOVA range) → poll `M3_STAT` →
  apply `apple,tunable-rc` → populate DART/NHI/PDF children + apply
  `apple,tunable-nhi` → TB domain/host-router DROM + unlock ports + write
  Apple VSE cable info. Starting ACIO before PHY mode config or accessing its
  children while powered off can cause SError/SoC watchdog reset. EwokOS still
  needs the TB core (`tb/switch/usb4/tunnel` software connection manager) and
  Type-C PHY TB/USB4 mode config; only USB2/USB3 host + DP Alt Mode are
  implemented here and PD status `usb4_status` is decoded for diagnostics.
  **USB4 milestone (in progress)**: added RTKit SRAM IOVA translation
  (`rtkit_set_sram_iova_base`, `rtkit_set_skip_cpu_start`), direct physical
  ASC mailbox init (`asc_init_phys`, no CPU-start side effect), and
  `bsp_acio.c`/`bsp_acio.h` scaffold with per-port ACIO rc/sram/mailbox/PMGR/
  reset tables, generated `apple,tunable-rc` constants, `bsp_acio_probe_mode()`
  and `bsp_acio_start(pd_port, phy_tb_ready)`. Start is strictly gated: it
  refuses unless `phy_tb_ready` is explicitly set and PD reports USB4/TBT, so
  the current DP-Alt-Mode monitor path never touches ACIO MMIO. Verified with
  `m4avtest acio`: all three ports report `mode=0` (no USB4/TBT) and
  `start_phy_not_ready_rc=-2`. The start path also maps NHI (`+0x1f00000`)
  and PDF (`+0x1db0000`), applies the generated 226-entry
  `apple,tunable-nhi` table and validates `NHI HOP_COUNT == 12` before the
  (still TODO) DART/NHI ring and USB4/TB domain bring-up. ATCPHY support was
  also started: generated `apple,tunable-lane0/1-cio` tables and
  `atc_usb4_init_idx(atc_idx, usb4)` configure all-lane USB4 mode, crossbar
  orientation, and pipehandler USB4/TBT-dummy mux after common PHY power/RCAL
  (DP path unchanged; ATC0 mapping added for Back-middle/ACIO0; ATCPHY state
  is now per-ATC index with DP/TBT/USB4 mode tracking, so USB4/TB on one port
  will not overwrite an active DP port's state and a mode switch on the same
  ATC reconfigures instead of skipping). displayd's 500 ms PD monitor now triggers PHY+ACIO start for
  non-active-DP ports only when PD reports `DATA_USB4` or `DATA_TBT`
  (TBT has priority if both are set, matching Linux): `atc_usb4_init_idx(atc_idx, is_usb4)`
  then `bsp_acio_start(port, 1)`; the
  active DP monitor port is skipped so the current DP path is never disturbed.
  With the current DP-only monitor all ports report `mode=0`, so this path
  remains dormant. Added `bsp_acio_stop(pd_port)` (RTKit sleep/free, ASC free,
  reverse PMGR domain power-off; all TX/RX rings are disabled and their NHI
  IRQ bits cleared before freeing) and displayd's USB4/TB detach branch resets
  the port state when PD no longer reports USB4/TBT. Still TODO: DART/NHI ring
  child init: added `dart-acio0/1/3` physical DART mapping and expanded
  `extra_sids` to 32 so `bsp_acio_start()` enables NHI streams `0..0x0b` and
  `0x10..0x1b` after ACIO M3 ready; NHI TX/RX ring descriptors (12+12, 64
  entries each) are now allocated, DART-mapped and written to the Apple NHI
  TX/RX descriptor/options registers, left disabled for the future TB
  connection manager; `bsp_acio_nhi_ring_enable()` programs ring
  ENABLE|RAW and keeps NHI IRQ bits masked (polled rings), and for RX ring 0
  writes the `0xffffffff` SOF/EOF mask + PDF entry matching Linux
  `tb_ctl_alloc()`; `bsp_acio_nhi_tx_post()` / `bsp_acio_nhi_rx_post()` /
  `bsp_acio_nhi_rx_reclaim()` implement 16-byte ring descriptor queues and
  Linux head/tail doorbell semantics (TX posts `head<<16`, RX posts `head`
  low16, tail only advances in memory and is never written to the doorbell);
  Per-port host-router DROM blobs from DTS `apple,thunderbolt-drom` are
  exposed via `bsp_acio_drom()` (20 u32 each) for the future switch/DROM
  parser; PD `DATA_STATUS`/`INTEL_VID`/`USB4_EUDO` are translated into Apple
  host-router cable-info bits (TBT speed/gen/adapter/active-cable
  and USB4 EUDO cable type/speed + orientation) and stored per port via
  `bsp_acio_cable_info()`.
  **Control-channel / VSE milestone (2026-12-26)**: added host-router config
  transport over NHI ring 0: `bsp_acio_cfg_read_raw()` /
  `bsp_acio_cfg_write_raw()` (and int-returning wrappers) implement the
  Thunderbolt cfg packet format (big-endian words, trailing `~crc32c(~0)`
  checksum, 12-byte header+address, 60-dword max, 100 ms timeout x4 retries
  with 2-bit seq), synchronous TX/RX polling over a 16 KiB DART-mapped frame
  pool (6 TX + 10 RX 256-byte frames), strict reply route/seq/size/address/
  header validation and TB error decoding (async error notifications filtered);
  `bsp_acio_find_vse_cap()` walks the `TB_CFG_SWITCH` capability chain from
  `first_cap_offset` handling TMU basic and VSE short/long headers,
  `bsp_acio_unlock_ports()` clears `ADP_CS_4_LCK` on every null port, and
  `bsp_acio_write_cable_info()` writes the PD-derived cable word at
  `cap_apple + 1`. `bsp_acio_start()` now lazily enables the polled ring-0
  control channel, reads the root switch header (5 dwords), finds the Apple
  VSE capability (`vsec_id=0`), unlocks ports and writes the cable info before
  returning; failures tear down via `bsp_acio_stop()` (control pool unmapped/
  freed). Compile-verified with no new warnings and CRC32C check value
  `0xe3069283`; board regression stays dormant (`m4avtest acio` all ports
  `mode=0`, start rc=-2) with DP/audio/HiDPI unaffected. Host-router DROM parsing added: `bsp_acio_drom_parse()` validates
  UID CRC8 + data CRC32C and extracts vendor/device/port entries from the DT
  blob (`m4avtest acio` prints e.g. rev=1 crc8=1 crc32=1 Apple Inc. / iOS,
  ports=8, UIDs `05ac70965a5a62f0/f1/f3`). Also fixed the SPMI lock leak:
  vfsd refuses `unlink` while a waiter has the lock file open, so waiters now
  read the owner only every 200ms and unlock retries unlink until the reader
  closes; verified lock files no longer persist across repeated probes.
  Remaining: full
  Thunderbolt software connection manager (root/downstream switch walk, TMU,
  paths/tunnels, hotplug/event loop) and real USB4/TB device validation.

- **Host-router topology / hotplug milestone (2026-12-26)**: `bsp_acio` now
  enumerates the root router over the host-router control channel after
  `bsp_acio_start()`: reads the 5-dword TB_CFG_SWITCH header (vendor/device,
  max/upstream port, depth, revision, route, TB version, plug delay, CMUV),
  walks switch capabilities (TMU basic, VSE Apple/Plug-Events/Time2/CP-LP/
  Link-Controller), then reads each TB_CFG_PORT header and walks its capability
  list for PHY(1)/ADAP(4)/USB4(6). PHY state/disable bits are decoded into
  per-port link state and child route strings (`bsp_acio_scan_topology()`),
  and `bsp_acio_poll_hotplug()` compares root port link states across polls,
  logging port appear/link transitions for the displayd USB4/TB poll loop
  (`dcp_work_thread` calls it every 500 ms while ACIO is started). The root
  topology is logged once at start:
  `acio: router VVVV:DDDD tbver=... max_port=... caps tmu=.. pe=.. t2=.. lc=.. lp=.. avse=..`
  and per-port lines (`type/link/phy_state/caps/route`). Verified compile and
  board regression (image MD5 `00e23319d181bbbabd785b4f3ff57817`): 5K2K DP
  display/audio/ACIO safe-query unchanged (`mode=0` on all empty/DP ports);
  real USB4/TB device traversal still awaits device hardware.

- **Display audio DCP service milestone (2026-12-26)**: on the M4 external
  DCP (`dcpext0`), the audio service lives on compact RTKit endpoint `0x29`
  (not `0x2b`, which publishes `dispext0:dcpdptx-hdcp-interface` here).
  Endpoint `0x29` announces the truncated compact names
  `dispext0:dcpav-video-interface-` (interface 1) and
  `dispext0:dcpav-audio-interface-` (interface 3); AFK compact matching now
  supports these 32-byte-cut names by canonical prefix.
  `displayd/dcp/dcp_audio.c` binds the video/audio services and verifies the
  13.5/27 command set against the attached `zhuoqian-5k` sink:
  `Open(4)` OK, `GetElements(group1,16)` returns 5840 B (9 LPCM stereo
  entries: 32/44.1/48 kHz x 16/20/24-bit; ElementData starts with
  `Format=1, Channels=2, SampleSize=16, Rate=48000`), `GetProductAttrs(group1,18)`
  returns 232 B (LegacyManufacturerID/ProductID/ProductName=`zhuoqian-5k`/
  ManufacturerID), and `Prepare(6)`, `Start(7)`, `Stop(10)`, `Unprepare(11)`
  with the 2ch/16/48k element cookie all return status 0. Catalog blobs are
  dumped to `/tmp/audio_elements.bin` and `/tmp/audio_attrs.bin` for parser
  development. Verified image MD5 `378271971a38eebf21578b1c97e78038`; the 5K2K
  display and `m4avtest audio` remain healthy. Remaining: SIO DMA channel
  0x66 (audio-controller-1, linked to `dcpext0`) / RTKit boot + shmem
  descriptors and m4soundd playback route.


- **SIO DMA / DP audio integration milestone (2026-12-26)**: `displayd/sio.c`
  now boots the T8132 SIO RTKit firmware (protocol 10), maps the 42-bit 4-level
  SIO DART (low boot tables vs high `0x10000000000` ASC firmware windows no
  longer alias), publishes `0xaaa×12` segment + `0x1cc0×16` response arrays,
  configures channel `0x66` with the 6-word T8132 record and runs an 8-period
  cyclic descriptor ring (8 KiB periods). `dpa1` (`PMGR 0x418`) is powered
  before channel configure. `dcp_audio.c` adds native stream control
  (Open/Prepare/Start/DidStart/WillStop/Stop/Unprepare/Close) with status at
  body+48 and DCP RTKit access serialized with `dcp_work_thread`.
  `libdisplayd` exposes an opt-in custom `dev_cntl` hook; `displayd` serves
  `/dev/disp0` audio commands `0x1001..0x1004` backed by a 256 KiB staging ring,
  and `m4soundd` adds the `dp` route (`/tmp/m4soundd.route` = `dp`) converting
  PCM to 48 kHz/16-bit stereo S16LE. Verified on board (image MD5
  `407ff7f145e8c322d40e1a59e810cf50`): 5120x2160 DP display and sysmonitor
  healthy; `m4avtest pcm 48000 16 1000` via `dp` produced `reports=34
  data_periods=24 data_bytes=192096` with full DCP link teardown (`WillStop`
  through `Close` status 0), and the `spkr` route still accepts 57600 bytes.
  Physical listening/volume check and automatic DP route/hotplug selection
  remain.


- **ACIO downstream-router discovery (2026-12-26)**: extended
  `bsp_acio_scan_topology()` with a bounded BFS over root/downstream
  `child_route` links (up to 4 routers, 8 child ports each), reading each
  child's `TB_CFG_SWITCH` header/capabilities and `TB_CFG_PORT`/PHY state via
  the host-router control channel; `bsp_acio_poll_hotplug()` logs discovered
  routers/ports. Dormant with no USB4/TB device; smoke image MD5
  `1456302a892497320f5f8cfa8978ec90` keeps 5120x2160 DP, sysmonitor, DP audio
  (`300ms` PCM: `reports=17 data_periods=8 data_bytes=57632`) and `m4avtest
  acio` (mode=0, DROM CRC ok) healthy.


- **DP audio long-stream drain fix (2026-12-26)**: `m4soundd`'s `dp` route
  previously used the 3 s drain timeout; a 5 s/960000 B PCM test consumed only
  835584 B before STOP. The DP drain now allows up to 15 s and waits for
  displayd staging plus in-flight periods to empty before teardown. Re-tested
  on image MD5 `591a8c307d6f083c347776844442b372`: `reports=127
  data_periods=118 data_bytes=960128` for the 5 s stream (~5.03 s incl.
  resampler tail), then `WillStop/Stop/Unprepare/Close` succeeded.


- **ACIO downstream port hotplug tracking (2026-12-26)**: `bsp_acio_poll_hotplug()`
  now snapshots downstream router ports keyed by `port_route` (router route +
  port) and logs appeared/link transitions on subsequent polls; state is reset
  in `bsp_acio_stop()`. Smoke image MD5
  `077e521847798ab79354b7cb00bb3f36` keeps 5120x2160 display, sysmonitor, DP
  audio (`reports=20 data_periods=8 data_bytes=57632` for 300 ms PCM) and
  `m4avtest acio` (mode=0, DROM CRC ok) healthy; physical USB4/TB validation
  remains hardware-gated.


- **ACIO TMU/Time1 metadata discovery (2026-12-26)**: `bsp_acio` now parses
  each switch's TMU capability (`cap_tmu + 0/3`: UCAP, freq window, TS packet
  interval) and each port's `TB_PORT_CAP_TIME1` (`TMU_ADP_CS_3/8/9`: UDM and
  replenish/dirswitch fields) for both root and downstream routers, surfaced
  in the topology struct and initial logs. Smoke image MD5
  `0b4f57023fb155e6af1459813325150c`: 5120x2160 display, sysmonitor, 300 ms DP
  audio (`reports=17 data_periods=8 data_bytes=57632`) and `m4avtest acio`
  (mode=0, DROM CRC ok) all pass. Remaining: real USB4/TB device traversal,
  TMU mode programming and tunnel/path setup.


- **DP software volume (2026-12-26)**: `/tmp/m4soundd.volume` now also scales
  the `dp` route's S16LE output in `emit_out()` (read on open and refreshed
  every 200 ms, reset to 100 on close). Verified on image MD5
  `23d8b8ecbce6a771c079d4c8848c711c` with volume=50: 300 ms DP PCM completed
  (`reports=17 data_periods=8 data_bytes=57632`), 5120x2160 display,
  sysmonitor and `m4avtest acio` regressions pass.


- **USB4 router operation / downstream DROM (2026-12-26)**: added
  `bsp_acio_usb4_switch_op()` (native `ROUTER_CS_9/25/26` protocol with 500 ms
  OV poll and ONS/status handling), chunked `bsp_acio_usb4_drom_read()` and
  `bsp_acio_usb4_drom_info()` reusing the DROM CRC8/CRC32C parser; downstream
  routers discovered via `child_route` now read and log their DROM
  UID/vendor/device. Smoke image MD5
  `1fb3caf8c011a3f999ac6f0b90a6de0a`: 5120x2160 display, sysmonitor, 300 ms
  DP audio (`reports=16 data_periods=8 data_bytes=57632`) and `m4avtest acio`
  healthy (USB4/TB path dormant without hardware).


- **DP audio open retry/service reprobe (2026-12-26)**: `DP_AUDIO_CMD_OPEN`
  now invokes `dcp_audio_probe()` under the DCP lock (no-op when already
  bound), and `dcp_audio_stream_open_prepare()` retries Open/Prepare up to
  5×200 ms while the firmware is replacing an audio service instance. Smoke
  image MD5 `9d21b16ced22de4d00dbf3d9668f6dd2`: 5120x2160 display, sysmonitor,
  300 ms DP audio (`reports=17 data_periods=8 data_bytes=57632`) and
  `m4avtest acio` pass.


- **m4soundd `auto` route (2026-12-26)**: `/tmp/m4soundd.route=auto`
  selects headphone `cout` when the jack is plugged, otherwise tries the DP
  audio path and falls back to internal `spkr` if DP open fails. Smoke image
  MD5 `3635402539d40b6062eeae8b9fd81527`: `auto` selected `dp 48000` for a
  300 ms PCM test (`reports=17 data_periods=8 data_bytes=57632`) and closed
  cleanly; 5120x2160 display/sysmonitor regressions pass.


- **ACIO port link attributes (2026-12-26)**: `bsp_acio_port_info` now decodes
  `LANE_ADP_CS_0/1` (supported/target/current width, speed code, link speed
  Gbps, generation, bonded flag) for root and downstream router ports and logs
  them. Smoke image MD5 `351cbd0a6025ca5471ffa015314131f3`: auto route 300 ms
  PCM (`reports=17 data_periods=8 data_bytes=57632`), 5120x2160 display,
  sysmonitor and `m4avtest acio` pass.


- **ACIO dual-link pairing and lane bonding helpers (2026-12-26)**:
  adjacent `TB_TYPE_PORT` ports are paired as dual links (`dual_port/link_nr`),
  and `bsp_acio_port_lane_bonding_enable/disable()` program target link width
  (dual/single) and the LB bit in `LANE_ADP_CS_1` following Linux semantics
  with rollback on failure. Smoke image MD5
  `8d438a708c59b4212fc9b7e76f9100e3`: auto route 300 ms PCM (`dp 48000`,
  `reports=17 data_periods=8 data_bytes=57632`), 5120x2160 display,
  sysmonitor and `m4avtest acio` pass; real device bonding remains
  hardware-gated.


- **ACIO TMU mode inference (2026-12-26)**: `bsp_acio_switch_info.tmu_mode`
  is derived per Linux `tmu_mode_init()` from USB4 major version, upstream
  port Time1 EUDM/UDM and TMU rate (OFF/LOWRES/HIFI_UNI/HIFI_BI/
  MEDRES_ENHANCED_UNI) and logged for root/downstream routers. Smoke image MD5
  `4b294188737f20a9b633ae84522f33b3`: auto route 300 ms PCM (`dp 48000`,
  `reports=17 data_periods=8 data_bytes=57632`), 5120x2160 display,
  sysmonitor and `m4avtest acio` pass.


- **T8132 ACIO host-router bring-up (2026-12-26)**: fixed the T8132 start
  sequence against Linux `apple_cio_t8132_hw` (`lstx_after_boot`, `skip_run`):
  leave `M3_CTRL` untouched before RTKit boot, write `LSTX_CTRL_ENABLE` (0x2)
  after RTKit boot, and require strict `M3_STAT` readiness (`CODE_VALID` logged
  as firmware assert code, or `STATE == 1`). After NHI ring0 control init,
  enumerate the host router like `tb_switch_configure()`: read the 5-dword
  switch header, set `ROUTER_CS_3.enabled` (`BIT31`) and write
  `ROUTER_CS_1..4` with `plug_events_delay=0xff` and CMUV (0x10 for USB4 major
  1, 0x20 for major >=2), then unlock ports and write VSE cable-info. Without
  this port-space config reads timed out even though switch-space reads worked.
  Added diagnostic `bsp_acio_start_forced()` and displayd command `0x1005`
  (`/bin/m4avtest acioforce <port> <usb4>`), which configures ATCPHY in USB4
  mode, force-starts ACIO with cable-info `0x1`, and scans topology. Real
  hardware verified on Back-middle (ACIO0/ATC0) and Back-left (ACIO1/ATC1):
  RTKit v12, `M3_STAT=0x01000000`, NHI `hop_count=12`, 24 DART streams, ring0
  control channel, host switch `05ac:200e tbver=0x20`, cable-info and
  topology (`max_port=7`, ports: 2× TB_TYPE_PORT, PCIe down, USB3 down, 2× DP
  IN, NHI), followed by clean `bsp_acio_stop()` when displayd sees the idle
  port is not in USB4/TBT mode. Final image MD5
  `351b8400c0f2a64629532a23af4ad28d`; 5120x2160 desktop and safe
  `m4avtest acio` regressions pass. Real USB4/Thunderbolt device traversal and
  the software connection manager/tunnel path remain hardware-gated.
