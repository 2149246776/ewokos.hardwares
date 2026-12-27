/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Minimal Apple T8132 ATC3 PHY DisplayPort bring-up for the M4 user-space
 * display driver. Ported from the Linux phy-apple-atc T8130 DP path.
 */
#include "atc_phy.h"
#include <string.h>
#include "m4_plat.h"
#include "utils.h"
#include "atc_tunables_data.h"
#include <bsp/bsp_usbpd.h>

#define AUSPLL_APB_CMD_OVERRIDE         0x2000
#define AUSPLL_APB_CMD_OVERRIDE_REQ     BIT(0)
#define AUSPLL_APB_CMD_OVERRIDE_ACK     BIT(1)
#define AUSPLL_APB_CMD_OVERRIDE_UNK28   BIT(28)
#define AUSPLL_APB_CMD_OVERRIDE_CMD     GENMASK(27, 3)

#define AUSPLL_FREQ_DESC_A              0x2080
#define AUSPLL_FD_FREQ_COUNT_TARGET     GENMASK(9, 0)
#define AUSPLL_FD_KI_MAN                GENMASK(17, 14)
#define AUSPLL_FD_KI_EXP                GENMASK(21, 18)
#define AUSPLL_FD_KP_MAN                GENMASK(25, 22)
#define AUSPLL_FD_KP_EXP                GENMASK(29, 26)

#define AUSPLL_FREQ_DESC_B              0x2084
#define AUSPLL_FD_FBDIVN_FRAC_DEN       GENMASK(13, 0)
#define AUSPLL_FD_FBDIVN_FRAC_NUM       GENMASK(27, 14)

#define AUSPLL_FREQ_DESC_C              0x2088
#define AUSPLL_FD_PCLK_DIV_SEL          GENMASK(13, 9)
#define AUSPLL_FD_LFSDM_DIV             GENMASK(15, 14)
#define AUSPLL_FD_LFCLK_CTRL            GENMASK(19, 16)
#define AUSPLL_FD_VCLK_OP_DIVN          GENMASK(21, 20)
#define AUSPLL_FD_VCLK_PRE_DIVN         BIT(22)

#define AUSPLL_CLKOUT_MASTER            0x2200
#define AUSPLL_CLKOUT_DIV               0x2208
#define AUSPLL_CLKOUT_PLLA_REFBUFCLK_DI GENMASK(20, 16)

#define ACIOPHY_CFG0                    0x08
#define ACIOPHY_LANE_MODE_T8122         0x60
#define ACIOPHY_LANE_MODE_RX0           GENMASK(2, 0)
#define ACIOPHY_LANE_MODE_TX0           GENMASK(5, 3)
#define ACIOPHY_LANE_MODE_RX1           GENMASK(8, 6)
#define ACIOPHY_LANE_MODE_TX1           GENMASK(11, 9)
#define ACIOPHY_LANE_MODE_DP            2
#define ACIOPHY_CROSSBAR_T8122          0x64
#define ACIOPHY_CROSSBAR_PROTOCOL       GENMASK(4, 0)
#define ACIOPHY_CROSSBAR_PROTOCOL_DP    0x14
#define ACIOPHY_CROSSBAR_DP_SINGLE_PMA  GENMASK(16, 5)
#define ACIOPHY_CROSSBAR_DP_SINGLE_PMA_UNK100 0x100
#define ACIOPHY_CROSSBAR_DP_SINGLE_PMA_UNK008 0x008
#define ACIOPHY_CROSSBAR_DP_BOTH_PMA    BIT(17)

#define ATCPHY_POWER_CTRL               0x20000
#define ATCPHY_POWER_STAT               0x20004
#define ATCPHY_POWER_SLEEP_SMALL        BIT(0)
#define ATCPHY_POWER_SLEEP_BIG          BIT(1)
#define ATCPHY_POWER_CLAMP_EN           BIT(2)
#define ATCPHY_POWER_APB_RESET_N        BIT(3)
#define ATCPHY_POWER_PHY_RESET_N        BIT(4)
#define ATCPHY_MISC                     0x20008
#define ATCPHY_MISC_RESET_N             BIT(0)
#define ATCPHY_MISC_LANE_SWAP           BIT(2)
#define ATCPHY_MISC_T8130_UNK3          BIT(3)

#define DP_PMA_BYTECLK_RESET            BIT(0)
#define DP_MAC_DIV20_CLK_SEL            BIT(1)
#define DPTXPHY_PMA_LANE_RESET_N        BIT(2)
#define DPTXPHY_PMA_LANE_RESET_N_OV     BIT(3)
#define DPTX_PCLK1_SELECT               GENMASK(6, 4)
#define DPTX_PCLK2_SELECT               GENMASK(9, 7)
#define DPRX_PCLK_SELECT                GENMASK(12, 10)
#define DPTX_PCLK1_ENABLE               BIT(13)
#define DPTX_PCLK2_ENABLE               BIT(14)
#define DPRX_PCLK_ENABLE                BIT(15)
#define ACIOPHY_LANE_DP_CFG_BLK_TX_DP_CTRL0 0x7000

#define LN0_AUSPMA_RX_TOP               0x9000
#define LN0_AUSPMA_TX_TOP               0xC000
#define LN1_AUSPMA_RX_TOP               0x10000
#define LN1_AUSPMA_TX_TOP               0x13000

#define T8130_AUX_CTRL                  0x16000
#define T8130_AUX_PWRDN                 BIT(0)
#define T8130_AUX_SHIM                  0x16400
#define T8130_AUX_SMALL_OV              BIT(0)
#define T8130_AUX_SMALL                 BIT(1)
#define T8130_AUX_BIG_OV                BIT(2)
#define T8130_AUX_BIG                   BIT(3)
#define T8130_AUX_CLAMP_OV              BIT(8)
#define T8130_AUX_CLAMP                 BIT(9)

#define T8130_DP_PLL_LOCK               0x7034
#define T8130_DP_BGR                    0x2218
#define T8130_DP_CLK_POWER              0x0200
#define T8130_DP_TX_RAILS               0x010c
#define T8130_DP_RX_CLOCK               0x000c

#define USB2PHY_USBCTL                  0x00
#define ACIOPHY_CFG0_COMMON_BIG         BIT(0)
#define ACIOPHY_CFG0_COMMON_BIG_OV      BIT(1)
#define ACIOPHY_CFG0_COMMON_SMALL       BIT(2)
#define ACIOPHY_CFG0_COMMON_SMALL_OV    BIT(3)
#define ACIOPHY_CFG0_COMMON_CLAMP       BIT(4)
#define ACIOPHY_CFG0_COMMON_CLAMP_OV    BIT(5)
#define AUS_COMMON_SHIM_BLK_BIAS        0x0a00
#define AUS_COMMON_SHIM_BGBIAS_OV       BIT(1)
#define AUS_COMMON_DIG_RCAL1            0x804
#define AUS_COMMON_DIG_RCAL1_DONE       BIT(0)
#define ACIOPHY_PLL_COMMON_CTRL         0x1028
#define ACIOPHY_PLL_WAIT_CMN_READY      BIT(24)
#define LPDPTX_AUX_CFG_BLK_AUX_CTRL     0x0000
#define LPDPTX_BLK_AUX_CTRL_PWRDN       BIT(4)
#define LPDPTX_BLK_AUX_RXOFFSET         GENMASK(25, 22)
#define LPDPTX_AUX_CFG_BLK_AUX_LDO_CTRL 0x0008
#define LPDPTX_AUX_CFG_BLK_AUX_MARGIN   0x000c
#define LPDPTX_MARGIN_RCAL_RXOFFSET_EN  BIT(5)
#define LPDPTX_AUX_MARGIN_RCAL_TXSWING  GENMASK(10, 6)
#define LPDPTX_AUX_SHM_CFG_BLK_AUX_CTRL_REG0 0x0204
#define LPDPTX_CFG_PMA_AUX_SEL_LF_DATA  BIT(15)
#define LPDPTX_AUX_SHM_CFG_BLK_AUX_CTRL_REG1 0x0208
#define LPDPTX_CFG_PMA_PHYS_ADJ         GENMASK(22, 20)
#define LPDPTX_CFG_PMA_PHYS_ADJ_OV      BIT(19)
#define LPDPTX_AUX_CONTROL              0x4000
#define LPDPTX_AUX_PWN_DOWN             0x10
#define LPDPTX_AUX_CLAMP_EN             0x04
#define LPDPTX_SLEEP_B_BIG_IN           0x02
#define LPDPTX_SLEEP_B_SML_IN           0x01
#define LPDPTX_TXTERM_CODEMSB           0x400
#define LPDPTX_TXTERM_CODE              GENMASK(9, 5)

#define USB2PHY_USBCTL_USB_MODE         0x7
#define USB2PHY_USBCTL_RUN              2
#define USB2PHY_CTL                     0x04
#define USB2PHY_CTL_RESET               BIT(0)
#define USB2PHY_CTL_PORT_RESET          BIT(1)
#define USB2PHY_CTL_APB_RESET_N         BIT(2)
#define USB2PHY_CTL_SIDDQ               BIT(3)
#define USB2PHY_SIG                     0x08
#define USB2PHY_SIG_VBUSDET_FORCE_VAL   BIT(0)
#define USB2PHY_SIG_VBUSDET_FORCE_EN    BIT(1)
#define USB2PHY_SIG_VBUSVLDEXT_FORCE_VAL BIT(2)
#define USB2PHY_SIG_VBUSVLDEXT_FORCE_EN BIT(3)
#define USB2PHY_MISCTUNE                0x1c
#define USB2PHY_MISCTUNE_APBCLK_GATE_OFF BIT(29)
#define USB2PHY_MISCTUNE_REFCLK_GATE_OFF BIT(30)

#define PIPEHANDLER_OVERRIDE            0x00
#define PIPEHANDLER_OVERRIDE_RXVALID    BIT(0)
#define PIPEHANDLER_OVERRIDE_RXDETECT   BIT(2)
#define PIPEHANDLER_OVERRIDE_VALUES     0x04
#define PIPEHANDLER_OVERRIDE_VAL_RXDETECT0 BIT(1)
#define PIPEHANDLER_OVERRIDE_VAL_RXDETECT1 BIT(2)
#define PIPEHANDLER_MUX_CTRL            0x0c
#define PIPEHANDLER_MUX_CTRL_CLK        GENMASK(5, 3)
#define PIPEHANDLER_MUX_CTRL_DATA       GENMASK(2, 0)
#define PIPEHANDLER_MUX_CTRL_CLK_OFF    0
#define PIPEHANDLER_MUX_CTRL_CLK_USB4   2
#define PIPEHANDLER_MUX_CTRL_CLK_DUMMY  4
#define PIPEHANDLER_MUX_CTRL_DATA_USB4  1
#define PIPEHANDLER_MUX_CTRL_DATA_DUMMY 2
#define PIPEHANDLER_LOCK_REQ            0x10
#define PIPEHANDLER_LOCK_ACK            0x14
#define PIPEHANDLER_LOCK_EN             BIT(0)
#define PIPEHANDLER_NONSELECTED_OVERRIDE 0x20
#define PIPEHANDLER_NATIVE_RESET        BIT(12)
#define PIPEHANDLER_NATIVE_POWER_DOWN   GENMASK(3, 0)

struct atc_state {
    uintptr_t core;
    uintptr_t lpdptx;
    uintptr_t axi2af;
    uintptr_t usb2phy;
    uintptr_t pipehandler;
    int current_rate;
    int initialized;
    int mode; /* 0=DP, 1=TBT, 2=USB4 */
    int usb2_up;
};

static struct atc_state atc_states[4];
static struct atc_state* atc_active = &atc_states[3];
#define atc (*atc_active)
static int atc_dp_idx = -1;
static int atc_cur_idx = -1;

static inline void cset(u32 off, u32 set) {
    set32(atc.core + off, set);
}
static inline void cclear(u32 off, u32 clear) {
    clear32(atc.core + off, clear);
}
static inline void cmask(u32 off, u32 mask, u32 set) {
    mask32(atc.core + off, mask, set);
}

static void apply_tunables(uintptr_t base, const struct atc_tunable* t, unsigned int n) {
    for (unsigned int i = 0; i < n; i++)
        mask32(base + t[i].offset, t[i].mask, t[i].value);
}

static void usb2_power_on(void) {
    if (atc.usb2_up)
        return;
    atc.usb2_up = 1;
    set32(atc.usb2phy + USB2PHY_SIG,
          USB2PHY_SIG_VBUSDET_FORCE_VAL | USB2PHY_SIG_VBUSDET_FORCE_EN |
          USB2PHY_SIG_VBUSVLDEXT_FORCE_VAL | USB2PHY_SIG_VBUSVLDEXT_FORCE_EN);
    udelay(10);
    clear32(atc.usb2phy + USB2PHY_CTL, USB2PHY_CTL_SIDDQ);
    udelay(10);
    clear32(atc.usb2phy + USB2PHY_CTL, USB2PHY_CTL_RESET);
    udelay(10);
    clear32(atc.usb2phy + USB2PHY_CTL, USB2PHY_CTL_PORT_RESET);
    udelay(10);
    set32(atc.usb2phy + USB2PHY_CTL, USB2PHY_CTL_APB_RESET_N);
    udelay(10);
    clear32(atc.usb2phy + USB2PHY_MISCTUNE, USB2PHY_MISCTUNE_APBCLK_GATE_OFF);
    clear32(atc.usb2phy + USB2PHY_MISCTUNE, USB2PHY_MISCTUNE_REFCLK_GATE_OFF);
    write32(atc.usb2phy + USB2PHY_USBCTL, USB2PHY_USBCTL_RUN);
}

static u32 rx_top(unsigned int pma) {
    return pma ? LN1_AUSPMA_RX_TOP : LN0_AUSPMA_RX_TOP;
}
static u32 tx_top(unsigned int pma) {
    return pma ? LN1_AUSPMA_TX_TOP : LN0_AUSPMA_TX_TOP;
}

static int dp_apb_request(u32 command) {
    cmask(AUSPLL_APB_CMD_OVERRIDE,
          AUSPLL_APB_CMD_OVERRIDE_CMD | AUSPLL_APB_CMD_OVERRIDE_REQ,
          FIELD_PREP(AUSPLL_APB_CMD_OVERRIDE_CMD, command) |
          AUSPLL_APB_CMD_OVERRIDE_REQ | AUSPLL_APB_CMD_OVERRIDE_UNK28);
    if (poll32(atc.core + AUSPLL_APB_CMD_OVERRIDE,
               AUSPLL_APB_CMD_OVERRIDE_ACK, AUSPLL_APB_CMD_OVERRIDE_ACK, 10000)) {
        printf("ATC: DP APB command %#x ACK timeout\n", command);
        return -1;
    }
    return 0;
}

static int dp_apb_release(u32 command) {
    cmask(AUSPLL_APB_CMD_OVERRIDE,
          AUSPLL_APB_CMD_OVERRIDE_CMD | AUSPLL_APB_CMD_OVERRIDE_REQ,
          FIELD_PREP(AUSPLL_APB_CMD_OVERRIDE_CMD, command));
    if (!poll32(atc.core + AUSPLL_APB_CMD_OVERRIDE,
                AUSPLL_APB_CMD_OVERRIDE_ACK, 0, 10000))
        return 0;
    printf("ATC: DP APB release %#x timeout\n", command);
    return -1;
}

static void dp_prepare_lane(unsigned int pma) {
    u32 rx = rx_top(pma), tx = tx_top(pma);
    u32 rs = rx + 0x2000, ts = tx + 0x1000;

    cset(ts + 0x1c, GENMASK(23, 22));
    cset(ts + 0x10, BIT(10));
    cset(ts + 0x04, BIT(29));
    cclear(ts + 0x44, BIT(20) | BIT(22) | BIT(24) | BIT(26));
    cclear(T8130_DP_TX_RAILS, BIT(pma) | BIT(pma + 4));
    cset(T8130_DP_TX_RAILS, BIT(pma + 8));
    cset(rs + 0x30, BIT(11));
    cset(rs + 0xa8, GENMASK(23, 22));
    cset(rs + 0xa8, BIT(18));
    cset(rs + 0x68, BIT(6) | BIT(8));
    cclear(rs + 0xd4, BIT(18));
    cset(rs + 0x6c, GENMASK(10, 9));
    cset(rx + 0x1d4, BIT(0));
    cclear(rs + 0x6c, BIT(11));
    cclear(ACIOPHY_CFG0, BIT(6 + pma) | BIT(10 + pma));
    cset(ACIOPHY_CFG0, BIT(14 + pma));
}

static int dp_stop(void) {
    if (atc.current_rate < 0) {
        atc.current_rate = -1;
        return 0;
    }
    cset(0x7000, DP_PMA_BYTECLK_RESET);
    for (unsigned int pma = 0; pma < 2; pma++) {
        u32 rx = rx_top(pma), rs = rx + 0x2000, ts = tx_top(pma) + 0x1000;
        cset(ts + 0x1c, GENMASK(23, 22));
        cclear(ts + 0x10, BIT(9));
        cclear(ts + 0x04, BIT(28));
        cclear(ts + 0x44, BIT(20) | BIT(22));
        udelay(10);
        cclear(ts + 0x44, BIT(26) | BIT(24));
        cclear(ts + 0x44, BIT(12));
        cset(T8130_DP_TX_RAILS, BIT(8 + pma));
        cclear(T8130_DP_TX_RAILS, BIT(pma));
        udelay(10);
        cclear(T8130_DP_TX_RAILS, BIT(4 + pma));
        cclear(rs + 0x30, BIT(10));
        cset(rs + 0xa8, BIT(22));
        cclear(rs + 0xa8, BIT(17));
        cclear(rs + 0x68, BIT(5) | BIT(7));
        cclear(rs + 0xd4, BIT(16));
        cset(rs + 0x6c, BIT(9));
        cclear(rx + 0x1d4, BIT(1));
        cclear(rs + 0x6c, BIT(11));
        cset(ACIOPHY_CFG0, BIT(14 + pma));
        cclear(ACIOPHY_CFG0, BIT(6 + pma));
        udelay(10);
        cclear(ACIOPHY_CFG0, BIT(10 + pma));
        cclear(T8130_DP_RX_CLOCK, BIT(pma) | BIT(4 + pma));
    }
    cclear(0x7000, DPTXPHY_PMA_LANE_RESET_N);
    if (dp_apb_request(0) || dp_apb_release(3))
        return -1;
    cclear(AUSPLL_CLKOUT_MASTER, BIT(3));
    cclear(T8130_DP_CLK_POWER, BIT(7));
    cset(T8130_DP_CLK_POWER, BIT(4));
    cclear(T8130_DP_CLK_POWER, BIT(5));
    cclear(T8130_DP_CLK_POWER, BIT(6));
    atc.current_rate = -1;
    return 0;
}

static void dp_program_lane(unsigned int pma, bool hbr3) {
    u32 rx = rx_top(pma), tx = tx_top(pma);
    u32 rs = rx + 0x2000, ts = tx + 0x1000;

    cset(rs + 0x64, BIT(3));
    cset(0x7000, DPTXPHY_PMA_LANE_RESET_N);
    cset(T8130_DP_TX_RAILS, BIT(4 + pma));
    cset(T8130_DP_TX_RAILS, BIT(6 + pma));
    udelay(10);
    cset(T8130_DP_TX_RAILS, BIT(pma));
    cset(T8130_DP_TX_RAILS, BIT(2 + pma));
    udelay(10);
    cmask(T8130_DP_TX_RAILS, BIT(8 + pma), BIT(10 + pma));

    write32(atc.core + ts + 0x44, 0x0aafb800);
    cset(ts + 0x44, BIT(24));
    cset(ts + 0x44, BIT(26));
    cset(ts + 0x44, GENMASK(9, 8));
    cmask(ts + 0x44, GENMASK(18, 15), 0x10000);
    cset(tx + 0xd0, BIT(20));
    cclear(tx + 0x50, 0xc00f);
    cset(tx + 0xd4, BIT(28));
    cmask(tx + 0xd0, GENMASK(12, 0), BIT(0));
    if (!hbr3) {
        cset(ts + 0x44, BIT(20));
        cset(ts + 0x44, BIT(22));
    }
    cset(ts + 0x04, BIT(25));
    cset(ts + 0x04, GENMASK(29, 28));
    cset(ts + 0x0c, BIT(26));
    cmask(ts + 0x10, GENMASK(10, 8), 0x600);
    cmask(ts + 0x1c, GENMASK(23, 22), BIT(23));

    cset(rx + 0x160, BIT(0));
    cset(rx + 0x1dc, GENMASK(16, 15));
    cset(rs + 0xa4, BIT(1));
    cset(rs + 0xa8, BIT(16));
    cset(rs + 0x6c, BIT(16));
    cmask(rs + 0xd4, GENMASK(20, 7), 0x123180);
    cmask(rs + 0x64, GENMASK(15, 11), 0xb800);
    cset(rs + 0xd8, BIT(2));
    cclear(rs + 0xdc, BIT(3));
    cmask(rs + 0xd4, GENMASK(15, 13), 0xc000);
    cset(T8130_DP_RX_CLOCK, BIT(4 + pma));
    cset(T8130_DP_RX_CLOCK, BIT(6 + pma));
    udelay(10);
    cset(T8130_DP_RX_CLOCK, BIT(pma));
    cset(T8130_DP_RX_CLOCK, BIT(2 + pma));
    cset(ACIOPHY_CFG0, BIT(10 + pma));
    cset(ACIOPHY_CFG0, BIT(12 + pma));
    udelay(10);
    cset(ACIOPHY_CFG0, BIT(6 + pma));
    cset(ACIOPHY_CFG0, BIT(8 + pma));
    udelay(10);
    cmask(ACIOPHY_CFG0, BIT(14 + pma), BIT(16 + pma));
    cset(rs + 0x6c, BIT(11));
    cset(rx + 0x1d4, BIT(0) | BIT(1));
    cmask(rs + 0x6c, GENMASK(10, 9), 0x400);
    cset(rs + 0xd4, BIT(16) | BIT(18));
    cset(rs + 0xd8, BIT(0));
    cclear(rs + 0xd4, BIT(18));
    cset(rs + 0x68, GENMASK(8, 7));
    cset(rs + 0x68, GENMASK(6, 5));
    cset(rs + 0xd8, BIT(1));
    cclear(rs + 0xd8, BIT(0));
    cclear(rs + 0xd8, BIT(1));
    cset(rs + 0xa8, GENMASK(18, 17));
    cset(rs + 0x6c, BIT(14));
    cclear(rx + 0x210, 0xc00f);
    cset(rx + 0x248, BIT(28));
    cset(rx + 0x244, BIT(0));
    cset(rs + 0xa8, BIT(21) | BIT(23));
    cset(rs + 0x30, GENMASK(11, 10));
}

struct dp_rate_cfg {
    u16 freqinit_count_target;
    u16 fbdivn_frac_den;
    u16 fbdivn_frac_num;
    u16 pclk_div_sel;
    u8 lfclk_ctrl;
    u8 vclk_op_divn;
};

static const struct dp_rate_cfg dp_rate_hbr = {
    .freqinit_count_target = 0x1c2,
    .fbdivn_frac_den = 0x3ffe,
    .fbdivn_frac_num = 0x1fff,
    .pclk_div_sel = 0x9,
    .lfclk_ctrl = 0x5,
    .vclk_op_divn = 0x2,
};
static const struct dp_rate_cfg dp_rate_hbr2 = {
    .freqinit_count_target = 0x1c2,
    .fbdivn_frac_den = 0x3ffe,
    .fbdivn_frac_num = 0x1fff,
    .pclk_div_sel = 0x4,
    .lfclk_ctrl = 0x5,
    .vclk_op_divn = 0x0,
};
static const struct dp_rate_cfg dp_rate_hbr3 = {
    .freqinit_count_target = 0x2a3,
    .fbdivn_frac_den = 0x3ffc,
    .fbdivn_frac_num = 0x2ffd,
    .pclk_div_sel = 0x4,
    .lfclk_ctrl = 0x6,
    .vclk_op_divn = 0x0,
};

int atc_dp_set_rate(u32 mbps) {
    const struct dp_rate_cfg* cfg;
    if (atc_dp_idx >= 0)
        atc_active = &atc_states[atc_dp_idx];
    if (!atc.initialized)
        return -1;
    if (!mbps)
        return dp_stop();
    if (mbps == 2700)
        cfg = &dp_rate_hbr;
    else if (mbps == 5400)
        cfg = &dp_rate_hbr2;
    else if (mbps == 8100)
        cfg = &dp_rate_hbr3;
    else
        return -1;
    if (atc.current_rate == (int)mbps)
        return 0;

    for (unsigned int pma = 0; pma < 2; pma++)
        dp_prepare_lane(pma);
    cset(0x7000, DPTXPHY_PMA_LANE_RESET_N_OV);
    if (dp_apb_request(0) || dp_apb_release(3))
        return -1;
    cclear(AUSPLL_CLKOUT_MASTER, BIT(3));
    cset(T8130_DP_CLK_POWER, BIT(6));
    cset(T8130_DP_CLK_POWER, BIT(5));
    cclear(T8130_DP_CLK_POWER, BIT(4));
    cset(T8130_DP_CLK_POWER, BIT(7));
    cclear(T8130_DP_RX_CLOCK, BIT(6) | BIT(2) | BIT(7) | BIT(3));
    cclear(0x2234, BIT(0));
    cmask(0x7000, DPRX_PCLK_SELECT | DPTX_PCLK1_SELECT | DPTX_PCLK2_SELECT,
          FIELD_PREP(DPRX_PCLK_SELECT, 1) |
          FIELD_PREP(DPTX_PCLK1_SELECT, 1) |
          FIELD_PREP(DPTX_PCLK2_SELECT, 1));
    write32(atc.core + AUSPLL_FREQ_DESC_A,
            FIELD_PREP(AUSPLL_FD_FREQ_COUNT_TARGET, cfg->freqinit_count_target) |
            FIELD_PREP(AUSPLL_FD_KI_MAN, 8) | FIELD_PREP(AUSPLL_FD_KI_EXP, 3) |
            FIELD_PREP(AUSPLL_FD_KP_MAN, 8) | FIELD_PREP(AUSPLL_FD_KP_EXP, 7));
    write32(atc.core + AUSPLL_FREQ_DESC_B,
            FIELD_PREP(AUSPLL_FD_FBDIVN_FRAC_DEN, cfg->fbdivn_frac_den) |
            FIELD_PREP(AUSPLL_FD_FBDIVN_FRAC_NUM, cfg->fbdivn_frac_num));
    write32(atc.core + AUSPLL_FREQ_DESC_C,
            FIELD_PREP(AUSPLL_FD_PCLK_DIV_SEL, cfg->pclk_div_sel) |
            FIELD_PREP(AUSPLL_FD_LFSDM_DIV, 1) |
            FIELD_PREP(AUSPLL_FD_LFCLK_CTRL, cfg->lfclk_ctrl) |
            FIELD_PREP(AUSPLL_FD_VCLK_OP_DIVN, cfg->vclk_op_divn | 1) |
            AUSPLL_FD_VCLK_PRE_DIVN);
    cmask(AUSPLL_CLKOUT_DIV, AUSPLL_CLKOUT_PLLA_REFBUFCLK_DI,
          FIELD_PREP(AUSPLL_CLKOUT_PLLA_REFBUFCLK_DI, 7));
    cset(T8130_DP_BGR, BIT(0));
    cset(AUSPLL_CLKOUT_MASTER, BIT(3));
    if (dp_apb_request(0))
        return -1;
    if (poll32(atc.core + T8130_DP_PLL_LOCK, BIT(3), BIT(3), 10000)) {
        printf("ATC: T8130 DP PLL did not lock\n");
        dp_apb_release(3);
        return -1;
    }
    if (dp_apb_release(0x2800))
        return -1;
    for (unsigned int pma = 0; pma < 2; pma++)
        dp_program_lane(pma, mbps == 8100);
    cclear(0x7000, DP_PMA_BYTECLK_RESET | DP_MAC_DIV20_CLK_SEL);
    atc.current_rate = (int)mbps;
    printf("ATC: T8130 DP PLL locked at %u Mb/s\n", mbps);
    return 0;
}

int atc_dp_init_idx(int atc_idx) {
    if (atc_idx < 0 || atc_idx >= 4)
        return -1;
    atc_active = &atc_states[atc_idx];
    if (atc.initialized && atc.mode == 0)
        return 0;
    memset(&atc, 0, sizeof(atc));
    atc_cur_idx = atc_idx;
    atc_dp_idx = atc_idx;
    u64 core = atc_idx == 0 ? 0x403000000ULL :
            (atc_idx == 1 ? 0x40b000000ULL : 0x41b000000ULL);
    u64 axi2af = atc_idx == 0 ? 0x400000000ULL :
            (atc_idx == 1 ? 0x408000000ULL : 0x418000000ULL);
    u64 usb2phy = atc_idx == 0 ? 0x402a90000ULL :
            (atc_idx == 1 ? 0x40aa90000ULL : 0x41aa90000ULL);
    atc.core = (uintptr_t)m4_map_mmio(core, 0x4c000);
    atc.lpdptx = (uintptr_t)m4_map_mmio(core + 0x50000ULL, 0x8000);
    atc.axi2af = (uintptr_t)m4_map_mmio(axi2af, 0x8000);
    atc.usb2phy = (uintptr_t)m4_map_mmio(usb2phy, 0x4000);
    if (!atc.core || !atc.lpdptx || !atc.axi2af || !atc.usb2phy) {
        printf("ATC: register mapping failed\n");
        return -1;
    }
    atc.current_rate = -1;

    usb2_power_on();
    cset(ATCPHY_MISC, ATCPHY_MISC_RESET_N);
    cset(ATCPHY_POWER_CTRL, ATCPHY_POWER_SLEEP_SMALL);
    if (poll32(atc.core + ATCPHY_POWER_STAT, ATCPHY_POWER_SLEEP_SMALL,
               ATCPHY_POWER_SLEEP_SMALL, 100000)) {
        printf("ATC: wakeup small timed out\n");
        return -1;
    }
    cset(ATCPHY_POWER_CTRL, ATCPHY_POWER_SLEEP_BIG);
    if (poll32(atc.core + ATCPHY_POWER_STAT, ATCPHY_POWER_SLEEP_BIG,
               ATCPHY_POWER_SLEEP_BIG, 100000)) {
        printf("ATC: wakeup big timed out\n");
        return -1;
    }
    cclear(ATCPHY_POWER_CTRL, ATCPHY_POWER_CLAMP_EN);
    cset(ATCPHY_POWER_CTRL, ATCPHY_POWER_APB_RESET_N);
    cset(ATCPHY_MISC, ATCPHY_MISC_T8130_UNK3);

    apply_tunables(atc.axi2af, atc_tun_axi2af, atc_tun_axi2af_count);
    apply_tunables(atc.core, atc_tun_common_b, atc_tun_common_b_count);

    cset(ATCPHY_POWER_CTRL, ATCPHY_POWER_PHY_RESET_N);
    udelay(100);
    /* T8132 DP common start/RCAL (Linux atcphy_t8132_common_start). */
    cset(ACIOPHY_CFG0, ACIOPHY_CFG0_COMMON_SMALL);
    cset(ACIOPHY_CFG0, ACIOPHY_CFG0_COMMON_SMALL_OV);
    udelay(1);
    cset(ACIOPHY_CFG0, ACIOPHY_CFG0_COMMON_BIG);
    cset(ACIOPHY_CFG0, ACIOPHY_CFG0_COMMON_BIG_OV);
    udelay(1);
    cclear(ACIOPHY_CFG0, ACIOPHY_CFG0_COMMON_CLAMP);
    cset(ACIOPHY_CFG0, ACIOPHY_CFG0_COMMON_CLAMP_OV);
    udelay(1);
    cset(AUS_COMMON_SHIM_BLK_BIAS, AUS_COMMON_SHIM_BGBIAS_OV);
    udelay(15);
    if (poll32(atc.core + AUS_COMMON_DIG_RCAL1, AUS_COMMON_DIG_RCAL1_DONE,
               AUS_COMMON_DIG_RCAL1_DONE, 100000)) {
        printf("ATC%u: DP RCAL timeout\n", (unsigned)atc_idx);
        return -1;
    }
    /* T8122-generation DP AUX (Linux atc-t8122-dp.h atc_t8122_dp_aux_on). */
    mask32(atc.core + 0x16400, 0, BIT(0) | BIT(1)); /* sleep small + ov */
    udelay(1);
    mask32(atc.core + 0x16400, 0, BIT(2) | BIT(3)); /* sleep big + ov */
    udelay(1);
    mask32(atc.core + 0x16400, BIT(8) | BIT(9), BIT(8)); /* clamp_ov only */
    udelay(1);
    mask32(atc.core + 0x16000, BIT(0), 0); /* AUX_PWRDN=0 */
    udelay(1);
    if ((read32(atc.core + 0x16400) & 0x30f) != 0x10f ||
        (read32(atc.core + 0x16000) & 1)) {
        printf("ATC%u: DP AUX power-up failed pwr=%08x ctrl=%08x\n",
                (unsigned)atc_idx, read32(atc.core + 0x16400),
                read32(atc.core + 0x16000));
        return -1;
    }
    cmask(ACIOPHY_LANE_MODE_T8122,
          ACIOPHY_LANE_MODE_RX0 | ACIOPHY_LANE_MODE_TX0 |
          ACIOPHY_LANE_MODE_RX1 | ACIOPHY_LANE_MODE_TX1,
          FIELD_PREP(ACIOPHY_LANE_MODE_RX0, ACIOPHY_LANE_MODE_DP) |
          FIELD_PREP(ACIOPHY_LANE_MODE_TX0, ACIOPHY_LANE_MODE_DP) |
          FIELD_PREP(ACIOPHY_LANE_MODE_RX1, ACIOPHY_LANE_MODE_DP) |
          FIELD_PREP(ACIOPHY_LANE_MODE_TX1, ACIOPHY_LANE_MODE_DP));
    cmask(ACIOPHY_CROSSBAR_T8122, ACIOPHY_CROSSBAR_PROTOCOL,
          FIELD_PREP(ACIOPHY_CROSSBAR_PROTOCOL, ACIOPHY_CROSSBAR_PROTOCOL_DP));
    cclear(ATCPHY_MISC, ATCPHY_MISC_LANE_SWAP);
    int flip = 0;
    int pd_idx = atc_idx == 0 ? 0 : (atc_idx == 1 ? 1 : 2); /* PD order: middle(ATC0), left(ATC1), right(ATC3) */
    int have_orient = bsp_usbpd_orientation(pd_idx, &flip) == 0;
    if (have_orient && flip) {
        cmask(ACIOPHY_CROSSBAR_T8122, ACIOPHY_CROSSBAR_DP_SINGLE_PMA,
              FIELD_PREP(ACIOPHY_CROSSBAR_DP_SINGLE_PMA,
                         ACIOPHY_CROSSBAR_DP_SINGLE_PMA_UNK008));
        cclear(ACIOPHY_CROSSBAR_T8122, ACIOPHY_CROSSBAR_DP_BOTH_PMA);
        printf("ATC%u: DP swapped orientation crossbar\n", (unsigned)atc_idx);
    } else {
        cmask(ACIOPHY_CROSSBAR_T8122, ACIOPHY_CROSSBAR_DP_SINGLE_PMA,
              FIELD_PREP(ACIOPHY_CROSSBAR_DP_SINGLE_PMA,
                         ACIOPHY_CROSSBAR_DP_SINGLE_PMA_UNK100));
        cset(ACIOPHY_CROSSBAR_T8122, ACIOPHY_CROSSBAR_DP_BOTH_PMA);
    }
    atc.mode = 0;
    atc.initialized = 1;
    printf("ATC%u: T8130 DP PHY initialized\n", (unsigned)atc_idx);
    return 0;
}

static void atc_ph_set_mux(uint32_t data, uint32_t clk) {
    mask32(atc.pipehandler + PIPEHANDLER_MUX_CTRL, PIPEHANDLER_MUX_CTRL_CLK,
           FIELD_PREP(PIPEHANDLER_MUX_CTRL_CLK, PIPEHANDLER_MUX_CTRL_CLK_OFF));
    udelay(10);
    mask32(atc.pipehandler + PIPEHANDLER_MUX_CTRL, PIPEHANDLER_MUX_CTRL_DATA,
           FIELD_PREP(PIPEHANDLER_MUX_CTRL_DATA, data));
    udelay(10);
    mask32(atc.pipehandler + PIPEHANDLER_MUX_CTRL, PIPEHANDLER_MUX_CTRL_CLK,
           FIELD_PREP(PIPEHANDLER_MUX_CTRL_CLK, clk));
    udelay(10);
}

static int atc_ph_check_unlock(void) {
    if (read32(atc.pipehandler + PIPEHANDLER_LOCK_ACK) & PIPEHANDLER_LOCK_EN) {
        clear32(atc.pipehandler + PIPEHANDLER_LOCK_REQ, PIPEHANDLER_LOCK_EN);
        if (poll32(atc.pipehandler + PIPEHANDLER_LOCK_ACK, PIPEHANDLER_LOCK_EN, 0, 1000))
            return -1;
    }
    return 0;
}

static int atc_ph_lock(void) {
    set32(atc.pipehandler + PIPEHANDLER_LOCK_REQ, PIPEHANDLER_LOCK_EN);
    if (poll32(atc.pipehandler + PIPEHANDLER_LOCK_ACK, PIPEHANDLER_LOCK_EN,
               PIPEHANDLER_LOCK_EN, 1000)) {
        clear32(atc.pipehandler + PIPEHANDLER_LOCK_REQ, PIPEHANDLER_LOCK_EN);
        return -1;
    }
    return 0;
}

static int atc_ph_unlock(void) {
    clear32(atc.pipehandler + PIPEHANDLER_LOCK_REQ, PIPEHANDLER_LOCK_EN);
    return poll32(atc.pipehandler + PIPEHANDLER_LOCK_ACK, PIPEHANDLER_LOCK_EN,
                  0, 1000) ? -1 : 0;
}

static int atc_ph_usb4(void) {
    if (atc_ph_check_unlock() != 0)
        return -1;
    clear32(atc.pipehandler + PIPEHANDLER_OVERRIDE_VALUES,
            PIPEHANDLER_OVERRIDE_VAL_RXDETECT0 | PIPEHANDLER_OVERRIDE_VAL_RXDETECT1);
    set32(atc.pipehandler + PIPEHANDLER_OVERRIDE, PIPEHANDLER_OVERRIDE_RXVALID);
    set32(atc.pipehandler + PIPEHANDLER_OVERRIDE, PIPEHANDLER_OVERRIDE_RXDETECT);
    if (atc_ph_lock() != 0)
        return -1;
    atc_ph_set_mux(PIPEHANDLER_MUX_CTRL_DATA_USB4, PIPEHANDLER_MUX_CTRL_CLK_USB4);
    clear32(atc.pipehandler + PIPEHANDLER_OVERRIDE, PIPEHANDLER_OVERRIDE_RXVALID);
    clear32(atc.pipehandler + PIPEHANDLER_OVERRIDE, PIPEHANDLER_OVERRIDE_RXDETECT);
    return atc_ph_unlock();
}

static int atc_ph_dummy(void) {
    if (atc_ph_check_unlock() != 0)
        return -1;
    clear32(atc.pipehandler + PIPEHANDLER_OVERRIDE_VALUES,
            PIPEHANDLER_OVERRIDE_VAL_RXDETECT0 | PIPEHANDLER_OVERRIDE_VAL_RXDETECT1);
    set32(atc.pipehandler + PIPEHANDLER_OVERRIDE, PIPEHANDLER_OVERRIDE_RXVALID);
    set32(atc.pipehandler + PIPEHANDLER_OVERRIDE, PIPEHANDLER_OVERRIDE_RXDETECT);
    if (atc_ph_lock() != 0)
        return -1;
    atc_ph_set_mux(PIPEHANDLER_MUX_CTRL_DATA_DUMMY, PIPEHANDLER_MUX_CTRL_CLK_DUMMY);
    if (atc_ph_unlock() != 0)
        return -1;
    mask32(atc.pipehandler + PIPEHANDLER_NONSELECTED_OVERRIDE,
           PIPEHANDLER_NATIVE_POWER_DOWN, FIELD_PREP(PIPEHANDLER_NATIVE_POWER_DOWN, 2));
    set32(atc.pipehandler + PIPEHANDLER_NONSELECTED_OVERRIDE, PIPEHANDLER_NATIVE_RESET);
    return 0;
}

/* Power up the shared ATCPHY common block and bring all four SS lanes into
 * USB4 (or Thunderbolt dummy-PHY) mode. The Type-C mux/PD path must call
 * this before ACIO is started; enabled only for a negotiated USB4/TB cable. */
int atc_usb4_init_idx(int atc_idx, int usb4) {
    if (atc_idx < 0 || atc_idx >= 4)
        return -1;
    atc_active = &atc_states[atc_idx];
    int target_mode = usb4 ? 2 : 1;
    if (atc.initialized && atc.mode == target_mode)
        return 0;
    memset(&atc, 0, sizeof(atc));
    atc_cur_idx = atc_idx;
    u64 core = atc_idx == 0 ? 0x403000000ULL :
            (atc_idx == 1 ? 0x40b000000ULL : 0x41b000000ULL);
    u64 axi2af = atc_idx == 0 ? 0x400000000ULL :
            (atc_idx == 1 ? 0x408000000ULL : 0x418000000ULL);
    u64 usb2phy = atc_idx == 0 ? 0x402a90000ULL :
            (atc_idx == 1 ? 0x40aa90000ULL : 0x41aa90000ULL);
    u64 pipehandler = atc_idx == 0 ? 0x402a84000ULL :
            (atc_idx == 1 ? 0x40aa84000ULL : 0x41aa84000ULL);
    atc.core = (uintptr_t)m4_map_mmio(core, 0x4c000);
    atc.lpdptx = (uintptr_t)m4_map_mmio(core + 0x50000ULL, 0x8000);
    atc.axi2af = (uintptr_t)m4_map_mmio(axi2af, 0x8000);
    atc.usb2phy = (uintptr_t)m4_map_mmio(usb2phy, 0x4000);
    atc.pipehandler = (uintptr_t)m4_map_mmio(pipehandler, 0x4000);
    if (!atc.core || !atc.lpdptx || !atc.axi2af || !atc.usb2phy || !atc.pipehandler)
        return -1;
    atc.current_rate = -1;
    usb2_power_on();
    cset(ATCPHY_MISC, ATCPHY_MISC_RESET_N);
    cset(ATCPHY_POWER_CTRL, ATCPHY_POWER_SLEEP_SMALL);
    if (poll32(atc.core + ATCPHY_POWER_STAT, ATCPHY_POWER_SLEEP_SMALL,
               ATCPHY_POWER_SLEEP_SMALL, 100000))
        return -1;
    cset(ATCPHY_POWER_CTRL, ATCPHY_POWER_SLEEP_BIG);
    if (poll32(atc.core + ATCPHY_POWER_STAT, ATCPHY_POWER_SLEEP_BIG,
               ATCPHY_POWER_SLEEP_BIG, 100000))
        return -1;
    cclear(ATCPHY_POWER_CTRL, ATCPHY_POWER_CLAMP_EN);
    cset(ATCPHY_POWER_CTRL, ATCPHY_POWER_APB_RESET_N);
    cset(ATCPHY_MISC, ATCPHY_MISC_T8130_UNK3);
    apply_tunables(atc.axi2af, atc_tun_axi2af, atc_tun_axi2af_count);
    apply_tunables(atc.core, atc_tun_common_b, atc_tun_common_b_count);
    apply_tunables(atc.core, atc_tun_lane0_cio,
                   sizeof(atc_tun_lane0_cio) / sizeof(atc_tun_lane0_cio[0]));
    apply_tunables(atc.core, atc_tun_lane1_cio,
                   sizeof(atc_tun_lane1_cio) / sizeof(atc_tun_lane1_cio[0]));
    cset(ATCPHY_POWER_CTRL, ATCPHY_POWER_PHY_RESET_N);
    udelay(100);
    cset(ACIOPHY_CFG0, ACIOPHY_CFG0_COMMON_SMALL);
    cset(ACIOPHY_CFG0, ACIOPHY_CFG0_COMMON_SMALL_OV);
    udelay(1);
    cset(ACIOPHY_CFG0, ACIOPHY_CFG0_COMMON_BIG);
    cset(ACIOPHY_CFG0, ACIOPHY_CFG0_COMMON_BIG_OV);
    udelay(1);
    cclear(ACIOPHY_CFG0, ACIOPHY_CFG0_COMMON_CLAMP);
    cset(ACIOPHY_CFG0, ACIOPHY_CFG0_COMMON_CLAMP_OV);
    udelay(1);
    cset(AUS_COMMON_SHIM_BLK_BIAS, AUS_COMMON_SHIM_BGBIAS_OV);
    udelay(15);
    if (poll32(atc.core + AUS_COMMON_DIG_RCAL1, AUS_COMMON_DIG_RCAL1_DONE,
               AUS_COMMON_DIG_RCAL1_DONE, 100000))
        return -1;
    /* All lanes in USB4 mode (ACIOPHY_LANE_MODE_USB4 == 0). */
    cmask(ACIOPHY_LANE_MODE_T8122,
          ACIOPHY_LANE_MODE_RX0 | ACIOPHY_LANE_MODE_TX0 |
          ACIOPHY_LANE_MODE_RX1 | ACIOPHY_LANE_MODE_TX1, 0);
    int flip = 0;
    int pd_idx = atc_idx == 0 ? 0 : (atc_idx == 1 ? 1 : 2);
    int have_orient = bsp_usbpd_orientation(pd_idx, &flip) == 0;
    cmask(ACIOPHY_CROSSBAR_T8122, ACIOPHY_CROSSBAR_PROTOCOL,
          FIELD_PREP(ACIOPHY_CROSSBAR_PROTOCOL,
                     (have_orient && flip) ? 1u : 0u));
    cclear(ATCPHY_MISC, ATCPHY_MISC_LANE_SWAP);
    cmask(ACIOPHY_CROSSBAR_T8122, ACIOPHY_CROSSBAR_DP_SINGLE_PMA, 0);
    cclear(ACIOPHY_CROSSBAR_T8122, ACIOPHY_CROSSBAR_DP_BOTH_PMA);
    cset(ATCPHY_POWER_CTRL, ATCPHY_POWER_PHY_RESET_N);
    int pr = usb4 ? atc_ph_usb4() : atc_ph_dummy();
    if (pr != 0) {
        printf("ATC%u: pipehandler USB4/TBT setup failed\n", (unsigned)atc_idx);
        return -1;
    }
    atc.mode = target_mode;
    atc.initialized = 1;
    printf("ATC%u: USB4/TB PHY initialized (pipehandler=%s)\n",
           (unsigned)atc_idx, usb4 ? "USB4" : "TBT-dummy");
    return 0;
}

int atc_dp_init(void) {
    return atc_dp_init_idx(3);
}

int atc_dp_ready(void) {
    return atc_dp_idx >= 0 && atc_states[atc_dp_idx].initialized;
}
