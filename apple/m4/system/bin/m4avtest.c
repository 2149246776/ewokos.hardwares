#include <bsp/bsp_cs42l84.h>
#include <bsp/bsp_tas2764.h>
#include <bsp/bsp_usbpd.h>
#include <bsp/bsp_aop.h>
#include <bsp/bsp_usbc.h>
#include <bsp/bsp_acio.h>
#include <bsp/bsp_nvme.h>
#include <bsp/bsp_dart.h>
#include <bsp/bsp_eth.h>
#include <bsp/bsp_nvme.h>
#include <ewoksys/dma.h>
#include <ewoksys/syscall.h>
#include <ewoksys/sys.h>
#include <ewoksys/vdevice.h>
#include <ewoksys/vfs.h>
#include <ewoksys/proto.h>
#include <ewoksys/kernel_tic.h>
#include <fcntl.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <g2dclient/g2dclient.h>
#include <graph/graph.h>
#include <graph/graph_ex.h>
#include <graph/graph_g2d.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <apple_m4_platform.h>
#include "avd_h264.h"

static int test_aop(void) {
    const uint64_t AOP_VA = 0x5e040000ULL;
    const uint64_t ASC_VA = 0x5e240000ULL;
    const uint64_t DART_VA = 0x5e260000ULL;
    if (syscall3(SYS_MEM_MAP, AOP_VA, 0x390c00000ULL, 0x1e0000) != AOP_VA ||
        syscall3(SYS_MEM_MAP, ASC_VA, 0x390600000ULL, 0x9000) != ASC_VA ||
        syscall3(SYS_MEM_MAP, DART_VA, 0x390f00000ULL, 0x4000) != DART_VA) {
        printf("aop: mmap failed\n");
        return 1;
    }
    volatile uint8_t* aop = (volatile uint8_t*)AOP_VA;
    volatile uint8_t* asc = (volatile uint8_t*)ASC_VA;
    volatile uint8_t* dart = (volatile uint8_t*)DART_VA;
    uint32_t off = *(volatile uint32_t*)(aop + 0x22c);
    uint32_t size = *(volatile uint32_t*)(aop + 0x230);
    printf("aop: bootargs off=%x size=%x\n", off, size);
    if (off < 0x1e0000 && size && size <= 0x400 && off + size <= 0x1e0000) {
        for (uint32_t i = 0; i < size; i += 16) {
            printf("  %04x:", off + i);
            for (uint32_t j = 0; j < 16 && i + j < size; j++)
                printf(" %02x", aop[off + i + j]);
            printf("\n");
        }
        uint32_t idx = 0;
        while (idx + 8 <= size) {
            uint32_t key, len;
            memcpy(&key, (const void*)(aop + off + idx), 4);
            memcpy(&len, (const void*)(aop + off + idx + 4), 4);
            if (len > size - idx - 8)
                break;
            char k[5] = { 0 };
            memcpy(k, &key, 4);
            printf("  arg '%s' len=%u data", k, len);
            for (uint32_t j = 0; j < len && j < 8; j++)
                printf(" %02x", aop[off + idx + 8 + j]);
            printf("\n");
            idx += 8 + len;
        }
    }
    uint32_t cpuctl = *(volatile uint32_t*)(asc + 0x44);
    uint32_t a2i = *(volatile uint32_t*)(asc + 0x8110);
    uint32_t i2a = *(volatile uint32_t*)(asc + 0x8114);
    printf("aop: asc cpu_ctl=%08x a2i=%08x i2a=%08x\n", cpuctl, a2i, i2a);
    printf("aop: dart protect=%08x ttbr0=%08x tcr0=%08x en0=%08x\n",
            *(volatile uint32_t*)(dart + 0x200),
            *(volatile uint32_t*)(dart + 0x1400),
            *(volatile uint32_t*)(dart + 0x1000),
            *(volatile uint32_t*)(dart + 0xc00));
    int r = bsp_aop_probe();
    printf("aop: bsp_aop_probe rc=%d stage=%d\n", r, bsp_aop_last_stage());
    return r ? 1 : 0;
}

static int test_audio(void) {
    printf("m4avtest: audio init\n");
    bsp_cs42l84_info_t ci;
    int rc = bsp_cs42l84_init(&ci);
    printf("cs42l84: rc=%d devid=%05x rev=%02x plugged=%u hs=%d ready=%d\n",
            rc, ci.devid, ci.revid, ci.plugged, bsp_cs42l84_hs_type(), ci.ready);
    bsp_tas2764_info_t ti;
    int rt = bsp_tas2764_init(&ti);
    uint8_t fl[6] = {0};
    int fr = bsp_tas2764_read_faults(fl);
    int clr = bsp_tas2764_clear_faults();
    printf("tas2764: rc=%d pwr=%02x temp=%02x ready=%d faults(%d)=%02x,%02x,%02x,%02x,%02x,%02x clear=%d\n",
            rt, ti.pwr_ctrl, ti.rev, ti.ready, fr,
            fl[0], fl[1], fl[2], fl[3], fl[4], fl[5], clr);
    if (rt == 0) {
        uint8_t t0 = 0, t1 = 0, t2 = 0, t4 = 0, t5 = 0, t6 = 0;
        int cfgr = bsp_tas2764_configure_48k();
        (void)bsp_tas2764_read(0x08, &t0);
        (void)bsp_tas2764_read(0x09, &t1);
        (void)bsp_tas2764_read(0x0a, &t2);
        (void)bsp_tas2764_read(0x0d, &t4);
        (void)bsp_tas2764_read(0x0e, &t5);
        (void)bsp_tas2764_read(0x0f, &t6);
        printf("tas2764: cfg48=%d tdm0=%02x tdm1=%02x tdm2=%02x tdm4=%02x tdm5=%02x tdm6=%02x\n",
                cfgr, t0, t1, t2, t4, t5, t6);
    }
    return (rc == 0 && rt == 0) ? 0 : 1;
}

static int test_pd(void) {
    printf("m4avtest: usb-pd init\n");
    int ri = bsp_usbpd_init();
    if (ri != 0) {
        printf("usbpd: spmi init failed %d\n", ri);
        return 1;
    }
    int bad = 0;
    for (int i = 0; i < BSP_USBPD_PORTS; i++) {
        bsp_usbpd_port_t p;
        int r = bsp_usbpd_probe(i, &p);
        if (r != 0) {
            printf("usbpd[%d] %-12s probe rc=%d\n",
                    i, bsp_usbpd_port_label(i), r);
            bad++;
            continue;
        }
        printf("usbpd[%d] %-12s usid=%02x mode=%c%c%c%c vid=%08x\n",
                i, p.label, p.usid,
                p.mode[0] ? p.mode[0] : '?', p.mode[1] ? p.mode[1] : '?',
                p.mode[2] ? p.mode[2] : '?', p.mode[3] ? p.mode[3] : '?',
                p.vid);
        printf("  status=%08x plug=%u flip=%u pr=%s dr=%s vconn=%u cc=%u vbus=%u hostp=%u oc=%u hv=%u lv=%u\n",
                p.status,
                (unsigned)(p.status & 1u),
                (unsigned)((p.status >> 4) & 1u),
                (p.status & (1u << 5)) ? "source" : "sink",
                (p.status & (1u << 6)) ? "host" : "device",
                (unsigned)((p.status >> 7) & 1u),
                (unsigned)BSP_USBPD_STATUS_CC_STATE(p.status),
                (unsigned)BSP_USBPD_STATUS_VBUS_STATE(p.status),
                (unsigned)BSP_USBPD_STATUS_HOST_PRESENT(p.status),
                (unsigned)((p.status & BSP_USBPD_STATUS_OVERCURRENT) != 0),
                (unsigned)((p.status & BSP_USBPD_STATUS_HIGH_VOLTAGE) != 0),
                (unsigned)((p.status & BSP_USBPD_STATUS_LOW_VOLTAGE) != 0));
        printf("  dprx=%08x dptx=%08x dpcfg=%08x dpmode=%08x\n",
                p.dp_status_rx, p.dp_status_tx, p.dp_configure, p.dp_mode_data);
        printf("  pwr=%04x conn=%u srcsnk=%u opmode=%u pdport=%u pd=%02x sp=%02x\n",
                p.power_status,
                (unsigned)BSP_USBPD_POWER_CONNECTION(p.power_status),
                (unsigned)BSP_USBPD_POWER_SOURCESINK(p.power_status),
                (unsigned)BSP_USBPD_POWER_PWROPMODE(p.power_status),
                (unsigned)BSP_USBPD_PD_PORT_TYPE(p.pd_status),
                p.pd_status, p.system_power_state);
        printf("  data=%08x dp=%u pin=%u hpd=%u usb2=%u usb3=%u dr_dev=%u actlink=%u tbt=%u usb4=%u pwr_mis=%u\n",
                p.data_status,
                (unsigned)((p.data_status & BSP_USBPD_DATA_DP) != 0),
                (unsigned)BSP_USBPD_DP_PIN_ASSIGN(p.data_status),
                (unsigned)((p.data_status & BSP_USBPD_DATA_HPD_LEVEL) != 0),
                (unsigned)((p.data_status & BSP_USBPD_DATA_USB2) != 0),
                (unsigned)((p.data_status & BSP_USBPD_DATA_USB3) != 0),
                (unsigned)((p.data_status & BSP_USBPD_DATA_USB_DATA_ROLE) != 0),
                (unsigned)((p.data_status & BSP_USBPD_DATA_ACTIVE_LINK_TRAIN) != 0),
                (unsigned)((p.data_status & BSP_USBPD_DATA_TBT) != 0),
                (unsigned)((p.data_status & BSP_USBPD_DATA_USB4) != 0),
                (unsigned)((p.data_status & BSP_USBPD_DATA_POWER_MISMATCH) != 0));
        printf("  version=%08x\n", p.fw_version);
        if (p.status & 1u) {
            unsigned pdo_mv = ((p.pdo >> 10) & 0x3ffu) * 50u;
            unsigned pdo_ma = (p.pdo & 0x3ffu) * 10u;
            printf("  contract rdo=%08x pdo=%08x (%umV/%umA) dp_status=%02x mode_data=%08x\n",
                    p.rdo, p.pdo, pdo_mv, pdo_ma, p.dp_status, p.dp_mode_data);
            printf("  partner id=%08x cert=%08x prod=%08x vdo=%08x,%08x,%08x\n",
                    p.partner_id_header, p.partner_cert_stat, p.partner_product,
                    p.partner_vdo[0], p.partner_vdo[1], p.partner_vdo[2]);
        }
        if (p.data_status & BSP_USBPD_DATA_TBT)
            printf("  tbt_mode=%02x tbt_enter=%04x tbt_device=%04x tbt_attn=%08x\n",
                    p.tbt_mode_status, p.tbt_enter_vdo, p.tbt_device_mode,
                    p.tbt_attention_vdo);
        printf("  usb4_status=%02x usb4_eudo=%08x\n",
                p.usb4_mode_status, p.usb4_eudo);
    }
    return bad ? 1 : 0;
}

static int test_rate96(void) {
    bsp_cs42l84_info_t ci;
    int rc = bsp_cs42l84_init(&ci);
    printf("rate96: cs42l84=%d\n", rc);
    int r = bsp_aop_probe();
    printf("rate96: aop probe rc=%d\n", r);
    if (r)
        return 1;
    r = bsp_aop_audio_stream_open_rate(0, 96000);
    printf("rate96: stream open 96k rc=%d period=%u frame=%u\n", r,
            bsp_aop_audio_stream_period_bytes(), bsp_aop_audio_stream_frame_bytes());
    if (r)
        return 1;
    int reports = 0;
    for (int i = 0; i < 30; i++) {
        usleep(10000);
        int n = bsp_aop_audio_stream_service();
        if (n > 0)
            reports += n;
    }
    printf("rate96: reports=%d\n", reports);
    bsp_aop_audio_stream_close();
    r = bsp_aop_audio_stream_open_rate(0, 48000);
    printf("rate96: reopen 48k rc=%d\n", r);
    if (r)
        return 1;
    reports = 0;
    for (int i = 0; i < 20; i++) {
        usleep(10000);
        int n = bsp_aop_audio_stream_service();
        if (n > 0)
            reports += n;
    }
    printf("rate96: 48k reports=%d\n", reports);
    bsp_aop_audio_stream_close();
    r = bsp_aop_capture_stream_open();
    printf("rate96: capture open rc=%d\n", r);
    if (r)
        return 1;
    int creports = 0;
    for (int i = 0; i < 15; i++) {
        usleep(10000);
        uint8_t* pp = NULL;
        if (bsp_aop_capture_stream_pop(&pp) >= 0 && pp)
            creports++;
    }
    printf("rate96: capture reports=%d\n", creports);
    bsp_aop_capture_stream_close();
    return 0;
}

static int test_play(int use_spkr, int ms) {
    bsp_cs42l84_info_t ci;
    int rc = bsp_cs42l84_init(&ci);
    bsp_tas2764_info_t ti;
    int rt = bsp_tas2764_init(&ti);
    printf("play: codecs cs42l84=%d tas2764=%d\n", rc, rt);
    int r = bsp_aop_probe();
    printf("play: aop probe rc=%d stage=%d\n", r, bsp_aop_last_stage());
    if (r)
        return 1;
    int p = bsp_aop_play_tone(use_spkr, (uint32_t)ms);
    printf("play: %s tone rc=%d\n", use_spkr ? "speaker" : "headphone", p);
    return p ? 1 : 0;
}

static int test_acio(void) {    printf("m4avtest: acio status (safe query only)\n");
    for (int i = 0; i < BSP_USBPD_PORTS; i++) {
        int mode = bsp_acio_probe_mode(i);
        int sr = bsp_acio_start(i, 0);
        printf("acio[%d] %-12s mode=%d start_phy_not_ready_rc=%d\n",
                i, bsp_usbpd_port_label(i), mode, sr);
        struct bsp_acio_drom_info di;
        int dr = bsp_acio_drom_parse(i, &di);
        if (dr == 0) {
            printf("acio[%d] drom uid=%016llx rev=%u crc8=%u crc32=%u "
                    "vendor=\"%s\" device=\"%s\" ports=%u max_port=%u\n",
                    i, (unsigned long long)di.uid, di.revision,
                    di.crc8_ok, di.crc32_ok, di.vendor, di.device,
                    di.port_entries, di.max_port_index);
        } else {
            printf("acio[%d] drom parse rc=%d\n", i, dr);
        }
    }
    return 0;
}

static int test_acio_force(int port, int usb4) {
    proto_t in, out;
    PF->init(&in);
    PF->addi(&in, port);
    PF->addi(&in, usb4);
    PF->init(&out);
    int r = dev_cntl("/dev/disp0", 0x1005, &in, &out);
    int arc = proto_read_int(&out);
    int src = proto_read_int(&out);
    int trc = proto_read_int(&out);
    int vid = proto_read_int(&out);
    int did = proto_read_int(&out);
    int max_port = proto_read_int(&out);
    int up_port = proto_read_int(&out);
    int tbver = proto_read_int(&out);
    int route = proto_read_int(&out);
    int ports = proto_read_int(&out);
    int routers = proto_read_int(&out);
    PF->clear(&in);
    PF->clear(&out);
    printf("acioforce: port=%d usb4=%d rpc=%d atc=%d start=%d topo=%d "
            "vid=%04x did=%04x max_port=%d up=%d tbver=%d route=%08x "
            "ports=%d routers=%d\n",
            port, usb4, r, arc, src, trc, vid & 0xffff, did & 0xffff,
            max_port, up_port, tbver, route, ports, routers);
    return (r == 0 && arc == 0 && src == 0) ? 0 : 1;
}

static int test_smp(void) {
    const uint64_t SCRATCH_VA = 0x5e720000ULL;
    if (syscall3(SYS_MEM_MAP, SCRATCH_VA, (ewokos_addr_t)APPLE_M4_SCRATCH_PHYS,
            (ewokos_addr_t)APPLE_M4_SCRATCH_SIZE) != SCRATCH_VA) {
        printf("smp: scratch map failed\n");
        return 1;
    }
    volatile apple_m4_scratch_t* s =
            (volatile apple_m4_scratch_t*)(uintptr_t)SCRATCH_VA;
    volatile uint32_t* probe = (volatile uint32_t*)
            ((volatile uint8_t*)s + 0xF00);
    volatile uint64_t* probe64 = (volatile uint64_t*)((uint8_t*)probe + 8);
    printf("smp: magic=%08x cpus=%u boot_stage=%u probe=%08x "
            "mpidr=%llx cel=%llx bcid=%llx\n",
            s->smp_magic, s->smp_cpu_count, s->smp_boot_stage, *probe,
            (unsigned long long)probe64[0],
            (unsigned long long)probe64[1],
            (unsigned long long)probe64[2]);
    for (uint32_t i = 0; i < APPLE_M4_MAX_CPUS; i++) {
        printf("smp_cpu[%u] mpidr=%llx rel=%llx\n", i,
                (unsigned long long)s->smp_cpu_mpidr[i],
                (unsigned long long)s->smp_cpu_release[i]);
    }
    for (uint32_t i = 0; i < APPLE_M4_MAX_CPUS; i++) {
        printf("smp_core[%u] stage=%u active=%u start=%u slot=%llx->%llx\n", i,
                s->smp_ap_stage[i], s->smp_ap_active[i],
                s->smp_start_state[i],
                (unsigned long long)s->smp_slot_before[i],
                (unsigned long long)s->smp_slot_after[i]);
    }
    if (s->smp_prev_valid) {
        printf("smp_prev: boot_stage=%u\n", s->smp_prev_boot_stage);
        for (uint32_t i = 0; i < APPLE_M4_MAX_CPUS; i++) {
            printf("smp_prev_core[%u] stage=%u active=%u start=%u "
                    "slot=%llx->%llx\n", i,
                    s->smp_prev_ap_stage[i], s->smp_prev_ap_active[i],
                    s->smp_prev_start_state[i],
                    (unsigned long long)s->smp_prev_slot_before[i],
                    (unsigned long long)s->smp_prev_slot_after[i]);
        }
    }
    return s->smp_magic == APPLE_M4_SMP_SCRATCH_MAGIC ? 0 : 1;
}

static int nvme_verify_buf(const uint8_t* buf, uint32_t bytes, uint32_t seed) {
    for(uint32_t i = 0; i < bytes; i++) {
        uint8_t want = (uint8_t)((i * 31u + seed) ^ (i >> 8));
        if(buf[i] != want) {
            printf("nvme: mismatch off=%u got=%02x want=%02x\n",
                    i, buf[i], want);
            return -1;
        }
    }
    return 0;
}

static void nvme_fill_buf(uint8_t* buf, uint32_t bytes, uint32_t seed) {
    for(uint32_t i = 0; i < bytes; i++)
        buf[i] = (uint8_t)((i * 31u + seed) ^ (i >> 8));
}

static int test_nvme_zc(void) {
    if(bsp_nvme_init() != 0) {
        printf("nvme: init failed stage=%d\n", bsp_nvme_last_init_stage());
        return 1;
    }
    uint32_t bs = bsp_nvme_get_block_size();
    uint64_t blocks = bsp_nvme_get_block_count();
    uint32_t caps = bsp_nvme_caps();
    printf("nvme: ready bs=%u blocks=%llu caps=%08x\n", bs,
            (unsigned long long)blocks, caps);
    {
        char pbuf[192];
        bsp_nvme_power_report(pbuf, sizeof(pbuf));
        printf("%s", pbuf);
    }
    {
        char sbuf[512];
        bsp_nvme_smart_report(sbuf, sizeof(sbuf));
        printf("%s", sbuf);
    }
    if(bs == 0 || caps == 0) {
        printf("nvme: no zero-copy caps\n");
        return 1;
    }
    const uint32_t max_blocks = 240;
    const uint64_t test_lba = 57870584ULL; /* ESP free tail scratch area */
    if(blocks <= test_lba + max_blocks) {
        printf("nvme: disk too small\n");
        return 1;
    }
    uint32_t cap_bytes = max_blocks * bs;
    ewokos_addr_t va_w = dma_alloc_cached(cap_bytes);
    ewokos_addr_t va_r = dma_alloc_cached(cap_bytes);
    if(va_w == 0 || va_r == 0) {
        printf("nvme: dma_alloc_cached(%u) failed\n", cap_bytes);
        return 1;
    }
    uint8_t* w = (uint8_t*)(uintptr_t)va_w;
    uint8_t* r = (uint8_t*)(uintptr_t)va_r;
    uint64_t pa_w = dma_phy_addr(va_w);
    uint64_t pa_r = dma_phy_addr(va_r);
    int rc = 0;
    const uint32_t sizes[] = { 1, 2, 3, 16, 240 };
    nvme_fill_buf(w, cap_bytes, 0x5au);
    sys_cache_op(w, cap_bytes, SYS_CACHE_OP_CLEAN);
    if(bsp_nvme_write_phys(test_lba, w, pa_w, max_blocks) !=
            (int32_t)max_blocks) {
        printf("nvme: write_phys failed\n");
        rc = 1;
    }
    for(uint32_t k = 0; rc == 0 && k < sizeof(sizes)/sizeof(sizes[0]); k++) {
        uint32_t n = sizes[k];
        uint32_t bytes = n * bs;
        nvme_fill_buf(w, bytes, 0x100u + n);
        sys_cache_op(w, bytes, SYS_CACHE_OP_CLEAN);
        if(bsp_nvme_write_phys(test_lba, w, pa_w, n) != (int32_t)n) {
            printf("nvme: write_phys n=%u failed\n", n);
            rc = 1;
            break;
        }
        /* Dirty the destination cache lines with a sentinel, then let the
         * device overwrite them. */
        memset(r, 0xaa, bytes);
        sys_cache_op(r, bytes, SYS_CACHE_OP_CLEAN_INVAL);
        if(bsp_nvme_read_phys(test_lba, r, pa_r, n) != (int32_t)n) {
            printf("nvme: read_phys n=%u failed\n", n);
            rc = 1;
            break;
        }
        if(nvme_verify_buf(r, bytes, 0x100u + n) != 0) {
            printf("nvme: verify n=%u failed\n", n);
            rc = 1;
            break;
        }
        printf("nvme: zc n=%u ok\n", n);
    }
    /* Virtual-buffered path regression (bounce/PRP list path). */
    if(rc == 0) {
        uint8_t* v = (uint8_t*)malloc(3u * bs);
        if(v == NULL) {
            printf("nvme: malloc failed\n");
            rc = 1;
        }
        else {
            nvme_fill_buf(v, 3u * bs, 0x300u);
            if(bsp_nvme_write(test_lba, v, 3) != 3) {
                printf("nvme: virtual write failed\n");
                rc = 1;
            }
            else {
                memset(v, 0x55, 3u * bs);
                if(bsp_nvme_read(test_lba, v, 3) != 3) {
                    printf("nvme: virtual read failed\n");
                    rc = 1;
                }
                else if(nvme_verify_buf(v, 3u * bs, 0x300u) != 0) {
                    printf("nvme: virtual verify failed\n");
                    rc = 1;
                }
                else
                    printf("nvme: virtual path ok\n");
            }
            free(v);
        }
    }
    /* Scattered physical read (multiple disjoint extents). */
    if(rc == 0) {
        uint32_t opages[] = { 0, 1, 4 };
        uint32_t oblocks[] = { 1, 2, 3 };
        uint32_t rpages[] = { 0, 3, 7 };
        bsp_nvme_sg_t segs[3];
        uint64_t lba = test_lba;
        for(uint32_t i = 0; i < 3; i++) {
            uint32_t bytes = oblocks[i] * bs;
            uint32_t seed = 0x200u + i;
            nvme_fill_buf(w + opages[i] * bs, bytes, seed);
            sys_cache_op(w + opages[i] * bs, bytes, SYS_CACHE_OP_CLEAN);
            if(bsp_nvme_write_phys(lba, w + opages[i] * bs,
                        pa_w + (uint64_t)opages[i] * bs, oblocks[i]) !=
                    (int32_t)oblocks[i]) {
                printf("nvme: sg write %u failed\n", i);
                rc = 1;
                break;
            }
            memset(r + rpages[i] * bs, 0xaa, bytes);
            sys_cache_op(r + rpages[i] * bs, bytes,
                    SYS_CACHE_OP_CLEAN_INVAL);
            segs[i].start_lba = lba;
            segs[i].buf_phys = pa_r + (uint64_t)rpages[i] * bs;
            segs[i].bytes = bytes;
            lba += oblocks[i];
        }
        if(rc == 0) {
            uint32_t total = (1u + 2u + 3u) * bs;
            if(bsp_nvme_read_sg(segs, 3) != (int32_t)total) {
                printf("nvme: read_sg failed\n");
                rc = 1;
            }
            else {
                for(uint32_t i = 0; i < 3; i++) {
                    if(nvme_verify_buf(r + rpages[i] * bs,
                                oblocks[i] * bs, 0x200u + i) != 0) {
                        printf("nvme: sg verify %u failed\n", i);
                        rc = 1;
                        break;
                    }
                }
                if(rc == 0)
                    printf("nvme: read_sg ok\n");
            }
        }
    }
    /* Restore the free-tail scratch blocks to zero. */
    memset(w, 0, cap_bytes);
    sys_cache_op(w, cap_bytes, SYS_CACHE_OP_CLEAN);
    (void)bsp_nvme_write_phys(test_lba, w, pa_w, max_blocks);
    bsp_nvme_flush();
    dma_free(va_w);
    dma_free(va_r);
    return rc;
}

static int test_usbc(void) {
    bsp_usbpd_port_t p[BSP_USBPD_PORTS];
    memset(p, 0, sizeof(p));
    if (bsp_usbpd_init() != 0) {
        printf("usbc: pd init failed\n");
        return 1;
    }
    int hosts = 0;
    for (int i = 0; i < BSP_USBPD_PORTS; i++) {
        if (bsp_usbpd_probe(i, &p[i]) != 0) {
            printf("usbc: pd probe %d failed\n", i);
            continue;
        }
        int plug = (p[i].status & BSP_USBPD_STATUS_PLUG) != 0;
        int flip = (p[i].status & BSP_USBPD_STATUS_FLIP) != 0;
        int host = (p[i].status & BSP_USBPD_STATUS_DATAROLE) != 0;
        printf("usbc: %s status=%08x plug=%d flip=%d host=%d dp=%d usb4=%d\n",
                p[i].label, p[i].status, plug, flip, host,
                (p[i].data_status & BSP_USBPD_DATA_DP) != 0,
                (p[i].data_status & BSP_USBPD_DATA_USB4) != 0);
        if (plug && host) {
            int r = bsp_usbc_prepare(i, flip);
            printf("usbc: prepare %s flip=%d rc=%d dwc3=%08x xhci_cap=%08x\n",
                    p[i].label, flip, r, bsp_usbc_dwc3_id(i),
                    bsp_usbc_xhci_cap(i));
            hosts++;
        }
    }
    if (!hosts) {
        int r = bsp_usbc_prepare(0, 0);
        printf("usbc: no attached host; ATC0 bringup rc=%d dwc3=%08x xhci_cap=%08x\n",
                r, bsp_usbc_dwc3_id(0), bsp_usbc_xhci_cap(0));
        if (r)
            return 1;
    }
    return 0;
}

#define AVD_CTRL_PHYS   0x3a1100000ULL
#define AVD_CTRL_SIZE   0x10000u
#define AVD_CODE_PHYS   0x3a1080000ULL
#define AVD_CODE_SIZE   0x14000u
#define AVD_SRAM_PHYS   0x3a1094000ULL
#define AVD_SRAM_SIZE   0x14000u
#define AVD_PIODMA_PHYS 0x3a1070000ULL
#define AVD_PIODMA_SIZE 0x4000u
#define AVD_MBOX_PHYS   0x3a10a8000ULL
#define AVD_MBOX_SIZE   0x4000u
#define PMGR_PHYS       0x380700000ULL
#define PMGR_SIZE       0x14000u

static int test_avd_boot(void) {
    uint64_t PMGR_VA = 0x5e500000ULL, PIODMA_VA = 0x5e540000ULL,
             CODE_VA = 0x5e580000ULL, SRAM_VA = 0x5e5c0000ULL,
             MBOX_VA = 0x5e600000ULL, CTRL_VA = 0x5e640000ULL;
    if (syscall3(SYS_MEM_MAP, PMGR_VA, PMGR_PHYS, PMGR_SIZE) != PMGR_VA ||
        syscall3(SYS_MEM_MAP, PIODMA_VA, AVD_PIODMA_PHYS, AVD_PIODMA_SIZE) != PIODMA_VA ||
        syscall3(SYS_MEM_MAP, CODE_VA, AVD_CODE_PHYS, AVD_CODE_SIZE) != CODE_VA ||
        syscall3(SYS_MEM_MAP, SRAM_VA, AVD_SRAM_PHYS, AVD_SRAM_SIZE) != SRAM_VA ||
        syscall3(SYS_MEM_MAP, MBOX_VA, AVD_MBOX_PHYS, AVD_MBOX_SIZE) != MBOX_VA ||
        syscall3(SYS_MEM_MAP, CTRL_VA, AVD_CTRL_PHYS, AVD_CTRL_SIZE) != CTRL_VA) {
        printf("avd: mmap failed\n");
        return 1;
    }
    volatile uint32_t* pmgr = (volatile uint32_t*)(uintptr_t)PMGR_VA;
    volatile uint32_t* piodma = (volatile uint32_t*)(uintptr_t)PIODMA_VA;
    volatile uint32_t* code = (volatile uint32_t*)(uintptr_t)CODE_VA;
    volatile uint32_t* mbox = (volatile uint32_t*)(uintptr_t)MBOX_VA;
    volatile uint32_t* ctrl = (volatile uint32_t*)(uintptr_t)CTRL_VA;
    uintptr_t reg = (uintptr_t)pmgr + 0x580;
    uint32_t before = *(volatile uint32_t*)reg;
    uint32_t v = before;
    v &= ~(0xfu | (0xfu << 4) | (1u << 9) | (1u << 8) | (1u << 28));
    v |= 0xfu;
    *(volatile uint32_t*)reg = v;
    for (int i = 0; i < 2000; i++) {
        if (((*(volatile uint32_t*)reg >> 4) & 0xf) == 0xf)
            break;
        usleep(10);
    }
    printf("avd: pmgr avd_sys 0x%08x -> 0x%08x ctrl=%08x\n",
            before, *(volatile uint32_t*)reg, ctrl[0]);

    int fd = open("/usr/lib/firmware/apple/avd-fw-v5-t1.bin", O_RDONLY);
    if (fd < 0) {
        printf("avd: firmware open failed\n");
        return 1;
    }
    static uint32_t fwbuf[AVD_CODE_SIZE / 4];
    int n = (int)read(fd, fwbuf, sizeof(fwbuf));
    close(fd);
    printf("avd: firmware read %d bytes\n", n);
    if (n <= 0)
        return 1;
    for (int i = 0; i < n / 4; i++)
        code[i] = fwbuf[i];
    __asm__ volatile("dsb sy" ::: "memory");

    piodma[0x24 / 4] = (uint32_t)(AVD_SRAM_PHYS >> 4);
    mbox[0x5c / 4] = 1u;
    mbox[0x48 / 4] = 1u << 3;
    mbox[0x08 / 4] = 1u;
    __asm__ volatile("dsb sy" ::: "memory");
    uint32_t flag = 0;
    for (int i = 0; i < 1000; i++) {
        flag = mbox[0x90 / 4];
        if (flag == 1u)
            break;
        usleep(10);
    }
    printf("avd: boot flag0=%08x mbox_status=%08x irq_clr=%08x\n",
            flag, mbox[0x5c / 4], mbox[0x4c / 4]);
    if (flag != 1u)
        return 1;

    uint64_t DART_VA = 0x5e680000ULL;
    if (syscall3(SYS_MEM_MAP, DART_VA, 0x3a1020000ULL, 0x4000u) == DART_VA) {
        volatile uint32_t* dr = (volatile uint32_t*)(uintptr_t)DART_VA;
        printf("avd: dart params %08x %08x %08x %08x protect=%08x\n",
                dr[0], dr[1], dr[2], dr[3], dr[0x200 / 4]);
    }
    bsp_dart_hw_t dart;
    memset(&dart, 0, sizeof(dart));
    if (bsp_dart_hw_init(&dart, DART_VA, 0x3a1020000ULL, 0) != 0) {
        printf("avd: dart hw init failed\n");
        return 1;
    }
    printf("avd: dart ias=%u oas=%u streams=%u top=0x%llx\n",
            dart.ias, dart.oas, dart.num_streams,
            (unsigned long long)dart.pt.top_phys);
    if (bsp_dart_hw_activate(&dart) != 0) {
        printf("avd: dart activate failed protect=%08x\n", dart.regs[0x200 / 4]);
        return 1;
    }
    /* Stream 1 shares the page table with the decode stream 0. */
    uint32_t ttbr = 1u | (uint32_t)((dart.pt.top_phys >> 14) << 2);
    dart.regs[0x1400 / 4 + 1] = ttbr;
    dart.regs[0x1000 / 4 + 1] = 1u | (1u << 3);
    dart.regs[0xc00 / 4] |= (1u << 1);
    dart.regs[0x80 / 4] = (1u << 8) | (1u << 15) | 1u;
    __asm__ volatile("dsb sy" ::: "memory");
    ewokos_addr_t dva = dma_alloc(0x10000);
    ewokos_addr_t dpa = dva ? dma_phy_addr(dva) : 0;
    printf("avd: dart dma va=0x%lx pa=0x%lx\n",
            (unsigned long)dva, (unsigned long)dpa);
    uint64_t iova = 0x10000000ULL;
    int mr = (dpa != 0) ? bsp_dart_hw_map(&dart, iova, (uint64_t)dpa, 0x10000) : -1;
    dart.regs[0x80 / 4] = (1u << 8) | (1u << 15) | 1u;
    uint64_t lpa = 0;
    int lr = bsp_dart_pt_lookup(&dart.pt, iova, &lpa);
    printf("avd: dart map rc=%d lookup rc=%d pa=0x%llx want=0x%lx\n",
            mr, lr, (unsigned long long)lpa, (unsigned long)dpa);
    if (dva)
        dma_free(dva);
    return (mr == 0 && lr == 0) ? 0 : 1;
}

struct test_pcm_config {
    int bit_depth;
    int rate;
    int channels;
    int period_size;
    int period_count;
    int start_threshold;
    int stop_threshold;
};

static int pcm_cntl(const char* name, int cmd, void* data, int size) {
    proto_t in, out;
    PF->init(&in);
    if (data && size > 0)
        PF->add(&in, data, size);
    PF->init(&out);
    int r = dev_cntl(name, cmd, &in, &out);
    int val = -1;
    if (r == 0)
        val = proto_read_int(&out);
    PF->clear(&in);
    PF->clear(&out);
    return r == 0 ? val : r;
}

static int test_pcm(int rate, int bits, int ms) {
    const char* dev = "/dev/sound0";
    int fd = open(dev, O_RDWR);
    if (fd < 0) {
        printf("pcm: open %s failed\n", dev);
        return 1;
    }
    struct test_pcm_config cfg = {
        .bit_depth = bits, .rate = rate, .channels = 2,
        .period_size = 2048, .period_count = 4,
        .start_threshold = 2048, .stop_threshold = 0,
    };
    int r = pcm_cntl(dev, 0xF0, &cfg, sizeof(cfg));
    printf("pcm: hw %dHz %dbit rc=%d\n", rate, bits, r);
    if (r != 0) {
        close(fd);
        return 1;
    }
    r = pcm_cntl(dev, 0xF2, NULL, 0);
    printf("pcm: prepare rc=%d\n", r);

    const int frame_bytes = 2 * (bits / 8);
    if (ms <= 0)
        ms = 500;
    const int frames = (int)(((long)rate * ms) / 1000);
    const int total = frames * frame_bytes;
    uint8_t* pcm = malloc(total);
    if (!pcm) {
        close(fd);
        return 1;
    }
    for (int i = 0; i < frames; i++) {
        double v = __builtin_sin(2.0 * 3.14159265358979323846 * 440.0 * i / (double)rate) * 0.25;
        if (bits == 16) {
            int16_t s = (int16_t)(v * 32767.0);
            memcpy(pcm + i * frame_bytes, &s, 2);
            memcpy(pcm + i * frame_bytes + 2, &s, 2);
        } else if (bits == 24) {
            int32_t s = (int32_t)(v * 8388607.0);
            for (int c = 0; c < 2; c++) {
                uint8_t* p = pcm + i * frame_bytes + c * 3;
                p[0] = (uint8_t)(s & 0xff);
                p[1] = (uint8_t)((s >> 8) & 0xff);
                p[2] = (uint8_t)((s >> 16) & 0xff);
            }
        } else {
            int32_t s = (int32_t)(v * 2147483647.0);
            memcpy(pcm + i * frame_bytes, &s, 4);
            memcpy(pcm + i * frame_bytes + 4, &s, 4);
        }
    }
    int off = 0, retry = 0;
    while (off < total) {
        int avail = pcm_cntl(dev, 0xF3, NULL, 0);
        if (avail <= 0) {
            usleep(2000);
            if (++retry > 1000)
                break;
            continue;
        }
        int chunk = total - off;
        if (chunk > 8192)
            chunk = 8192;
        if (chunk > avail)
            chunk = avail;
        chunk -= chunk % frame_bytes;
        if (chunk <= 0) {
            usleep(1000);
            continue;
        }
        int w = write(fd, pcm + off, chunk);
        if (w < 0) {
            usleep(1000);
            continue;
        }
        off += w;
        printf("pcm: wrote %d avail was %d (total %d)\n", w, avail, off);
    }
    close(fd); /* soundd drains the queued output before closing */
    free(pcm);
    printf("pcm: done wrote=%d/%d\n", off, total);
    return off == total ? 0 : 1;
}

static int test_micread(int rate, int bits, int ch) {
    const char* dev = "/dev/sound0";
    int fd = open(dev, O_RDONLY);
    if (fd < 0) {
        printf("mic: open %s failed\n", dev);
        return 1;
    }
    struct test_pcm_config cfg = {
        .bit_depth = bits, .rate = rate, .channels = ch,
        .period_size = 2048, .period_count = 4,
        .start_threshold = 2048, .stop_threshold = 0,
    };
    int r = pcm_cntl(dev, 0xF0, &cfg, sizeof(cfg));
    printf("mic: hw %dHz %dbit %dch rc=%d\n", rate, bits, ch, r);
    if (r != 0) {
        close(fd);
        return 1;
    }
    r = pcm_cntl(dev, 0xF2, NULL, 0);
    printf("mic: prepare rc=%d\n", r);
    int total = 0;
    uint8_t buf[4096];
    uint64_t start = 0, now = 0;
    kernel_tic_nsec(&start);
    for (;;) {
        kernel_tic_nsec(&now);
        if (now - start >= 400000000ULL)
            break;
        int n = read(fd, buf, sizeof(buf));
        if (n > 0)
            total += n;
    }
    kernel_tic_nsec(&now);
    printf("mic: read %d bytes in %llums\n", total,
            (unsigned long long)((now - start) / 1000000ULL));
    close(fd);
    return total > 0 ? 0 : 1;
}

static int test_g2d_scaled_blt(void) {
    enum { SW = 64, SH = 48, DW = 32, DH = 24 };
    uint32_t ssz = SW * SH * 4u, dsz = DW * DH * 4u;
    int sid = shmget(IPC_PRIVATE, (int)ssz, 0666 | IPC_CREAT);
    int did = shmget(IPC_PRIVATE, (int)dsz, 0666 | IPC_CREAT);
    if (sid <= 0 || did <= 0) {
        printf("g2dscale: shmget failed sid=%d did=%d\n", sid, did);
        return 1;
    }
    uint32_t* src = (uint32_t*)shmat(sid, 0, 0);
    uint32_t* dst = (uint32_t*)shmat(did, 0, 0);
    if (src == (void*)-1 || dst == (void*)-1) {
        printf("g2dscale: shmat failed\n");
        return 1;
    }
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++)
            src[y * SW + x] = 0xff000000u | ((uint32_t)y << 16) |
                    ((uint32_t)x << 8) | 0x5au;
    for (uint32_t i = 0; i < DW * DH; i++)
        dst[i] = 0;
    const int sx0 = 8, sy0 = 6, sw = 40, sh = 30;
    const int dx0 = 4, dy0 = 3, dw = 20, dh = 15;
    g2d_blit_req_t req;
    g2d_blit_req_init(&req,
            g2d_canvas(did, dsz, DW, DH),
            g2d_canvas(sid, ssz, SW, SH),
            g2d_rect(sx0, sy0, sw, sh),
            g2d_rect(dx0, dy0, dw, dh),
            0xff);
    int rc = g2d_blit(&req);
    if (rc != 0) {
        printf("g2dscale: g2d_blit rc=%d\n", rc);
        shmdt(src); shmdt(dst);
        return 1;
    }
    uint32_t pu = (dw > 1) ? (uint32_t)((((int64_t)(sw - 1) << 15) + dw - 2) / (dw - 1)) : 0u;
    uint32_t pv = (dh > 1) ? (uint32_t)((((int64_t)(sh - 1) << 15) + dh - 2) / (dh - 1)) : 0u;
    int bad = 0;
    for (int y = 0; y < DH; y++) {
        for (int x = 0; x < DW; x++) {
            uint32_t want = 0;
            if (x >= dx0 && x < dx0 + dw && y >= dy0 && y < dy0 + dh) {
                int ux = (int)(((uint64_t)(x - dx0) * pu) >> 15);
                int uy = (int)(((uint64_t)(y - dy0) * pv) >> 15);
                want = src[(sy0 + uy) * SW + (sx0 + ux)];
            }
            if (dst[y * DW + x] != want) {
                if (bad < 4)
                    printf("g2dscale: mismatch at %d,%d got=%08x want=%08x\n",
                            x, y, dst[y * DW + x], want);
                bad++;
            }
        }
    }
    printf("g2dscale: rc=%d bad=%d\n", rc, bad);
    shmdt(src); shmdt(dst);
    return bad != 0;
}


static uint32_t g2d_div255(uint32_t x) {
    return (x + 1u + (x >> 8)) >> 8;
}

static uint32_t g2d_blend_pixel(uint32_t d, uint32_t s, uint32_t ea) {
    if (ea == 0)
        return d;
    uint32_t da = (d >> 24) & 0xffu;
    if (da == 0)
        return (ea << 24) | (s & 0x00ffffffu);
    uint32_t inv = 255u - ea;
    uint32_t oa = da + g2d_div255((255u - da) * ea);
    uint32_t r = g2d_div255(((s >> 16) & 0xffu) * ea + ((d >> 16) & 0xffu) * inv);
    uint32_t g = g2d_div255(((s >> 8) & 0xffu) * ea + ((d >> 8) & 0xffu) * inv);
    uint32_t b = g2d_div255((s & 0xffu) * ea + (d & 0xffu) * inv);
    return (oa << 24) | (r << 16) | (g << 8) | b;
}

static int g2d_test_shm(uint32_t w, uint32_t h, uint32_t** buf, int* id) {
    uint32_t sz = w * h * 4u;
    *id = shmget(IPC_PRIVATE, (int)sz, 0666 | IPC_CREAT);
    if (*id <= 0)
        return -1;
    *buf = (uint32_t*)shmat(*id, 0, 0);
    if (*buf == (void*)-1) {
        shmctl(*id, IPC_RMID, 0);
        return -1;
    }
    return 0;
}

static void g2d_test_free(int id, uint32_t* buf) {
    if (buf && buf != (void*)-1)
        shmdt(buf);
    if (id > 0)
        shmctl(id, IPC_RMID, 0);
}

static int test_g2d_scale_alpha(void) {
    enum { SW = 64, SH = 48, DW = 32, DH = 24 };
    uint32_t *src, *dst;
    int sid, did;
    if (g2d_test_shm(SW, SH, &src, &sid) || g2d_test_shm(DW, DH, &dst, &did))
        return 1;
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++) {
            uint32_t a = (uint32_t)((x * 7 + y * 13) & 0xff);
            src[y * SW + x] = (a << 24) | ((uint32_t)(y * 5) << 16) |
                    ((uint32_t)(x * 3) << 8) | 0x5au;
        }
    for (int i = 0; i < DW * DH; i++)
        dst[i] = 0xff102030u;
    const int sx0 = 8, sy0 = 6, sw = 40, sh = 30;
    const int dx0 = 4, dy0 = 3, dw = 20, dh = 15;
    const uint32_t alpha = 0x80u;
    g2d_blit_req_t req;
    g2d_blit_req_init_ex(&req,
            g2d_canvas(did, DW * DH * 4, DW, DH),
            g2d_canvas(sid, SW * SH * 4, SW, SH),
            g2d_rect(sx0, sy0, sw, sh),
            g2d_rect(dx0, dy0, dw, dh),
            (uint8_t)alpha, G2D_ROTATE_0);
    int rc = g2d_blit_alpha(&req);
    if (rc != 0) {
        printf("g2dsa: rc=%d\n", rc);
        g2d_test_free(sid, src); g2d_test_free(did, dst);
        return 1;
    }
    uint32_t pu = (dw > 1) ? (uint32_t)((((int64_t)(sw - 1) << 15) + dw - 2) / (dw - 1)) : 0u;
    uint32_t pv = (dh > 1) ? (uint32_t)((((int64_t)(sh - 1) << 15) + dh - 2) / (dh - 1)) : 0u;
    int bad = 0;
    for (int y = 0; y < DH; y++) {
        for (int x = 0; x < DW; x++) {
            uint32_t want = 0xff102030u;
            if (x >= dx0 && x < dx0 + dw && y >= dy0 && y < dy0 + dh) {
                uint32_t ux = (uint32_t)(((uint64_t)(x - dx0) * pu) >> 15);
                uint32_t uy = (uint32_t)(((uint64_t)(y - dy0) * pv) >> 15);
                uint32_t c = src[(sy0 + (int)uy) * SW + sx0 + (int)ux];
                uint32_t ea = (((c >> 24) & 0xffu) * alpha) >> 8;
                want = g2d_blend_pixel(0xff102030u, c, ea);
            }
            if (dst[y * DW + x] != want) {
                if (bad < 4)
                    printf("g2dsa: mismatch %d,%d got=%08x want=%08x\n",
                            x, y, dst[y * DW + x], want);
                bad++;
            }
        }
    }
    printf("g2dsa: rc=%d bad=%d\n", rc, bad);
    g2d_test_free(sid, src); g2d_test_free(did, dst);
    return bad != 0;
}

static int test_g2d_rotate(void) {
    enum { SW = 48, SH = 32 };
    uint32_t *src;
    int sid;
    if (g2d_test_shm(SW, SH, &src, &sid))
        return 1;
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++)
            src[y * SW + x] = 0xff000000u | ((uint32_t)y << 16) |
                    ((uint32_t)x << 8) | 0x3cu;
    int bad = 0;
    const int degs[3] = { 90, 180, 270 };
    for (int di = 0; di < 3; di++) {
        int deg = degs[di];
        int dw = (deg == 90 || deg == 270) ? SH : SW;
        int dh = (deg == 90 || deg == 270) ? SW : SH;
        uint32_t* dst;
        int did;
        if (g2d_test_shm(dw, dh, &dst, &did))
            return 1;
        memset(dst, 0, dw * dh * 4);
        g2d_rotate_req_t req;
        g2d_rotate_req_init(&req, g2d_canvas(sid, SW * SH * 4, SW, SH),
                g2d_canvas(did, dw * dh * 4, dw, dh), deg);
        int rc = g2d_rotate(&req);
        if (rc != 0) {
            printf("g2drot: deg=%d rc=%d\n", deg, rc);
            bad++;
        } else {
            for (int y = 0; y < dh; y++) {
                for (int x = 0; x < dw; x++) {
                    int sx, sy;
                    if (deg == 90) { sx = y; sy = SH - 1 - x; }
                    else if (deg == 180) { sx = SW - 1 - x; sy = SH - 1 - y; }
                    else { sx = SW - 1 - y; sy = x; }
                    uint32_t want = src[sy * SW + sx];
                    if (dst[y * dw + x] != want) {
                        if (bad < 4)
                            printf("g2drot: deg=%d mismatch %d,%d got=%08x want=%08x\n",
                                    deg, x, y, dst[y * dw + x], want);
                        bad++;
                    }
                }
            }
        }
        g2d_test_free(did, dst);
    }
    /* arbitrary 45-degree rotation structural check */
    {
        const int fp = 11585;
        int dw = (int)(((uint64_t)(SW + SH) * fp + (1u << 14) - 1) >> 14);
        int dh = dw;
        uint32_t* dst;
        int did;
        if (g2d_test_shm(dw, dh, &dst, &did))
            return 1;
        memset(dst, 0, dw * dh * 4);
        g2d_rotate_req_t req;
        g2d_rotate_req_init(&req, g2d_canvas(sid, SW * SH * 4, SW, SH),
                g2d_canvas(did, dw * dh * 4, dw, dh), 45);
        int rc = g2d_rotate(&req);
        if (rc != 0) {
            printf("g2drot: 45 rc=%d\n", rc);
            bad++;
        } else if (dst[0] != 0 || dst[dw * dh - 1] != 0 ||
                dst[(dh / 2) * dw + dw / 2] == 0) {
            printf("g2drot: 45 structural fail tl=%08x br=%08x mid=%08x\n",
                    dst[0], dst[dw * dh - 1], dst[(dh / 2) * dw + dw / 2]);
            bad++;
        }
        g2d_test_free(did, dst);
    }
    /* rotate straight into a raw w30r destination */
    {
        const uint32_t DSTW = 32, DSTH = 32;
        uint32_t* out = (uint32_t*)dma_alloc(0x4000);
        if (!out) {
            printf("g2drot: dma_alloc failed\n");
            bad++;
        } else {
            ewokos_addr_t out_phy = dma_phy_addr((ewokos_addr_t)out);
            memset(out, 0, 0x4000);
            const int sx0 = 4, sy0 = 2, sw = 24, sh = 16, dx0 = 3, dy0 = 4;
            g2d_rotate_to_phy_req_t req;
            g2d_rotate_to_phy_req_init(&req,
                    g2d_canvas(sid, SW * SH * 4, SW, SH),
                    g2d_rect(sx0, sy0, sw, sh),
                    out_phy, 0x4000, DSTW, DSTH, DSTW * 4,
                    dx0, dy0, 90);
            int rc = g2d_rotate_to_phy(&req);
            if (rc != 0) {
                printf("g2drot: to_phy rc=%d\n", rc);
                bad++;
            } else {
                for (uint32_t y = 0; y < DSTH; y++) {
                    for (uint32_t x = 0; x < DSTW; x++) {
                        uint32_t want = 0;
                        if ((int)x >= dx0 && (int)x < dx0 + sh &&
                                (int)y >= dy0 && (int)y < dy0 + sw) {
                            int lx = (int)x - dx0;
                            int ly = (int)y - dy0;
                            /* clockwise 90: dest(lx,ly) = crop(ly, sh-1-lx) */
                            uint32_t c = src[(sy0 + (sh - 1 - lx)) * SW +
                                    (sx0 + ly)];
                            uint32_t r = (c & 0x00ff0000u) << 6;
                            uint32_t g = (c & 0x0000ff00u) << 4;
                            uint32_t b = (c & 0x000000ffu) << 2;
                            want = r | g | b;
                        }
                        if (out[y * DSTW + x] != want) {
                            if (bad < 4)
                                printf("g2drot: to_phy mismatch %u,%u got=%08x want=%08x\n",
                                        x, y, out[y * DSTW + x], want);
                            bad++;
                        }
                    }
                }
            }
        }
    }
    printf("g2drot: bad=%d\n", bad);
    g2d_test_free(sid, src);
    return bad != 0;
}

static int test_g2d_triangle(void) {
    enum { W = 64, H = 48 };
    uint32_t* dst;
    int did;
    if (g2d_test_shm(W, H, &dst, &did))
        return 1;
    int bad = 0;
    const int coords[2][6] = {
        { -5, 10, 50, 4, 20, 40 },
        { 10, 5, 60, 12, 30, 45 }
    };
    const uint32_t colors[2] = { 0xff336699u, 0x8033cc66u };
    for (int ci = 0; ci < 2; ci++) {
        for (int i = 0; i < W * H; i++)
            dst[i] = 0xff101820u;
        uint32_t* ref = (uint32_t*)malloc(W * H * 4u);
        if (!ref)
            return 1;
        memcpy(ref, dst, W * H * 4u);
        int x0 = coords[ci][0], y0 = coords[ci][1];
        int x1 = coords[ci][2], y1 = coords[ci][3];
        int x2 = coords[ci][4], y2 = coords[ci][5];
        int t;
        if (y0 > y1) { t=x0;x0=x1;x1=t; t=y0;y0=y1;y1=t; }
        if (y0 > y2) { t=x0;x0=x2;x2=t; t=y0;y0=y2;y2=t; }
        if (y1 > y2) { t=x1;x1=x2;x2=t; t=y1;y1=y2;y2=t; }
        double s01 = (y1 > y0) ? (double)(x1 - x0) / (double)(y1 - y0) : 0.0;
        double s02 = (double)(x2 - x0) / (double)(y2 - y0);
        double s12 = (y2 > y1) ? (double)(x2 - x1) / (double)(y2 - y1) : 0.0;
        uint32_t color = colors[ci];
        uint32_t a = (color >> 24) & 0xffu;
        for (int y = (y0 < 0 ? 0 : y0); y <= (y2 >= H ? H - 1 : y2); y++) {
            double xl;
            if (y == y0 && y1 == y0) xl = (double)x1;
            else if (y <= y1) xl = (double)x0 + s01 * (double)(y - y0);
            else xl = (double)x1 + s12 * (double)(y - y1);
            double xr = (double)x0 + s02 * (double)(y - y0);
            if (xl > xr) { double tt = xl; xl = xr; xr = tt; }
            int xs = (xl >= 0.0) ? (int)(xl + 0.5) : (int)(xl - 0.5);
            int xe = (xr >= 0.0) ? (int)(xr + 0.5) : (int)(xr - 0.5);
            if (xs < 0) xs = 0;
            if (xe >= W) xe = W - 1;
            for (int x = xs; x <= xe; x++)
                ref[y * W + x] = (a == 0xffu) ? color :
                        g2d_blend_pixel(ref[y * W + x], color, a);
        }
        g2d_triangle_req_t req;
        g2d_triangle_req_init(&req, g2d_canvas(did, W * H * 4, W, H),
                coords[ci][0], coords[ci][1], coords[ci][2], coords[ci][3],
                coords[ci][4], coords[ci][5], color);
        int rc = g2d_fill_triangle(&req);
        if (rc != 0) {
            printf("g2dtri: case=%d rc=%d\n", ci, rc);
            bad++;
        } else {
            for (int i = 0; i < W * H; i++) {
                if (dst[i] != ref[i]) {
                    if (bad < 6)
                        printf("g2dtri: case=%d mismatch at %d,%d got=%08x want=%08x\n",
                                ci, i % W, i / W, dst[i], ref[i]);
                    bad++;
                }
            }
        }
        free(ref);
    }
    printf("g2dtri: bad=%d\n", bad);
    g2d_test_free(did, dst);
    return bad != 0;
}

static void g2d_gauss_ref_stage(uint32_t* img, uint32_t* tmp, int w, int h, int radius) {
    static const uint32_t wk[5][9] = {
        {0},
        {6980, 51576, 6980},
        {3571, 16004, 26386, 16004, 3571},
        {2401, 7293, 14205, 17738, 14205, 7293, 2401},
        {1811, 4344, 8115, 11808, 13380, 11808, 8115, 4344, 1811}
    };
    int n = 2 * radius + 1;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint32_t sb = 0, sg = 0, sr = 0, sa = 0;
            for (int t = 0; t < n; t++) {
                int xx = x + t - radius;
                if (xx < 0) xx = 0;
                if (xx >= w) xx = w - 1;
                uint32_t p = img[y * w + xx];
                uint32_t wv = wk[radius][t];
                sb += (p & 0xffu) * wv;
                sg += ((p >> 8) & 0xffu) * wv;
                sr += ((p >> 16) & 0xffu) * wv;
                sa += ((p >> 24) & 0xffu) * wv;
            }
            tmp[y * w + x] = (((sa + 32768u) >> 16) << 24) |
                    (((sr + 32768u) >> 16) << 16) |
                    (((sg + 32768u) >> 16) << 8) |
                    ((sb + 32768u) >> 16);
        }
    }
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint32_t sb = 0, sg = 0, sr = 0, sa = 0;
            for (int t = 0; t < n; t++) {
                int yy = y + t - radius;
                if (yy < 0) yy = 0;
                if (yy >= h) yy = h - 1;
                uint32_t p = tmp[yy * w + x];
                uint32_t wv = wk[radius][t];
                sb += (p & 0xffu) * wv;
                sg += ((p >> 8) & 0xffu) * wv;
                sr += ((p >> 16) & 0xffu) * wv;
                sa += ((p >> 24) & 0xffu) * wv;
            }
            img[y * w + x] = (((sa + 32768u) >> 16) << 24) |
                    (((sr + 32768u) >> 16) << 16) |
                    (((sg + 32768u) >> 16) << 8) |
                    ((sb + 32768u) >> 16);
        }
    }
}

static int test_g2d_blur(void) {
    enum { W = 32, H = 24 };
    uint32_t *dst, *tmp;
    int did, tid;
    if (g2d_test_shm(W, H, &dst, &did) || g2d_test_shm(W, H, &tmp, &tid))
        return 1;
    uint32_t* ref = (uint32_t*)malloc(W * H * 4u);
    uint32_t* scratch = (uint32_t*)malloc(W * H * 4u);
    if (!ref || !scratch)
        return 1;
    int bad = 0;
    const int radii[4] = { 1, 2, 4, 6 };
    for (int ri = 0; ri < 4; ri++) {
        int radius = radii[ri];
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                dst[y * W + x] = 0xff000000u |
                        (((uint32_t)(x * 7 + y * 11) & 0xff) << 16) |
                        (((uint32_t)(x * 3 + y * 5) & 0xff) << 8) |
                        ((uint32_t)((x ^ (y * 3)) & 0xff));
        memcpy(ref, dst, W * H * 4u);
        if (radius <= 4) {
            g2d_gauss_ref_stage(ref, scratch, W, H, radius);
        } else if (radius == 6) {
            g2d_gauss_ref_stage(ref, scratch, W, H, 4);
            g2d_gauss_ref_stage(ref, scratch, W, H, 4);
            g2d_gauss_ref_stage(ref, scratch, W, H, 2);
        }
        g2d_gaussian_blur_req_t req;
        g2d_gaussian_blur_req_init(&req,
                g2d_canvas(did, W * H * 4, W, H),
                g2d_canvas(tid, W * H * 4, W, H),
                g2d_rect(0, 0, W, H), radius);
        int rc = g2d_gaussian_blur(&req);
        if (rc != 0) {
            printf("g2dblur: r=%d rc=%d\n", radius, rc);
            bad++;
            continue;
        }
        int mism = 0;
        for (int i = 0; i < W * H; i++) {
            if (dst[i] != ref[i]) {
                if (mism < 3)
                    printf("g2dblur: r=%d mismatch %d,%d got=%08x want=%08x\n",
                            radius, i % W, i / W, dst[i], ref[i]);
                mism++;
            }
        }
        printf("g2dblur: r=%d mism=%d\n", radius, mism);
        bad += mism;
    }
    printf("g2dblur: bad=%d\n", bad);
    free(ref); free(scratch);
    g2d_test_free(did, dst); g2d_test_free(tid, tmp);
    return bad != 0;
}

static void g2d_gauss_ref_rect(const uint32_t* src, int sw,
        int rx, int ry, int rw, int rh, int radius, uint32_t* out) {
    uint32_t* img = (uint32_t*)malloc((size_t)rw * rh * 4u);
    uint32_t* tmp = (uint32_t*)malloc((size_t)rw * rh * 4u);
    if (img == NULL || tmp == NULL) {
        free(img); free(tmp);
        for (int i = 0; i < rw * rh; i++)
            out[i] = 0xdeadbeefu;
        return;
    }
    for (int y = 0; y < rh; y++)
        memcpy(img + (size_t)y * rw, src + (size_t)(ry + y) * sw + rx,
                (size_t)rw * 4u);
    int stages[32], ns = 0, rem = radius * radius, k;
    while (rem > 0) {
        k = 4;
        while (k * k > rem) k--;
        while (rem - k * k > 0 && k < 4) k++;
        while (k * k > rem) k--;
        stages[ns++] = k;
        rem -= k * k;
    }
    for (int st = 0; st < ns; st++)
        g2d_gauss_ref_stage(img, tmp, rw, rh, stages[st]);
    memcpy(out, img, (size_t)rw * rh * 4u);
    free(img); free(tmp);
}

static void g2d_blur_stats_snap(uint32_t* gpu, uint32_t* drv,
        uint32_t* rect, uint32_t* tmp, uint32_t* canvas) {
    uint32_t ns = 0;
    graph_g2d_blur_stats(gpu, &ns, canvas, rect, tmp, drv);
}

static int test_graph_blur_rect(const char* name, int W, int H,
        int rx, int ry, int rw, int rh, int radius) {
    graph_t* g = graph_new_shm(W, H);
    if (g == NULL || g->buffer == NULL) {
        printf("graphblur %s: alloc %dx%d failed\n", name, W, H);
        if (g != NULL) graph_free(g);
        return 1;
    }
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            g->buffer[(size_t)y * W + x] = 0xff000000u |
                    (((uint32_t)(x * 7 + y * 11) & 0xff) << 16) |
                    (((uint32_t)(x * 3 + y * 5) & 0xff) << 8) |
                    ((uint32_t)((x ^ (y * 3)) & 0xff));
    uint32_t* ref = (uint32_t*)malloc((size_t)rw * rh * 4u);
    if (ref == NULL) { graph_free(g); return 1; }
    g2d_gauss_ref_rect(g->buffer, W, rx, ry, rw, rh, radius, ref);
    uint32_t g0, d0, rc0, t0, c0;
    g2d_blur_stats_snap(&g0, &d0, &rc0, &t0, &c0);
    graph_gaussian_blur(g, rx, ry, rw, rh, radius);
    uint32_t g1, d1, rc1, t1, c1;
    g2d_blur_stats_snap(&g1, &d1, &rc1, &t1, &c1);
    int mism = 0, first = -1;
    for (int y = 0; y < rh; y++) {
        for (int x = 0; x < rw; x++) {
            uint32_t got = g->buffer[(size_t)(ry + y) * W + rx + x];
            uint32_t want = ref[(size_t)y * rw + x];
            if (got != want) {
                if (first < 0) first = y * rw + x;
                mism++;
            }
        }
    }
    int gpu = g1 != g0, drv = d1 != d0;
    printf("graphblur %s %dx%d rect %d,%d %dx%d r=%d mism=%d gpu=%d drv=%d\n",
            name, W, H, rx, ry, rw, rh, radius, mism, gpu, drv);
    if (first >= 0)
        printf("graphblur %s first mismatch %d,%d got=%08x want=%08x\n",
                name, first % rw, first / rw,
                g->buffer[(size_t)(ry + first / rw) * W + rx + first % rw],
                ref[first]);
    free(ref);
    graph_free(g);
    return mism != 0 || !gpu || drv;
}

static int test_graph_blur_uniform(const char* name, int W, int H, int radius) {
    graph_t* g = graph_new_shm(W, H);
    if (g == NULL || g->buffer == NULL) {
        printf("graphblur %s: alloc %dx%d failed\n", name, W, H);
        if (g != NULL) graph_free(g);
        return 1;
    }
    const uint32_t want = 0xff336699u;
    size_t n = (size_t)W * H;
    for (size_t i = 0; i < n; i++)
        g->buffer[i] = want;
    uint32_t g0, d0, rc0, t0, c0;
    g2d_blur_stats_snap(&g0, &d0, &rc0, &t0, &c0);
    graph_gaussian_blur(g, 0, 0, W, H, radius);
    uint32_t g1, d1, rc1, t1, c1;
    g2d_blur_stats_snap(&g1, &d1, &rc1, &t1, &c1);
    size_t bad = 0;
    uint32_t first = 0;
    for (size_t i = 0; i < n; i++) {
        if (g->buffer[i] != want) {
            if (bad == 0) first = g->buffer[i];
            bad++;
        }
    }
    int gpu = g1 != g0, drv = d1 != d0;
    printf("graphblur %s uniform %dx%d r=%d bad=%llu first=%08x gpu=%d drv=%d\n",
            name, W, H, radius, (unsigned long long)bad, first, gpu, drv);
    graph_free(g);
    return bad != 0 || !gpu || drv;
}

static int test_graph_blur_alias(void) {
    enum { N = 18, W = 160, H = 120 };
    graph_t* gs[N];
    uint32_t colors[N];
    int bad = 0;
    memset(gs, 0, sizeof(gs));
    for (int i = 0; i < N; i++) {
        gs[i] = graph_new_shm(W, H);
        if (gs[i] == NULL || gs[i]->buffer == NULL) {
            printf("graphblur alias: alloc %d failed\n", i);
            bad = 1;
            break;
        }
        colors[i] = 0xff000000u | ((uint32_t)((i * 37) & 0xff) << 16) |
                ((uint32_t)((i * 73 + 11) & 0xff) << 8) |
                (uint32_t)((i * 29 + 7) & 0xff);
        for (int p = 0; p < W * H; p++)
            gs[i]->buffer[p] = colors[i];
    }
    if (!bad) {
        uint32_t g0, d0, rc0, t0, c0;
        g2d_blur_stats_snap(&g0, &d0, &rc0, &t0, &c0);
        int mism = 0;
        for (int round = 0; round < 3 && !mism; round++) {
            for (int i = 0; i < N; i++) {
                graph_gaussian_blur(gs[i], 0, 0, W, H, 2);
                for (int p = 0; p < W * H; p++) {
                    if (gs[i]->buffer[p] != colors[i]) {
                        if (mism < 3)
                            printf("graphblur alias: round=%d i=%d p=%d got=%08x want=%08x\n",
                                    round, i, p, gs[i]->buffer[p], colors[i]);
                        mism++;
                        break;
                    }
                }
            }
        }
        uint32_t g1, d1, rc1, t1, c1;
        g2d_blur_stats_snap(&g1, &d1, &rc1, &t1, &c1);
        int calls = N * 3;
        int gpu = (int)(g1 - g0), drv = (int)(d1 - d0);
        printf("graphblur alias: calls=%d mism=%d gpu=%d drv=%d\n",
                calls, mism, gpu, drv);
        if (mism || gpu != calls || drv != 0)
            bad = 1;
    }
    for (int i = 0; i < N; i++)
        if (gs[i] != NULL) graph_free(gs[i]);
    return bad;
}

static int test_graph_blur_tmp_grow(void) {
    static const int dims[4][3] = {
        { 160, 120, 2 }, { 640, 480, 3 }, { 160, 120, 2 }, { 320, 200, 6 }
    };
    uint32_t g0, d0, rc0, t0, c0;
    g2d_blur_stats_snap(&g0, &d0, &rc0, &t0, &c0);
    uint32_t gpu0 = g0, drv0 = d0;
    int bad = 0;
    for (int i = 0; i < 4; i++) {
        int W = dims[i][0], H = dims[i][1], r = dims[i][2];
        graph_t* g = graph_new_shm(W, H);
        if (g == NULL || g->buffer == NULL) {
            printf("graphblur grow: alloc %dx%d failed\n", W, H);
            if (g != NULL) graph_free(g);
            return 1;
        }
        const uint32_t want = 0xff123456u + (uint32_t)i * 0x00101010u;
        for (int p = 0; p < W * H; p++)
            g->buffer[p] = want;
        graph_gaussian_blur(g, 0, 0, W, H, r);
        int mism = 0;
        for (int p = 0; p < W * H; p++)
            if (g->buffer[p] != want) { mism++; break; }
        uint32_t g1, d1, rc1, t1, c1;
        g2d_blur_stats_snap(&g1, &d1, &rc1, &t1, &c1);
        printf("graphblur grow[%d]: %dx%d r=%d mism=%d gpu=%d drv=%d\n",
                i, W, H, r, mism, (int)(g1 - gpu0), (int)(d1 - drv0));
        if (mism || g1 != gpu0 + 1 || d1 != drv0)
            bad = 1;
        gpu0 = g1; drv0 = d1;
        graph_free(g);
    }
    return bad;
}

static int test_g2d_fill_via_req(const char* name, int W, int H, uint32_t color) {
    uint32_t *dst;
    int did;
    if (g2d_test_shm((uint32_t)W, (uint32_t)H, &dst, &did))
        return 1;
    for (int i = 0; i < W * H; i++) dst[i] = 0xffffffffu;
    g2d_fill_req_t req;
    g2d_fill_req_init(&req, g2d_canvas(did, (uint32_t)W * H * 4u,
            (uint32_t)W, (uint32_t)H), g2d_rect(0, 0, W, H), color);
    int rc = g2d_fill_rect(&req);
    uint32_t center = dst[(size_t)(H / 2) * W + W / 2];
    uint32_t corner = dst[0];
    int bad = 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            if (dst[(size_t)y * W + x] != color) bad++;
    printf("fill %s: rc=%d center=%08x corner=%08x bad=%d\n",
            name, rc, center, corner, bad);
    g2d_test_free(did, dst);
    return rc != 0 || bad != 0;
}

static int test_graph_fill_sentinel(void) {
    const int W = 320, H = 200;
    graph_t* g = graph_new_shm(W, H);
    if (g == NULL || g->buffer == NULL) { if (g) graph_free(g); return 1; }
    for (int i = 0; i < W * H; i++) g->buffer[i] = 0xff112233u;
    int rc = graph_fill_g2d(g, 0, 0, W, H, 0xff8888ccu);
    printf("graphfill full: rc=%d p0=%08x mid=%08x\n", rc,
            g->buffer[0], g->buffer[(H/2)*W+W/2]);
    int bad = rc != 0 || g->buffer[0] != 0xff8888ccu ||
            g->buffer[(H/2)*W+W/2] != 0xff8888ccu;
    for (int i = 0; i < W * H; i++) g->buffer[i] = 0xff112233u;
    rc = graph_fill_g2d(g, 5, 7, 160, 120, 0xff445566u);
    printf("graphfill part: rc=%d inside=%08x outside=%08x\n", rc,
            g->buffer[7*W+5], g->buffer[0]);
    bad |= rc != 0 || g->buffer[7*W+5] != 0xff445566u ||
            g->buffer[0] != 0xff112233u;
    /* translucent fill route (fill_alpha shader) */
    for (int i = 0; i < W * H; i++) g->buffer[i] = 0xff112233u;
    rc = graph_fill_g2d(g, 0, 0, W, H, 0x80445566u);
    printf("graphfill alpha: rc=%d p0=%08x\n", rc, g->buffer[0]);
    bad |= rc != 0 || g->buffer[0] == 0xff112233u;
    for (int i = 0; i < W * H; i++) g->buffer[i] = 0xff112233u;
    int cc = graph_clean_g2d(g, 0, 0, W, H, 0xff778899u);
    printf("graphclean full: rc=%d p0=%08x mid=%08x\n", cc,
            g->buffer[0], g->buffer[(H/2)*W+W/2]);
    bad |= cc != 0 || g->buffer[0] != 0xff778899u;
    /* transparent raw clean (graph_clear(g, 0) path): exact word, alpha 0 */
    for (int i = 0; i < W * H; i++) g->buffer[i] = 0xff112233u;
    cc = graph_clean_g2d(g, 7, 9, 160, 120, 0x00000000u);
    int cbad = 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int in = (x >= 7 && x < 167 && y >= 9 && y < 129);
            uint32_t want = in ? 0x00000000u : 0xff112233u;
            if (g->buffer[(size_t)y * W + x] != want) cbad++;
        }
    printf("graphclean alpha0: rc=%d inside=%08x outside=%08x bad=%d\n", cc,
            g->buffer[9 * W + 7], g->buffer[0], cbad);
    bad |= cc != 0 || cbad != 0;
    graph_free(g);
    printf("fill sentinel bad=%d\n", bad);
    return bad != 0;
}

static int test_g2d_fill_ops(void) {
    int bad = 0;
    bad |= test_g2d_fill_via_req("small", 64, 48, 0xff8888ccu);
    bad |= test_g2d_fill_via_req("large", 5120, 2120, 0xff8888ccu);
    bad |= test_graph_fill_sentinel();
    {
        const int W = 320, H = 200;
        graph_t* g = graph_new_shm(W, H);
        if (g == NULL || g->buffer == NULL) {
            if (g != NULL) graph_free(g);
            return 1;
        }
        graph_clear(g, 0xff000000u);
        graph_fill_rect(g, 10, 20, 100, 80, 0xffdddddd);
        int badpx = 0;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                uint32_t want = (x >= 10 && x < 110 && y >= 20 && y < 100) ?
                        0xffddddddu : 0xff000000u;
                if (g->buffer[(size_t)y * W + x] != want) badpx++;
            }
        printf("fill graph: wrong=%d\n", badpx);
        bad |= badpx != 0;
        graph_free(g);
    }
    printf("g2dfill: bad=%d\n", bad);
    return bad;
}

static int test_graph_liquid_glass(void) {
    enum { W = 240, H = 140 };
    graph_t* bg = graph_new_shm(W, H);
    graph_t* g = graph_new_shm(W, H);
    if (bg == NULL || g == NULL || bg->buffer == NULL || g->buffer == NULL) {
        printf("graphblur glass: alloc failed\n");
        if (bg != NULL) graph_free(bg);
        if (g != NULL) graph_free(g);
        return 1;
    }
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            bg->buffer[(size_t)y * W + x] = 0xff000000u |
                    ((uint32_t)(x * 255 / (W - 1)) << 16) |
                    ((uint32_t)(y * 255 / (H - 1)) << 8) | 0x40u;
            g->buffer[(size_t)y * W + x] = 0xff000000u;
        }
    graph_liquid_glass(g, 10, 10, 180, 90, 18, bg);
    uint32_t center = g->buffer[(size_t)(10 + 45) * W + 10 + 90];
    int changed = 0;
    for (int i = 0; i < W * H; i++)
        if (g->buffer[i] != 0xff000000u) changed++;
    printf("graphblur glass: center=%08x changed=%d\n", center, changed);
    int bad = (center == 0xff000000u || center == 0) || changed == 0;
    graph_free(bg);
    graph_free(g);
    return bad;
}

static int test_g2d_blur_direct_partial(void) {
    enum { W = 256, H = 192, RX = 19, RY = 11, RW = 93, RH = 127 };
    uint32_t *dst, *tmp;
    int did, tid;
    if (g2d_test_shm(W, H, &dst, &did) || g2d_test_shm(W, H, &tmp, &tid))
        return 1;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            dst[y * W + x] = 0xff000000u |
                    (((uint32_t)(x * 7 + y * 11) & 0xff) << 16) |
                    (((uint32_t)(x * 3 + y * 5) & 0xff) << 8) |
                    ((uint32_t)((x ^ (y * 3)) & 0xff));
    uint32_t* ref = (uint32_t*)malloc((size_t)RW * RH * 4u);
    if (!ref) { g2d_test_free(did, dst); g2d_test_free(tid, tmp); return 1; }
    g2d_gauss_ref_rect(dst, W, RX, RY, RW, RH, 2, ref);
    g2d_gaussian_blur_req_t req;
    g2d_gaussian_blur_req_init(&req,
            g2d_canvas(did, W * H * 4, W, H),
            g2d_canvas(tid, W * H * 4, W, H),
            g2d_rect(RX, RY, RW, RH), 2);
    int rc = g2d_gaussian_blur(&req);
    int mism = 0;
    if (rc == 0) {
        for (int y = 0; y < RH; y++)
            for (int x = 0; x < RW; x++)
                if (dst[(RY + y) * W + RX + x] != ref[y * RW + x])
                    mism++;
    }
    printf("g2dblur direct partial: rc=%d mism=%d\n", rc, mism);
    free(ref);
    g2d_test_free(did, dst); g2d_test_free(tid, tmp);
    return rc != 0 || mism != 0;
}

static int test_graph_blur_soft(void) {
    enum { W = 320, H = 200 };
    graph_t* g = graph_new(NULL, W, H);
    if (g == NULL || g->buffer == NULL) {
        printf("graphblur soft: alloc failed\n");
        if (g != NULL) graph_free(g);
        return 1;
    }
    const uint32_t want = 0xffabcdefu;
    for (int p = 0; p < W * H; p++)
        g->buffer[p] = want;
    graph_gaussian_blur(g, 0, 0, W, H, 3);
    int bad = 0;
    for (int p = 0; p < W * H; p++)
        if (g->buffer[p] != want) { bad++; }
    printf("graphblur soft: non-shm %dx%d bad=%d first=%08x\n",
            W, H, bad, g->buffer[0]);
    graph_free(g);
    return bad != 0;
}

static int test_g2d_blur_graph(void) {
    int bad = 0;
    bad |= test_graph_blur_rect("full", 320, 200, 0, 0, 320, 200, 2);
    bad |= test_graph_blur_rect("partial", 320, 200, 17, 13, 101, 67, 3);
    bad |= test_graph_blur_rect("partial_r6", 320, 200, 0, 0, 300, 120, 6);
    bad |= test_graph_blur_rect("pitch4k", 5120, 64, 0, 0, 5120, 64, 3);
    bad |= test_graph_blur_rect("pitch4k_partial", 5120, 64, 7, 3, 5100, 50, 2);
    bad |= test_graph_blur_rect("r7", 640, 480, 0, 0, 640, 480, 7);
    bad |= test_graph_blur_rect("unaligned", 321, 200, 0, 0, 321, 200, 2);
    bad |= test_graph_blur_rect("strip_r", 1570, 1170, 1537, 0, 33, 1170, 2);
    bad |= test_graph_blur_rect("strip_b", 1570, 1170, 0, 1137, 1537, 33, 2);
    bad |= test_g2d_blur_direct_partial();
    bad |= test_graph_liquid_glass();
    bad |= test_graph_blur_tmp_grow();
    bad |= test_graph_blur_uniform("hd", 1920, 1080, 3);
    bad |= test_graph_blur_uniform("5k", 5120, 2160, 3);
    bad |= test_graph_blur_alias();
    bad |= test_graph_blur_soft();
    printf("g2dblurx: bad=%d\n", bad);
    return bad;
}

int main(int argc, char** argv) {
    const char* mode = argc > 1 ? argv[1] : "all";
    int r = 0;
    if (!strcmp(mode, "audio") || !strcmp(mode, "all"))
        r |= test_audio();
    if (!strcmp(mode, "pd") || !strcmp(mode, "all"))
        r |= test_pd();
    if (!strcmp(mode, "aop"))
        r |= test_aop();
    if (!strcmp(mode, "usbc"))
        r |= test_usbc();
    if (!strcmp(mode, "acio"))
        r |= test_acio();
    if (!strcmp(mode, "smp"))
        r |= test_smp();
    if (!strcmp(mode, "nvme"))
        r |= test_nvme_zc();
    if (!strcmp(mode, "nvmeshutdown")) {
        if (bsp_nvme_init() != 0) {
            printf("nvme: init failed stage=%d\n", bsp_nvme_last_init_stage());
            r |= 1;
        } else {
            int sr = bsp_nvme_shutdown();
            printf("nvme: shutdown rc=%d last_cc=%08x last_csts=%08x\n",
                    sr, bsp_nvme_last_cc(), bsp_nvme_last_csts());
            r |= sr != 0;
        }
    }
    if (!strcmp(mode, "acioforce")) {
        int port = argc > 2 ? atoi(argv[2]) : 0;
        int usb4 = argc > 3 ? atoi(argv[3]) : 1;
        r |= test_acio_force(port, usb4);
    }
    if (!strcmp(mode, "mic")) {
        int rate = argc > 2 ? atoi(argv[2]) : 48000;
        int bits = argc > 3 ? atoi(argv[3]) : 16;
        int ch = argc > 4 ? atoi(argv[4]) : 1;
        r |= test_micread(rate, bits, ch);
    }
    if (!strcmp(mode, "rate96"))
        r |= test_rate96();
    if (!strcmp(mode, "cap")) {
        int ms = argc > 2 ? atoi(argv[2]) : 300;
        r |= bsp_aop_capture_probe((uint32_t)ms) ? 1 : 0;
    }
    if (!strcmp(mode, "pcm")) {
        int rate = argc > 2 ? atoi(argv[2]) : 48000;
        int bits = argc > 3 ? atoi(argv[3]) : 16;
        int ms = argc > 4 ? atoi(argv[4]) : 500;
        r |= test_pcm(rate, bits, ms);
    }
    if (!strcmp(mode, "g2dscale"))
        r |= test_g2d_scaled_blt();
    if (!strcmp(mode, "g2dsa"))
        r |= test_g2d_scale_alpha();
    if (!strcmp(mode, "g2drot"))
        r |= test_g2d_rotate();
    if (!strcmp(mode, "g2dtri"))
        r |= test_g2d_triangle();
    if (!strcmp(mode, "g2dblur"))
        r |= test_g2d_blur();
    if (!strcmp(mode, "g2dblurx"))
        r |= test_g2d_blur_graph();
    if (!strcmp(mode, "g2dfill"))
        r |= test_g2d_fill_ops();
    if (!strcmp(mode, "eth")) {
        char msg[1024] = {0};
        int er = bsp_eth_loopback_test(msg, sizeof(msg));
        printf("eth: loopback rc=%d %s\n", er, msg);
        r |= er != 0;
    }
    if (!strcmp(mode, "ethinit")) {
        int er = bsp_eth_init();
        char st[512] = {0};
        bsp_eth_stats(st, sizeof(st));
        printf("eth: init rc=%d %s", er, st);
        if (er == -1 && !strstr(st, "not present"))
            r |= 1;
        if (er == 0 && strstr(st, "link=0"))
            r |= 1;
    }
    if (!strcmp(mode, "avd"))
        r |= test_avd_boot();
    if (!strcmp(mode, "avddec")) {
        const char* in = argc > 2 ? argv[2] : "/tmp/h264test.h264";
        const char* out = argc > 3 ? argv[3] : "/tmp/avd_out.yuv";
        int frames = argc > 4 ? atoi(argv[4]) : 0;
        r |= avd_h264_decode_file(in, out, frames) != 0;
    }
    if (!strcmp(mode, "avdh265")) {
        const char* in = argc > 2 ? argv[2] : "/tmp/hevctest.h265";
        const char* out = argc > 3 ? argv[3] : "/tmp/avd_h265_out.yuv";
        int frames = argc > 4 ? atoi(argv[4]) : 0;
        r |= avd_h265_decode_file(in, out, frames) != 0;
    }
    if (!strcmp(mode, "vp9")) {
        const char* in = argc > 2 ? argv[2] : "/tmp/vp9test.ivf";
        const char* out = argc > 3 ? argv[3] : "/tmp/avd_vp9_out.yuv";
        int frames = argc > 4 ? atoi(argv[4]) : 0;
        r |= avd_vp9_decode_file(in, out, frames) != 0;
    }
    if (!strcmp(mode, "play")) {
        int spkr = argc > 2 && !strcmp(argv[2], "spkr");
        int ms = argc > 3 ? atoi(argv[3]) : 300;
        r |= test_play(spkr, ms);
    }
    printf("m4avtest: done rc=%d\n", r);
    return r ? 2 : 0;
}
