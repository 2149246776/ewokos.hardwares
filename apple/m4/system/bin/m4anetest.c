#include <bsp/bsp_ane.h>
#include <ewoksys/kernel_tic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static uint64_t now_ns(void) {
    uint64_t t = 0;
    kernel_tic_nsec(&t);
    return t;
}

static int run_square(int iters) {
    const bsp_ane_program_t* p = bsp_ane_program(BSP_ANE_PROG_SQUARE);
    static uint8_t in[0x4000], out[0x4000];
    uint16_t* ih = (uint16_t*)in;
    uint16_t pat[4] = { 0x3800, 0x3c00, 0x3e00, 0x4000 }; /* 0.5 1 1.5 2 */
    uint16_t exp[4] = { 0x3400, 0x3c00, 0x4080, 0x4400 }; /* square */
    for (int i = 0; i < 0x4000 / 2; i++)
        ih[i] = pat[i & 3];
    memset(out, 0, sizeof(out));
    const uint8_t* ins[2] = { in, NULL };
    uint8_t* outs[2] = { NULL, out };
    uint64_t fw = 0;
    uint64_t t0 = now_ns();
    for (int i = 0; i < iters; i++) {
        if (bsp_ane_run(p, ins, outs, &fw) != 0) {
            printf("square: run failed at %d (stage=%d)\n", i, bsp_ane_last_stage());
            return -1;
        }
    }
    uint64_t t1 = now_ns();
    uint16_t* oh = (uint16_t*)out;
    int good = 0;
    for (int i = 0; i < 0x4000 / 2; i++)
        if (oh[i] == exp[i & 3]) good++;
    double avg_us = (double)(t1 - t0) / 1000.0 / iters;
    printf("square: iters=%d avg=%.1fus fw=%.1fus match=%d/%d out=%04x %04x %04x %04x\n",
            iters, avg_us, (double)fw / 1000.0, good, 0x4000 / 2,
            oh[0], oh[1], oh[2], oh[3]);
    return good > 0 ? 0 : -1;
}

static int run_conv(int iters) {
    const bsp_ane_program_t* p = bsp_ane_program(BSP_ANE_PROG_CONVRELU);
    static uint8_t in[0x10000], w[0x2000], out[0x10000];
    uint16_t* ih = (uint16_t*)in;
    uint16_t* wh = (uint16_t*)w;
    for (int i = 0; i < 0x10000 / 2; i++) ih[i] = 0x3c00; /* 1.0 */
    for (int i = 0; i < 0x2000 / 2; i++) wh[i] = 0x3c00;
    memset(out, 0, sizeof(out));
    const uint8_t* ins[3] = { in, w, NULL };
    uint8_t* outs[3] = { NULL, NULL, out };
    uint64_t fw = 0;
    uint64_t t0 = now_ns();
    for (int i = 0; i < iters; i++) {
        if (bsp_ane_run(p, ins, outs, &fw) != 0) {
            printf("conv: run failed at %d (stage=%d)\n", i, bsp_ane_last_stage());
            return -1;
        }
    }
    uint64_t t1 = now_ns();
    uint16_t* oh = (uint16_t*)out;
    double avg_us = (double)(t1 - t0) / 1000.0 / iters;
    const double flops = 4194304.0; /* C64 1x1 conv over 512 FP16 positions */
    double host_gflops = flops / (avg_us * 1000.0);
    double fw_gflops = fw ? flops / ((double)fw / 1000.0 * 1000.0) : 0.0;
    printf("conv: iters=%d avg=%.1fus fw=%.1fus out0=%04x host=%.2f GFLOPS fw=%.2f GFLOPS\n",
            iters, avg_us, (double)fw / 1000.0, oh[0], host_gflops, fw_gflops);
    return oh[0] == 0x5400 ? 0 : -1;
}

static int run_pool(int iters) {
    const bsp_ane_program_t* p = bsp_ane_program(BSP_ANE_PROG_MAXPOOL);
    static uint8_t in[0x4000], out[0x4000];
    uint16_t* ih = (uint16_t*)in;
    uint16_t pat[4] = { 0x3800, 0x3c00, 0x3e00, 0x4000 };
    for (int i = 0; i < 0x4000 / 2; i++) ih[i] = pat[i & 3];
    memset(out, 0, sizeof(out));
    const uint8_t* ins[2] = { in, NULL };
    uint8_t* outs[2] = { NULL, out };
    uint64_t fw = 0;
    uint64_t t0 = now_ns();
    for (int i = 0; i < iters; i++) {
        if (bsp_ane_run(p, ins, outs, &fw) != 0) {
            printf("pool: run failed at %d (stage=%d)\n", i, bsp_ane_last_stage());
            return -1;
        }
    }
    uint64_t t1 = now_ns();
    uint16_t* oh = (uint16_t*)out;
    double avg_us = (double)(t1 - t0) / 1000.0 / iters;
    printf("pool: iters=%d avg=%.1fus fw=%.1fus out=%04x %04x %04x %04x\n",
            iters, avg_us, (double)fw / 1000.0, oh[0], oh[1], oh[2], oh[3]);
    return 0;
}

int main(int argc, char** argv) {
    int iters = argc > 1 ? atoi(argv[1]) : 50;
    char mode = argc > 2 ? argv[2][0] : 'a';
    printf("m4anetest: init...\n");
    if (bsp_ane_init() != 0) {
        printf("m4anetest: bsp_ane_init failed stage=%d\n", bsp_ane_last_stage());
        return 1;
    }
    printf("m4anetest: init ok (firmware IPC + 24MHz timer)\n");
    int rs = 0, rc = 0, rp = 0;
    if (mode == 'a' || mode == 's') rs = run_square(iters);
    if (mode == 'a' || mode == 'c') rc = run_conv(iters);
    if (mode == 'a' || mode == 'p') rp = run_pool(iters);
    bsp_ane_shutdown();
    printf("m4anetest: done square=%d conv=%d pool=%d\n", rs, rc, rp);
    return (rs || rc || rp) ? 2 : 0;
}
