#ifndef AGX_AGX_H
#define AGX_AGX_H

#include <stdint.h>

/* Apple AGX (M4 T8132 / G16G) compute driver API for EwokOS. */

#define AGX_OK            0
#define AGX_ERR_FAILED   (-1)
#define AGX_ERR_TIMEOUT  (-2)
#define AGX_ERR_UNSUPPORTED (-3)

enum {
	AGX_BUF_DST = 0,
	AGX_BUF_SRC = 1,
	AGX_BUF_TMP = 2,
	AGX_BUF_VOUT = 3,
	AGX_BUF_FB = 4,
	AGX_BUF_DEPTH = 5,
	AGX_BUF_POS = 6,
	AGX_BUF_ATTR2 = 7,
	AGX_BUF_TEX = 8,
	AGX_BUF_UNIFORM = 9,
	AGX_BUF_GEAR = 10,
	AGX_BUF_UNIFORM_X = 11,
	AGX_BUF_UNIFORM_R = 12,
	AGX_BUF_UNIFORM_C = 13,
	AGX_BUF_SLOTS = 14
};

/* Shader ids, in the same order as the generated shader table. */
#define AGX_SHADER_FILL       0
#define AGX_SHADER_FILL_ALPHA 1
#define AGX_SHADER_COPY       2
#define AGX_SHADER_BLEND      3
#define AGX_SHADER_SCALE      4
#define AGX_SHADER_XFORM_COLOR    5
#define AGX_SHADER_XFORM_LIT      6
#define AGX_SHADER_XFORM_TEX      7
#define AGX_SHADER_XFORM_TEXCOL   8
#define AGX_SHADER_XFORM_INST     9
#define AGX_SHADER_XFORM_INSTLIT  10
#define AGX_SHADER_RASTER         11
#define AGX_SHADER_RASTER_TEX     12
#define AGX_SHADER_RASTER_TEXCOL  13
#define AGX_SHADER_CLEAR2     14
#define AGX_SHADER_COPY_W30R  15
#define AGX_SHADER_COUNT      16
/* Fused geometry kernels appended to the generated descriptor table. */
#define AGX_SHADER_FUSED_COLOR 35
#define AGX_SHADER_FUSED_TEXCOL 36
#define AGX_SHADER_BLUR       37
#define AGX_SHADER_ROTATE     38
#define AGX_SHADER_TRIANGLE   39
#define AGX_SHADER_SCALE_ALPHA 40

struct agx_fill_params {
	uint32_t dst_base;    /* word offset inside AGX_BUF_DST */
	uint32_t dst_stride;  /* words per row */
	uint32_t x, y, w, h;
	uint32_t color;
};

struct agx_scale_params {
	uint32_t src_base;
	uint32_t src_stride;
	uint32_t dst_base;
	uint32_t dst_stride;
	uint32_t pu, pv;      /* Q15 step coefficients */
	uint32_t w, h;
	uint32_t dx, dy;
};

struct agx_blt_params {
	uint32_t src_base;    /* word offset inside AGX_BUF_SRC */
	uint32_t src_stride;  /* words per row */
	uint32_t dst_base;    /* word offset inside AGX_BUF_DST */
	uint32_t dst_stride;  /* words per row */
	uint32_t sx, sy;
	uint32_t dx, dy;
	uint32_t w, h;
	uint32_t alpha;       /* global alpha 0..255 for the blend shader */
};

struct agx_clear2_params {
	uint32_t w, h;
	uint32_t fb_stride;   /* words per row inside AGX_BUF_DST */
	uint32_t z_stride;    /* words per row inside AGX_BUF_SRC */
	uint32_t fb_color;
	uint32_t z_color;
	uint32_t flags;       /* bit0: fb, bit1: depth */
};

struct agx_scale_alpha_params {
	uint32_t src_base;
	uint32_t src_stride;
	uint32_t dst_base;
	uint32_t dst_stride;
	uint32_t pu, pv;
	uint32_t w, h;
	uint32_t dx, dy;
	uint32_t alpha;
};

struct agx_rotate_params {
	uint32_t src_base;
	uint32_t src_stride;
	uint32_t sw, sh;
	uint32_t dst_base;
	uint32_t dst_stride;
	int32_t dx, dy;
	int32_t dw, dh;
	int32_t degree;
	int32_t cos_fp, sin_fp;
	uint32_t w30r;
};

struct agx_triangle_params {
	uint32_t dst_base;
	uint32_t dst_stride;
	int32_t bx, by;
	int32_t bw, bh;
	uint32_t color;
	int32_t x0, y0, x1, y1, x2, y2;
};

struct agx_blur_params {
	uint32_t dst_base;
	uint32_t dst_stride;
	uint32_t tmp_base;
	uint32_t tmp_stride;
	int32_t rx, ry;
	int32_t w, h;
	uint32_t dir;
	uint32_t radius;
	uint32_t weights[9];
};

int agx_init(void);
int agx_ready(void);
int agx_buf_map(int slot, uint64_t phy, uint32_t bytes, int writable);
void agx_buf_unmap(int slot);
int agx_dispatch(int shader_id, const void *params, uint32_t params_size,
                 uint32_t gx, uint32_t gy, uint32_t gz);

struct agx_job {
	int shader_id;
	uint32_t gx, gy, gz;
	uint32_t lx, ly, lz;   /* optional local-size override (0 = shader default) */
};
int agx_dispatch_batch(const struct agx_job *jobs, uint32_t count);

#endif
