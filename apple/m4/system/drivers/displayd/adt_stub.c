/* SPDX-License-Identifier: MIT */
/* Minimal hard-coded Apple M4 (J773g) ADT view for the user-space display
 * driver. Values come from the captured J773g 26.6.2 ADT dump (see docs).
 */
#include "adt.h"
#include "firmware.h"
#include "soc.h"
#include "m4_plat.h"
#include "utils.h"

void* adt = (void*)1;
struct firmware_version os_firmware = { .version = V13_5 };
u32 chip_id = T8132;
int is_mac = 1;

#define N_DCP        1
#define N_DCP_NUB    2
#define N_DART_DCP   3
#define N_MAPPER_DCP 4
#define N_DART_DISP0 5
#define N_MAPPER_DISP0 6
#define N_DPTX_PHY   7
#define N_DP2HDMI    8
#define N_SMC        9
#define N_VRAM       10
#define N_DCPEXT0    11
#define N_DCPEXT0_NUB 12
#define N_DART_DCPEXT0 13
#define N_MAPPER_DCPEXT0 14
#define N_DART_DISPEXT0 15
#define N_MAPPER_DISPEXT0 16
#define N_ATCPHY3    17
#define N_ANS        18
#define N_AOP        19
#define N_AOP_NUB    20
#define N_DART_AOP   21
#define N_MAPPER_AOP 22
#define N_DCPEXT1    23
#define N_DCPEXT1_NUB 24
#define N_DART_DCPEXT1 25
#define N_MAPPER_DCPEXT1 26
#define N_DART_DISPEXT1 27
#define N_MAPPER_DISPEXT1 28
#define N_ATCPHY1    29

static int path_to_node(const char* path) {
    if (!path)
        return -1;
    if (!strcmp(path, "/arm-io/dcp"))
        return N_DCP;
    if (!strcmp(path, "/arm-io/dart-dcp"))
        return N_DART_DCP;
    if (!strcmp(path, "/arm-io/dart-disp0"))
        return N_DART_DISP0;
    if (!strcmp(path, "/arm-io/dcpext0"))
        return N_DCPEXT0;
    if (!strcmp(path, "/arm-io/dart-dcpext0"))
        return N_DART_DCPEXT0;
    if (!strcmp(path, "/arm-io/dart-dispext0"))
        return N_DART_DISPEXT0;
    if (!strcmp(path, "/arm-io/atc-phy3") || !strcmp(path, "/arm-io/atcphy3"))
        return N_ATCPHY3;
    if (!strcmp(path, "/arm-io/atc-phy1") || !strcmp(path, "/arm-io/atcphy1"))
        return N_ATCPHY1;
    if (!strcmp(path, "/arm-io/dcpext1"))
        return N_DCPEXT1;
    if (!strcmp(path, "/arm-io/dart-dcpext1"))
        return N_DART_DCPEXT1;
    if (!strcmp(path, "/arm-io/dart-dispext1"))
        return N_DART_DISPEXT1;
    if (!strcmp(path, "/arm-io/dptx-phy") || !strcmp(path, "/arm-io/lpdptx-phy0"))
        return N_DPTX_PHY;
    if (!strcmp(path, "/arm-io/dp2hdmi-gpio0") || !strcmp(path, "/arm-io/dp2hdmi-gpio"))
        return N_DP2HDMI;
    if (!strcmp(path, "/arm-io/smc"))
        return N_SMC;
    if (!strcmp(path, "/arm-io/ans"))
        return N_ANS;
    if (!strcmp(path, "/arm-io/aop"))
        return N_AOP;
    if (!strcmp(path, "/arm-io/dart-aop"))
        return N_DART_AOP;
    if (!strcmp(path, "/vram"))
        return N_VRAM;
    if (!strcmp(path, "/product"))
        return 100;
    if (!strcmp(path, "/arm-io"))
        return 101;
    return -1;
}

int adt_path_offset(const void* a, const char* path) {
    (void)a;
    return path_to_node(path);
}

int adt_path_offset_trace(const void* a, const char* path, int* offsets) {
    (void)a;
    int n = path_to_node(path);
    if (offsets) {
        offsets[0] = n;
        if (n >= 0)
            offsets[1] = 0;
    }
    return n;
}

int adt_first_child_offset(const void* a, int nodeoffset) {
    (void)a;
    switch (nodeoffset) {
        case N_DCP: return N_DCP_NUB;
        case N_DART_DCP: return N_MAPPER_DCP;
        case N_DART_DISP0: return N_MAPPER_DISP0;
        case N_DCPEXT0: return N_DCPEXT0_NUB;
        case N_AOP: return N_AOP_NUB;
        case N_DART_AOP: return N_MAPPER_AOP;
        case N_DART_DCPEXT0: return N_MAPPER_DCPEXT0;
        case N_DART_DISPEXT0: return N_MAPPER_DISPEXT0;
        case N_DCPEXT1: return N_DCPEXT1_NUB;
        case N_DART_DCPEXT1: return N_MAPPER_DCPEXT1;
        case N_DART_DISPEXT1: return N_MAPPER_DISPEXT1;
        default: return -1;
    }
}

static const struct adt_segment_ranges aop_segments[] = {
    { 0x390c00000ULL, 0x1000000ULL, 0x390c00000ULL, 0x99000u, 3 },
    { 0x390c99000ULL, 0x1099000ULL, 0x390c99000ULL, 0xef000u, 2 },
    { 0x10000ab0000ULL, 0x1188000ULL, 0x10000000000ULL, 0x7000u, 1 },
    { 0x10003f78000ULL, 0xfd000000ULL, 0x10003f78000ULL, 0x27000u, 0xa },
};

static const struct adt_segment_ranges dcpext1_segments[] = {
    { 0x100002a8000ULL, 0x0ULL, 0x10001c4c000ULL, 0x806000, 1 },
    { 0x103e3944000ULL, 0x806000ULL, 0x10002454000ULL, 0x325000, 0 },
    { 0x10003f54000ULL, 0xb2b000ULL, 0x10003f54000ULL, 0x24000, 0xa },
    { 0x103e2944000ULL, 0xffffffffffffffffULL, 0x1000277c000ULL, 0x1000000, 2 },
};

static const struct adt_segment_ranges dcpext0_segments[] = {
    { 0x100002a8000ULL, 0x0ULL, 0x10001c4c000ULL, 0x806000, 1 },
    { 0x103e4c6c000ULL, 0x806000ULL, 0x10002454000ULL, 0x325000, 0 },
    { 0x10003f30000ULL, 0xb2b000ULL, 0x10003f30000ULL, 0x24000, 0xa },
    { 0x103e3c6c000ULL, 0xffffffffffffffffULL, 0x1000277c000ULL, 0x1000000, 2 },
};

static const struct adt_segment_ranges dcp_segments[] = {
    { 0x100002a8000ULL, 0x0ULL, 0x10001c4c000ULL, 0x806000, 1 },
    { 0x103e4f94000ULL, 0x806000ULL, 0x10002454000ULL, 0x325000, 0 },
    { 0x10003f0c000ULL, 0xb2b000ULL, 0x10003f0c000ULL, 0x24000, 0xa },
    { 0x103e5c1c000ULL, 0xffffffffffffffffULL, 0x10000b70000ULL, 0x1000000, 2 },
    { 0x103e5c18000ULL, 0xffffffffffffffffULL, 0x10001b88000ULL, 0x4000, 2 },
    { 0x103e5b58000ULL, 0xffffffffffffffffULL, 0x10001b8c000ULL, 0xc0000, 2 },
};

struct smc_gpio_fn {
    u32 phandle;
    char four_cc[4];
    u32 gpio;
    u32 unk;
};

static const struct smc_gpio_fn fn_dp2hdmi = {
    241, { '4', 'W', 'K', 'p' }, 0x67503161u /* 'gP1a' */, 0
};
static const struct smc_gpio_fn fn_hdmi = {
    241, { '4', 'W', 'K', 'p' }, 0x67503066u /* 'gP0f' */, 0x800000
};

const struct adt_property* adt_get_property(const void* a, int nodeoffset, const char* name) {
    (void)a; (void)nodeoffset; (void)name;
    return NULL;
}

const void* adt_getprop(const void* a, int nodeoffset, const char* name, u32* lenp) {
    (void)a;
    if (!name)
        return NULL;
    if (nodeoffset == N_AOP_NUB && !strcmp(name, "segment-ranges")) {
        if (lenp)
            *lenp = sizeof(aop_segments);
        return aop_segments;
    }
    if (nodeoffset == N_MAPPER_AOP && !strcmp(name, "reg")) {
        static u32 sid = 0;
        if (lenp)
            *lenp = sizeof(sid);
        return &sid;
    }
    if (nodeoffset == N_DCP_NUB && !strcmp(name, "segment-ranges")) {
        if (lenp)
            *lenp = sizeof(dcp_segments);
        return dcp_segments;
    }
    if (nodeoffset == N_MAPPER_DCP && !strcmp(name, "reg")) {
        static u32 sid = 23;
        if (lenp)
            *lenp = sizeof(sid);
        return &sid;
    }
    if (nodeoffset == N_MAPPER_DISP0 && !strcmp(name, "reg")) {
        static u32 sid = 0;
        if (lenp)
            *lenp = sizeof(sid);
        return &sid;
    }
    if (nodeoffset == N_DCPEXT0_NUB && !strcmp(name, "segment-ranges")) {
        if (lenp)
            *lenp = sizeof(dcpext0_segments);
        return dcpext0_segments;
    }
    if (nodeoffset == N_MAPPER_DCPEXT0 && !strcmp(name, "reg")) {
        static u32 sid = 23;
        if (lenp)
            *lenp = sizeof(sid);
        return &sid;
    }
    if (nodeoffset == N_MAPPER_DISPEXT0 && !strcmp(name, "reg")) {
        static u32 sid = 0;
        if (lenp)
            *lenp = sizeof(sid);
        return &sid;
    }
    if (nodeoffset == N_DCPEXT1_NUB && !strcmp(name, "segment-ranges")) {
        if (lenp)
            *lenp = sizeof(dcpext1_segments);
        return dcpext1_segments;
    }
    if (nodeoffset == N_MAPPER_DCPEXT1 && !strcmp(name, "reg")) {
        static u32 sid = 23;
        if (lenp)
            *lenp = sizeof(sid);
        return &sid;
    }
    if (nodeoffset == N_MAPPER_DISPEXT1 && !strcmp(name, "reg")) {
        static u32 sid = 0;
        if (lenp)
            *lenp = sizeof(sid);
        return &sid;
    }
    if (nodeoffset == N_DP2HDMI && !strcmp(name, "function-dp2hdmi_pwr_en")) {
        if (lenp)
            *lenp = sizeof(fn_dp2hdmi);
        return &fn_dp2hdmi;
    }
    if (nodeoffset == N_DP2HDMI && !strcmp(name, "function-hdmi_pwr_en")) {
        if (lenp)
            *lenp = sizeof(fn_hdmi);
        return &fn_hdmi;
    }
    if (nodeoffset == N_SMC && !strcmp(name, "asc-dram-mask"))
        return NULL;
    return NULL;
}

int adt_getprop_copy(const void* a, int nodeoffset, const char* name, void* out, size_t len) {
    u32 plen = 0;
    const void* p = adt_getprop(a, nodeoffset, name, &plen);
    if (!p && nodeoffset == N_DP2HDMI) {
        /* fall through for exact symbol below */
    }
    if (!p) {
        if (nodeoffset == N_DP2HDMI && !strcmp(name, "function-dp2hdmi_pwr_en")) {
            p = &fn_dp2hdmi;
            plen = sizeof(fn_dp2hdmi);
        } else if (nodeoffset == N_DP2HDMI && !strcmp(name, "function-hdmi_pwr_en")) {
            p = &fn_hdmi;
            plen = sizeof(fn_hdmi);
        }
    }
    if (!p || plen != len)
        return -1;
    memcpy(out, p, len);
    return 0;
}

bool adt_getprop_exact(const void* a, int nodeoffset, const char* name, void* out, size_t len) {
    return adt_getprop_copy(a, nodeoffset, name, out, len) == 0;
}

bool adt_is_compatible(const void* a, int nodeoffset, const char* compat) {
    (void)a;
    if (!compat)
        return false;
    if (nodeoffset == 0)
        return !strcmp(compat, "J773gAP");
    if (nodeoffset == N_DPTX_PHY)
        return !strcmp(compat, "dptx-phy,t8122");
    if (nodeoffset == N_ATCPHY3 || nodeoffset == N_ATCPHY1)
        return !strcmp(compat, "atc-phy,t8132") ||
               !strcmp(compat, "atcphy,t8132");
    if (nodeoffset == N_DART_DCP || nodeoffset == N_DART_DISP0 ||
            nodeoffset == N_DART_DCPEXT0 || nodeoffset == N_DART_DISPEXT0 ||
            nodeoffset == N_DART_DCPEXT1 || nodeoffset == N_DART_DISPEXT1)
        return !strcmp(compat, "dart,t8110");
    return false;
}

int adt_find_phandle_path(const void* a, const char* root_path, u32 phandle, int* adt_path,
        size_t max_depth, char* path_buf, size_t path_buf_size) {
    (void)a; (void)root_path; (void)path_buf; (void)path_buf_size;
    if (phandle == 241 && max_depth >= 2 && adt_path) {
        adt_path[0] = N_SMC;
        adt_path[1] = 0;
        return 0;
    }
    return -1;
}

int adt_get_reg(const void* a, int* path, const char* prop, int idx, u64* addr, u64* size) {
    (void)a;
    if (!path || !addr || !prop || strcmp(prop, "reg"))
        return -1;
    int node = path[0];
    static void* dcp_mmio;
    static void* dcp_ext0_mmio;
    static void* dcp_ext1_mmio;
    static void* smc_mmio;
    static void* phy_dptx_mmio;
    static void* phy_core_mmio;
    static void* ans_mmio;
    if (node == N_DCP) {
        if (idx == 0) {
            if (!dcp_mmio)
                dcp_mmio = m4_map_mmio(0x30ae00000ULL, 0x10000);
            *addr = (u64)(uintptr_t)dcp_mmio;
            if (size)
                *size = 0x10000;
            return 0;
        }
        return -1;
    }
    if (node == N_DCPEXT0) {
        if (idx == 0) {
            if (!dcp_ext0_mmio)
                dcp_ext0_mmio = m4_map_mmio(0x286e00000ULL, 0x10000);
            *addr = (u64)(uintptr_t)dcp_ext0_mmio;
            if (size)
                *size = 0x10000;
            return 0;
        }
        return -1;
    }
    if (node == N_DCPEXT1) {
        if (idx == 0) {
            if (!dcp_ext1_mmio)
                dcp_ext1_mmio = m4_map_mmio(0x48ae00000ULL, 0x10000);
            *addr = (u64)(uintptr_t)dcp_ext1_mmio;
            if (size)
                *size = 0x10000;
            return 0;
        }
        return -1;
    }
    if (node == N_SMC) {
        if (idx == 0) {
            if (!smc_mmio)
                smc_mmio = m4_map_mmio(0x38c600000ULL, 0x90000);
            *addr = (u64)(uintptr_t)smc_mmio;
            if (size)
                *size = 0x90000;
            return 0;
        }
        if (idx == 1) {
            /* SMC shared-memory SRAM window (checked by smc.c). */
            *addr = 0x38de00000ULL;
            if (size)
                *size = 0x100000;
            return 0;
        }
        return -1;
    }
    if (node == N_DPTX_PHY) {
        if (idx == 0) {
            if (!phy_dptx_mmio)
                phy_dptx_mmio = m4_map_mmio(0x39a740000ULL, 0x10000);
            *addr = (u64)(uintptr_t)phy_dptx_mmio;
            if (size)
                *size = 0x10000;
            return 0;
        }
        if (idx == 1) {
            if (!phy_core_mmio)
                phy_core_mmio = m4_map_mmio(0x39a700000ULL, 0x4000);
            *addr = (u64)(uintptr_t)phy_core_mmio;
            if (size)
                *size = 0x4000;
            return 0;
        }
        return -1;
    }
    if (node == N_AOP) {
        if (idx == 0) {
            static void* aop_asc_mmio;
            if (!aop_asc_mmio)
                aop_asc_mmio = m4_map_mmio(0x390600000ULL, 0x9000);
            *addr = (u64)(uintptr_t)aop_asc_mmio;
            if (size)
                *size = 0x9000;
            return 0;
        }
        return -1;
    }
    if (node == N_ANS) {
        if (idx == 0) {
            if (!ans_mmio)
                ans_mmio = m4_map_mmio(0x481600000ULL, 0x10000);
            *addr = (u64)(uintptr_t)ans_mmio;
            if (size)
                *size = 0x10000;
            return 0;
        }
        return -1;
    }
    if (node == N_VRAM) {
        if (idx == 0) {
            *addr = 0x103e5300000ULL;
            if (size)
                *size = 0x854000;
            return 0;
        }
        return -1;
    }
    return -1;
}

int adt_setprop(void* a, int nodeoffset, const char* name, void* value, size_t len) {
    (void)a; (void)nodeoffset; (void)name; (void)value; (void)len;
    return 0;
}
