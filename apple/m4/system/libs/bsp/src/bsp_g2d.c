/*
 * bsp_g2d.c - M4 Apple AGX compute-based 2D backend.
 *
 * Dispatch happens through libagx (hardware-specific <agx/agx.h>); this file
 * owns argument validation, rect clipping and buffer-slot mapping.  All GPU
 * jobs are serialized here because libagx reuses a single firmware queue and
 * one set of GPU buffer windows.
 */

#include <bsp/bsp_g2d.h>
#include <g2dclient/g2dclient.h>
#include <agx/agx.h>
#include <m4_pgl.h>
#include <ewoksys/klog.h>
#include <ewoksys/dma.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include "bsp_m4_gpu.h"

static int32_t g2d_sin_fp(int32_t degree);
static int32_t g2d_cos_fp(int32_t degree);

/* Also exported to g2dd via its weak symbol reference. */
int32_t bsp_g2d_clean(uint32_t* argb, ewokos_addr_t argb_phy,
		int32_t argb_w, int32_t argb_h,
		int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color);

static pthread_mutex_t g_g2d_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_g2d_state; /* 0 = unprobed, 1 = ready, -1 = unavailable */

static int g2d_ensure_ready(void) {
	if(g_g2d_state == 0) {
		int rc = agx_init();
		g_g2d_state = (rc == 0 && agx_ready()) ? 1 : -1;
		slog("m4 g2d: AGX backend %s\n",
				g_g2d_state == 1 ? "ready" : "unavailable");
	}
	if(g_g2d_state == 1 && !agx_ready()) {
		g_g2d_state = -1;
		slog("m4 g2d: AGX backend stopped - 2D offload disabled\n");
	}
	return g_g2d_state == 1;
}

int bsp_m4_gpu_lock(void) {
	pthread_mutex_lock(&g_g2d_lock);
	if(!g2d_ensure_ready()) {
		pthread_mutex_unlock(&g_g2d_lock);
		return 0;
	}
	return 1;
}

void bsp_m4_gpu_unlock(void) {
	pthread_mutex_unlock(&g_g2d_lock);
}

static int32_t g2d_result(int rc) {
	if(rc == AGX_OK)
		return G2D_OK;
	if(rc == AGX_ERR_TIMEOUT)
		return G2D_ERR_TIMEOUT;
	if(rc == AGX_ERR_UNSUPPORTED)
		return G2D_ERR_NOT_SUPPORTED;
	return G2D_ERR_FAILED;
}

static int32_t g2d_clip_rect(int32_t w, int32_t h,
		int32_t* x, int32_t* y, int32_t* rw, int32_t* rh) {
	if(*x < 0) { *rw += *x; *x = 0; }
	if(*y < 0) { *rh += *y; *y = 0; }
	if(*x + *rw > w) *rw = w - *x;
	if(*y + *rh > h) *rh = h - *y;
	return (*rw > 0 && *rh > 0);
}

static int32_t g2d_clip_dst(int32_t dst_w, int32_t dst_h,
		int32_t* sx, int32_t* sy, int32_t* sw, int32_t* sh,
		int32_t* dx, int32_t* dy, int32_t* dw, int32_t* dh) {
	if(*dx < 0) {
		int32_t cut = (int32_t)((int64_t)(-*dx) * *sw / *dw);
		*sx += cut; *sw -= cut;
		*dw += *dx; *dx = 0;
	}
	if(*dy < 0) {
		int32_t cut = (int32_t)((int64_t)(-*dy) * *sh / *dh);
		*sy += cut; *sh -= cut;
		*dh += *dy; *dy = 0;
	}
	if(*dx + *dw > dst_w) {
		int32_t over = *dx + *dw - dst_w;
		int32_t cut = (int32_t)((int64_t)over * *sw / *dw);
		*dw -= over; *sw -= cut;
	}
	if(*dy + *dh > dst_h) {
		int32_t over = *dy + *dh - dst_h;
		int32_t cut = (int32_t)((int64_t)over * *sh / *dh);
		*dh -= over; *sh -= cut;
	}
	return (*sw > 0 && *sh > 0 && *dw > 0 && *dh > 0);
}

static int32_t g2d_fill_raw(uint32_t* argb, ewokos_addr_t argb_phy,
		int32_t argb_w, int32_t argb_h,
		int32_t x, int32_t y, int32_t w, int32_t h,
		uint32_t color, int shader) {
	uint64_t bytes;
	int base, rc;

	if(argb == NULL || argb_w <= 0 || argb_h <= 0)
		return G2D_ERR_FAILED;
	x = x < 0 ? 0 : x; /* g2dd already clips; stay defensive */
	if(!g2d_clip_rect(argb_w, argb_h, &x, &y, &w, &h))
		return G2D_OK;
	bytes = (uint64_t)argb_w * (uint64_t)argb_h * 4u;
	if(bytes > 0xffffffffULL)
		return G2D_ERR_FAILED;
	pthread_mutex_lock(&g_g2d_lock);
	if(!g2d_ensure_ready()) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_NOT_SUPPORTED;
	}
	if(argb_phy == 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	base = agx_buf_map(AGX_BUF_DST, argb_phy, (uint32_t)bytes, 1);
	if(base < 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	struct agx_fill_params p = {
		.dst_base = (uint32_t)base,
		.dst_stride = (uint32_t)argb_w,
		.x = (uint32_t)x, .y = (uint32_t)y,
		.w = (uint32_t)w, .h = (uint32_t)h,
		.color = color
	};
	rc = agx_dispatch(shader, &p, sizeof(p), (uint32_t)w, (uint32_t)h, 1);
	pthread_mutex_unlock(&g_g2d_lock);
	return g2d_result(rc);
}

int32_t bsp_g2d_init(void) {
	pthread_mutex_lock(&g_g2d_lock);
	(void)g2d_ensure_ready();
	pthread_mutex_unlock(&g_g2d_lock);
	return G2D_OK;
}

uint32_t bsp_g2d_clock_hz(void) {
	return 0;
}

uint32_t bsp_g2d_version(void) {
	return M4_PGL_VERSION;
}

int32_t bsp_g2d_cmd(int argc, char** argv, char* buf, uint32_t len) {
	(void)argc; (void)argv; (void)buf; (void)len;
	return -1;
}

#define G2D_SOLID_DIM 16
static uint32_t* g_solid_va;
static ewokos_addr_t g_solid_phy;
static int g_solid_failed;

/* Raw solid fill/clean through the verified scale kernel.  AGX_SHADER_FILL
   returns G2D_OK without storing anything on Apple9 (the silent no-op that
   left opaque widget backgrounds black); AGX_SHADER_FILL_ALPHA/SCALE both
   store exact 32-bit pixels, and scaling a solid G2D_SOLID_DIM square keeps
   arbitrary alpha bytes intact (fill_alpha can only produce alpha=0xff). */
static int32_t g2d_fill_solid(uint32_t* argb, ewokos_addr_t argb_phy,
		int32_t argb_w, int32_t argb_h,
		int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
	uint64_t bytes;
	int sb, db, rc;
	const uint32_t solid_px = (uint32_t)(G2D_SOLID_DIM * G2D_SOLID_DIM);

	if(argb == NULL || argb_w <= 0 || argb_h <= 0)
		return G2D_ERR_FAILED;
	if(!g2d_clip_rect(argb_w, argb_h, &x, &y, &w, &h))
		return G2D_OK;
	bytes = (uint64_t)argb_w * (uint64_t)argb_h * 4u;
	if(bytes > 0xffffffffULL)
		return G2D_ERR_FAILED;
	pthread_mutex_lock(&g_g2d_lock);
	if(!g2d_ensure_ready()) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_NOT_SUPPORTED;
	}
	if(argb_phy == 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	if(g_solid_va == NULL && !g_solid_failed) {
		ewokos_addr_t va = dma_alloc(solid_px * 4u);
		ewokos_addr_t phy = va ? dma_phy_addr(va) : 0;
		if(va != 0 && phy != 0) {
			g_solid_va = (uint32_t*)(uintptr_t)va;
			g_solid_phy = phy;
		}
		else {
			if(va != 0)
				dma_free(va);
			g_solid_failed = 1;
		}
	}
	if(g_solid_va == NULL) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	for(uint32_t i = 0; i < solid_px; i++)
		g_solid_va[i] = color;
	__asm__ volatile("dsb sy" ::: "memory");
	sb = agx_buf_map(AGX_BUF_SRC, g_solid_phy, solid_px * 4u, 0);
	if(sb < 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	db = agx_buf_map(AGX_BUF_DST, argb_phy, (uint32_t)bytes, 1);
	if(db < 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	struct agx_scale_params p = {
		.src_base = (uint32_t)sb,
		.src_stride = G2D_SOLID_DIM,
		.dst_base = (uint32_t)db,
		.dst_stride = (uint32_t)argb_w,
		.pu = 0, .pv = 0,
		.w = (uint32_t)w, .h = (uint32_t)h,
		.dx = (uint32_t)x, .dy = (uint32_t)y
	};
	rc = agx_dispatch(AGX_SHADER_SCALE, &p, sizeof(p),
			(uint32_t)w, (uint32_t)h, 1);
	pthread_mutex_unlock(&g_g2d_lock);
	return g2d_result(rc);
}

int32_t bsp_g2d_fill(uint32_t* argb, ewokos_addr_t argb_phy,
		int32_t argb_w, int32_t argb_h,
		int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
	if(((color >> 24) & 0xffu) == 0xffu)
		return g2d_fill_raw(argb, argb_phy, argb_w, argb_h, x, y, w, h,
				color, AGX_SHADER_FILL_ALPHA);
	return g2d_fill_solid(argb, argb_phy, argb_w, argb_h, x, y, w, h, color);
}

int32_t bsp_g2d_clean(uint32_t* argb, ewokos_addr_t argb_phy,
		int32_t argb_w, int32_t argb_h,
		int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
	return g2d_fill_solid(argb, argb_phy, argb_w, argb_h, x, y, w, h, color);
}

int32_t bsp_g2d_fill_alpha(uint32_t* argb, ewokos_addr_t argb_phy,
		int32_t argb_w, int32_t argb_h,
		int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
	if(((color >> 24) & 0xffu) == 0)
		return G2D_OK;
	return g2d_fill_raw(argb, argb_phy, argb_w, argb_h, x, y, w, h,
			color, AGX_SHADER_FILL_ALPHA);
}

int32_t bsp_g2d_fill_triangle(uint32_t* argb, ewokos_addr_t argb_phy,
		int32_t argb_w, int32_t argb_h,
		int32_t x1, int32_t y1, int32_t x2, int32_t y2,
		int32_t x3, int32_t y3, uint32_t color) {
	uint64_t bytes;
	int x0 = x1, y0 = y1, xa = x2, ya = y2, xb = x3, yb = y3;
	int t;
	int minx, maxx, miny, maxy, bw, bh;
	int base, rc;
	struct agx_triangle_params p;

	if(argb == NULL || argb_w <= 0 || argb_h <= 0)
		return G2D_ERR_FAILED;
	if(((color >> 24) & 0xffu) == 0)
		return G2D_OK;
	if(y0 > ya) { t = x0; x0 = xa; xa = t; t = y0; y0 = ya; ya = t; }
	if(y0 > yb) { t = x0; x0 = xb; xb = t; t = y0; y0 = yb; yb = t; }
	if(ya > yb) { t = xa; xa = xb; xb = t; t = ya; ya = yb; yb = t; }
	if(yb == y0)
		return G2D_OK;
	minx = x0 < xa ? x0 : xa;
	if(xb < minx) minx = xb;
	maxx = x0 > xa ? x0 : xa;
	if(xb > maxx) maxx = xb;
	miny = y0 > 0 ? y0 : 0;
	maxy = yb < argb_h - 1 ? yb : argb_h - 1;
	if(minx < 0) minx = 0;
	if(maxx > argb_w - 1) maxx = argb_w - 1;
	if(minx > maxx || miny > maxy)
		return G2D_OK;
	bw = maxx - minx + 1;
	bh = maxy - miny + 1;
	bytes = (uint64_t)argb_w * (uint64_t)argb_h * 4u;
	if(bytes > 0xffffffffULL || argb_phy == 0)
		return G2D_ERR_FAILED;

	pthread_mutex_lock(&g_g2d_lock);
	if(!g2d_ensure_ready()) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_NOT_SUPPORTED;
	}
	base = agx_buf_map(AGX_BUF_DST, argb_phy, (uint32_t)bytes, 1);
	if(base < 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	p.dst_base = (uint32_t)base;
	p.dst_stride = (uint32_t)argb_w;
	p.bx = minx; p.by = miny;
	p.bw = bw; p.bh = bh;
	p.color = color;
	p.x0 = x0; p.y0 = y0;
	p.x1 = xa; p.y1 = ya;
	p.x2 = xb; p.y2 = yb;
	rc = agx_dispatch(AGX_SHADER_TRIANGLE, &p, sizeof(p),
			(uint32_t)bw, (uint32_t)bh, 1);
	pthread_mutex_unlock(&g_g2d_lock);
	return g2d_result(rc);
}

static int32_t g2d_blt_common(uint32_t* argb_src, ewokos_addr_t src_phy,
		int32_t src_w, int32_t src_h,
		int32_t sx, int32_t sy, int32_t sw, int32_t sh,
		uint32_t* argb_dst, ewokos_addr_t dst_phy,
		int32_t dst_w, int32_t dst_h,
		int32_t dx, int32_t dy, int32_t dw, int32_t dh,
		uint8_t alpha, int use_alpha) {
	uint64_t src_span, dst_span;
	int sb, db, rc;
	int shader = use_alpha ? AGX_SHADER_BLEND : AGX_SHADER_COPY;

	if(argb_src == NULL || argb_dst == NULL ||
			src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0 ||
			sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0)
		return G2D_ERR_FAILED;
	if(use_alpha && alpha == 0)
		return G2D_OK;
	if(argb_src == argb_dst)
		return G2D_ERR_FAILED;
	if(!g2d_clip_dst(dst_w, dst_h, &sx, &sy, &sw, &sh, &dx, &dy, &dw, &dh))
		return G2D_OK;
	if(sx < 0 || sy < 0 || sx + sw > src_w || sy + sh > src_h)
		return G2D_ERR_FAILED;
	src_span = (uint64_t)src_w * (uint64_t)src_h * 4u;
	dst_span = (uint64_t)dst_w * (uint64_t)dst_h * 4u;
	if(src_span > 0xffffffffULL || dst_span > 0xffffffffULL)
		return G2D_ERR_FAILED;
	if(src_phy < dst_phy + dst_span && dst_phy < src_phy + src_span)
		return G2D_ERR_FAILED; /* overlap: let the client order the copy */

	pthread_mutex_lock(&g_g2d_lock);
	if(!g2d_ensure_ready()) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_NOT_SUPPORTED;
	}
	if(src_phy == 0 || dst_phy == 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	sb = agx_buf_map(AGX_BUF_SRC, src_phy, (uint32_t)src_span, 0);
	if(sb < 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	db = agx_buf_map(AGX_BUF_DST, dst_phy, (uint32_t)dst_span, 1);
	if(db < 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	if(sw != dw || sh != dh) {
		/* Q15 nearest-neighbour scale with source crop in src_base and
		   destination offset dx/dy; alpha path fuses global alpha blend. */
		uint32_t pu = (dw > 1) ? (uint32_t)((((int64_t)(sw - 1) << 15) + dw - 2) / (dw - 1)) : 0u;
		uint32_t pv = (dh > 1) ? (uint32_t)((((int64_t)(sh - 1) << 15) + dh - 2) / (dh - 1)) : 0u;
		if(use_alpha) {
			struct agx_scale_alpha_params p = {
				.src_base = (uint32_t)(sb + sy * src_w + sx),
				.src_stride = (uint32_t)src_w,
				.dst_base = (uint32_t)db,
				.dst_stride = (uint32_t)dst_w,
				.pu = pu, .pv = pv,
				.w = (uint32_t)dw, .h = (uint32_t)dh,
				.dx = (uint32_t)dx, .dy = (uint32_t)dy,
				.alpha = alpha
			};
			rc = agx_dispatch(AGX_SHADER_SCALE_ALPHA, &p, sizeof(p),
					(uint32_t)dw, (uint32_t)dh, 1);
		} else {
			struct agx_scale_params p = {
				.src_base = (uint32_t)(sb + sy * src_w + sx),
				.src_stride = (uint32_t)src_w,
				.dst_base = (uint32_t)db,
				.dst_stride = (uint32_t)dst_w,
				.pu = pu, .pv = pv,
				.w = (uint32_t)dw, .h = (uint32_t)dh,
				.dx = (uint32_t)dx, .dy = (uint32_t)dy
			};
			rc = agx_dispatch(AGX_SHADER_SCALE, &p, sizeof(p),
					(uint32_t)dw, (uint32_t)dh, 1);
		}
	}
	else {
		struct agx_blt_params p = {
			.src_base = (uint32_t)sb,
			.src_stride = (uint32_t)src_w,
			.dst_base = (uint32_t)db,
			.dst_stride = (uint32_t)dst_w,
			.sx = (uint32_t)sx, .sy = (uint32_t)sy,
			.dx = (uint32_t)dx, .dy = (uint32_t)dy,
			.w = (uint32_t)dw, .h = (uint32_t)dh,
			.alpha = use_alpha ? alpha : 0xffu
		};
		rc = agx_dispatch(shader, &p, sizeof(p), (uint32_t)dw, (uint32_t)dh, 1);
	}
	pthread_mutex_unlock(&g_g2d_lock);
	return g2d_result(rc);
}

int32_t bsp_g2d_blt(uint32_t* argb_src, ewokos_addr_t src_phy,
		int32_t src_w, int32_t src_h,
		int32_t sx, int32_t sy, int32_t sw, int32_t sh,
		uint32_t* argb_dst, ewokos_addr_t dst_phy,
		int32_t dst_w, int32_t dst_h,
		int32_t dx, int32_t dy, int32_t dw, int32_t dh) {
	return g2d_blt_common(argb_src, src_phy, src_w, src_h,
			sx, sy, sw, sh, argb_dst, dst_phy, dst_w, dst_h,
			dx, dy, dw, dh, 0xff, 0);
}

int32_t bsp_g2d_blt_alpha(uint32_t* argb_src, ewokos_addr_t src_phy,
		int32_t src_w, int32_t src_h,
		int32_t sx, int32_t sy, int32_t sw, int32_t sh,
		uint32_t* argb_dst, ewokos_addr_t dst_phy,
		int32_t dst_w, int32_t dst_h,
		int32_t dx, int32_t dy, int32_t dw, int32_t dh, uint8_t alpha) {
	return g2d_blt_common(argb_src, src_phy, src_w, src_h,
			sx, sy, sw, sh, argb_dst, dst_phy, dst_w, dst_h,
			dx, dy, dw, dh, alpha, 1);
}

int32_t bsp_g2d_blt_phy(uint32_t* argb_src, ewokos_addr_t src_phy,
		int32_t src_w, int32_t src_h,
		int32_t sx, int32_t sy, int32_t sw, int32_t sh,
		ewokos_addr_t dst_phy, uint32_t dst_size,
		int32_t dst_w, int32_t dst_h, uint32_t dst_pitch,
		int32_t dx, int32_t dy, int32_t dw, int32_t dh) {
	uint64_t src_span;
	uint64_t dst_need;
	int sb, db, rc;

	if(argb_src == NULL || src_w <= 0 || src_h <= 0 ||
			dst_w <= 0 || dst_h <= 0 || sw <= 0 || sh <= 0 ||
			dw <= 0 || dh <= 0)
		return G2D_ERR_FAILED;
	if(dst_pitch < (uint32_t)dst_w * 4u || (dst_pitch & 3u) != 0 ||
			dst_size == 0 || dst_phy == 0)
		return G2D_ERR_FAILED;
	dst_need = (uint64_t)(dst_h - 1) * dst_pitch + (uint64_t)dst_w * 4u;
	if(dst_need > dst_size)
		return G2D_ERR_FAILED;
	if(!g2d_clip_dst(dst_w, dst_h, &sx, &sy, &sw, &sh, &dx, &dy, &dw, &dh))
		return G2D_OK;
	if(sx < 0 || sy < 0 || sx + sw > src_w || sy + sh > src_h)
		return G2D_ERR_FAILED;
	src_span = (uint64_t)src_w * (uint64_t)src_h * 4u;
	if(src_span > 0xffffffffULL || src_phy == 0)
		return G2D_ERR_FAILED;

	pthread_mutex_lock(&g_g2d_lock);
	if(!g2d_ensure_ready()) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_NOT_SUPPORTED;
	}
	sb = agx_buf_map(AGX_BUF_SRC, src_phy, (uint32_t)src_span, 0);
	if(sb < 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	db = agx_buf_map(AGX_BUF_DST, dst_phy, dst_size, 1);
	if(db < 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	struct agx_blt_params p = {
		.src_base = (uint32_t)sb,
		.src_stride = (uint32_t)src_w,
		.dst_base = (uint32_t)db,
		.dst_stride = (dst_pitch / 4u),
		.sx = (uint32_t)sx, .sy = (uint32_t)sy,
		.dx = (uint32_t)dx, .dy = (uint32_t)dy,
		.w = (uint32_t)dw, .h = (uint32_t)dh,
		.alpha = 0xffu
	};
	rc = agx_dispatch(AGX_SHADER_COPY_W30R, &p, sizeof(p),
			(uint32_t)dw, (uint32_t)dh, 1);
	pthread_mutex_unlock(&g_g2d_lock);
	return g2d_result(rc);
}
int32_t bsp_g2d_rotate_phy(uint32_t* argb_src, ewokos_addr_t src_phy,
		int32_t src_w, int32_t src_h,
		int32_t sx, int32_t sy, int32_t sw, int32_t sh,
		ewokos_addr_t dst_phy, uint32_t dst_size,
		int32_t dst_w, int32_t dst_h, uint32_t dst_pitch,
		int32_t dx, int32_t dy, int32_t degree) {
	uint64_t src_span, dst_need;
	int rw = 0, rh = 0, sb, db, rc;
	struct agx_rotate_params p;

	if(argb_src == NULL || src_w <= 0 || src_h <= 0 ||
			sw <= 0 || sh <= 0 || dst_w <= 0 || dst_h <= 0 ||
			dst_phy == 0 || dst_size == 0 || dst_pitch < (uint32_t)dst_w * 4u ||
			(dst_pitch & 3u) != 0 || dx < 0 || dy < 0)
		return G2D_ERR_FAILED;
	if(sx < 0 || sy < 0 || sx > src_w - sw || sy > src_h - sh)
		return G2D_ERR_FAILED;
	degree = ((degree % 360) + 360) % 360;
	if(degree != 90 && degree != 180 && degree != 270)
		return G2D_ERR_FAILED;
	bsp_g2d_rotated_size(sw, sh, degree, &rw, &rh);
	if(rw <= 0 || rh <= 0 || dx > dst_w - rw || dy > dst_h - rh)
		return G2D_ERR_FAILED;
	dst_need = (uint64_t)(dst_h - 1) * dst_pitch + (uint64_t)dst_w * 4u;
	if(dst_need > dst_size)
		return G2D_ERR_FAILED;
	src_span = (uint64_t)src_w * (uint64_t)src_h * 4u;
	if(src_span > 0xffffffffULL || src_phy == 0)
		return G2D_ERR_FAILED;

	pthread_mutex_lock(&g_g2d_lock);
	if(!g2d_ensure_ready()) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_NOT_SUPPORTED;
	}
	sb = agx_buf_map(AGX_BUF_SRC, src_phy, (uint32_t)src_span, 0);
	if(sb < 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	db = agx_buf_map(AGX_BUF_DST, dst_phy, dst_size, 1);
	if(db < 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	p.src_base = (uint32_t)(sb + sy * src_w + sx);
	p.src_stride = (uint32_t)src_w;
	p.sw = (uint32_t)sw; p.sh = (uint32_t)sh;
	p.dst_base = (uint32_t)db;
	p.dst_stride = dst_pitch / 4u;
	p.dx = dx; p.dy = dy;
	p.dw = rw; p.dh = rh;
	p.degree = degree;
	p.cos_fp = g2d_cos_fp(degree);
	p.sin_fp = g2d_sin_fp(degree);
	p.w30r = 1u;
	rc = agx_dispatch(AGX_SHADER_ROTATE, &p, sizeof(p),
			(uint32_t)rw, (uint32_t)rh, 1);
	pthread_mutex_unlock(&g_g2d_lock);
	return g2d_result(rc);
}

int32_t bsp_g2d_scale_to(uint32_t* argb_src, ewokos_addr_t src_phy,
		int32_t src_w, int32_t src_h,
		uint32_t* argb_dst, ewokos_addr_t dst_phy,
		int32_t dst_w, int32_t dst_h) {
	uint64_t src_span, dst_span;
	uint32_t pu, pv;
	int sb, db, rc;

	if(argb_src == NULL || argb_dst == NULL ||
			src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0)
		return G2D_ERR_FAILED;
	if(argb_src == argb_dst)
		return G2D_ERR_FAILED;
	src_span = (uint64_t)src_w * (uint64_t)src_h * 4u;
	dst_span = (uint64_t)dst_w * (uint64_t)dst_h * 4u;
	if(src_span > 0xffffffffULL || dst_span > 0xffffffffULL)
		return G2D_ERR_FAILED;
	if(src_phy < dst_phy + dst_span && dst_phy < src_phy + src_span)
		return G2D_ERR_FAILED;
	pu = dst_w > 1 ? (uint32_t)((((int64_t)(src_w - 1) << 15) + dst_w - 2) / (dst_w - 1)) : 0u;
	pv = dst_h > 1 ? (uint32_t)((((int64_t)(src_h - 1) << 15) + dst_h - 2) / (dst_h - 1)) : 0u;

	pthread_mutex_lock(&g_g2d_lock);
	if(!g2d_ensure_ready()) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_NOT_SUPPORTED;
	}
	if(src_phy == 0 || dst_phy == 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	sb = agx_buf_map(AGX_BUF_SRC, src_phy, (uint32_t)src_span, 0);
	if(sb < 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	db = agx_buf_map(AGX_BUF_DST, dst_phy, (uint32_t)dst_span, 1);
	if(db < 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	struct agx_scale_params p = {
		.src_base = (uint32_t)sb,
		.src_stride = (uint32_t)src_w,
		.dst_base = (uint32_t)db,
		.dst_stride = (uint32_t)dst_w,
		.pu = pu, .pv = pv,
		.w = (uint32_t)dst_w, .h = (uint32_t)dst_h,
		.dx = 0, .dy = 0
	};
	rc = agx_dispatch(AGX_SHADER_SCALE, &p, sizeof(p),
			(uint32_t)dst_w, (uint32_t)dst_h, 1);
	pthread_mutex_unlock(&g_g2d_lock);
	return g2d_result(rc);
}

int32_t bsp_g2d_rotate(uint32_t* argb_src, ewokos_addr_t src_phy,
		int32_t src_w, int32_t src_h,
		uint32_t* argb_dst, ewokos_addr_t dst_phy,
		int32_t dst_w, int32_t dst_h, int32_t degree) {
	uint64_t src_span, dst_span;
	int rw = 0, rh = 0, sb, db, rc;
	struct agx_rotate_params p;

	if(argb_src == NULL || argb_dst == NULL ||
			src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0)
		return G2D_ERR_FAILED;
	degree = ((degree % 360) + 360) % 360;
	bsp_g2d_rotated_size(src_w, src_h, degree, &rw, &rh);
	if(rw != dst_w || rh != dst_h)
		return G2D_ERR_FAILED;
	if(argb_src == argb_dst || src_phy == dst_phy)
		return G2D_ERR_FAILED;
	src_span = (uint64_t)src_w * (uint64_t)src_h * 4u;
	dst_span = (uint64_t)dst_w * (uint64_t)dst_h * 4u;
	if(src_span > 0xffffffffULL || dst_span > 0xffffffffULL ||
			src_phy == 0 || dst_phy == 0)
		return G2D_ERR_FAILED;
	if(src_phy < dst_phy + dst_span && dst_phy < src_phy + src_span)
		return G2D_ERR_FAILED;

	pthread_mutex_lock(&g_g2d_lock);
	if(!g2d_ensure_ready()) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_NOT_SUPPORTED;
	}
	sb = agx_buf_map(AGX_BUF_SRC, src_phy, (uint32_t)src_span, 0);
	if(sb < 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	db = agx_buf_map(AGX_BUF_DST, dst_phy, (uint32_t)dst_span, 1);
	if(db < 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	p.src_base = (uint32_t)sb;
	p.src_stride = (uint32_t)src_w;
	p.sw = (uint32_t)src_w; p.sh = (uint32_t)src_h;
	p.dst_base = (uint32_t)db;
	p.dst_stride = (uint32_t)dst_w;
	p.dx = 0; p.dy = 0;
	p.dw = dst_w; p.dh = dst_h;
	p.degree = degree;
	p.cos_fp = g2d_cos_fp(degree);
	p.sin_fp = g2d_sin_fp(degree);
	p.w30r = 0;
	rc = agx_dispatch(AGX_SHADER_ROTATE, &p, sizeof(p),
			(uint32_t)dst_w, (uint32_t)dst_h, 1);
	pthread_mutex_unlock(&g_g2d_lock);
	return g2d_result(rc);
}

int32_t bsp_g2d_gaussian_blur(uint32_t* argb, ewokos_addr_t argb_phy,
		uint32_t* tmp, ewokos_addr_t tmp_phy,
		int32_t argb_w, int32_t argb_h,
		int32_t rect_x, int32_t rect_y,
		int32_t rect_w, int32_t rect_h, int32_t radius) {
	static const uint32_t wk[5][9] = {
		{0},
		{6980, 51576, 6980},
		{3571, 16004, 26386, 16004, 3571},
		{2401, 7293, 14205, 17738, 14205, 7293, 2401},
		{1811, 4344, 8115, 11808, 13380, 11808, 8115, 4344, 1811}
	};
	int stages[32], ns = 0, rem, k;
	uint64_t canvas_bytes, tmp_bytes;
	int sb, tb, stage, rc;

	if(argb == NULL || tmp == NULL || argb_w <= 0 || argb_h <= 0 ||
			rect_w <= 0 || rect_h <= 0 || radius <= 0)
		return G2D_ERR_FAILED;
	if(rect_x < 0) { rect_w += rect_x; rect_x = 0; }
	if(rect_y < 0) { rect_h += rect_y; rect_y = 0; }
	if(rect_x + rect_w > argb_w) rect_w = argb_w - rect_x;
	if(rect_y + rect_h > argb_h) rect_h = argb_h - rect_y;
	if(rect_w <= 0 || rect_h <= 0 || argb_phy == 0 || tmp_phy == 0)
		return G2D_ERR_FAILED;
	rem = radius * radius;
	if(rem <= 0)
		return G2D_ERR_FAILED;
	while(rem > 0) {
		if(ns >= (int)(sizeof(stages) / sizeof(stages[0])))
			return G2D_ERR_FAILED;
		k = 4;
		while(k * k > rem) k--;
		/* greedy integer radius decomposition: r4+r4+r2 for r=6 */
		while(rem - k * k > 0 && k < 4) k++;
		while(k * k > rem) k--;
		stages[ns++] = k;
		rem -= k * k;
	}
	canvas_bytes = (uint64_t)argb_w * (uint64_t)argb_h * 4u;
	tmp_bytes = (uint64_t)(rect_h - 1) * (uint64_t)argb_w * 4u +
			(uint64_t)rect_w * 4u;
	if(canvas_bytes > 0xffffffffULL || tmp_bytes > 0xffffffffULL)
		return G2D_ERR_FAILED;

	pthread_mutex_lock(&g_g2d_lock);
	if(!g2d_ensure_ready()) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_NOT_SUPPORTED;
	}
	sb = agx_buf_map(AGX_BUF_DST, argb_phy, (uint32_t)canvas_bytes, 1);
	if(sb < 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	tb = agx_buf_map(AGX_BUF_TMP, tmp_phy, (uint32_t)tmp_bytes, 1);
	if(tb < 0) {
		pthread_mutex_unlock(&g_g2d_lock);
		return G2D_ERR_FAILED;
	}
	rc = AGX_OK;
	for(stage = 0; stage < ns && rc == AGX_OK; stage++) {
		int dir;
		for(dir = 0; dir < 2; dir++) {
			struct agx_blur_params p;
			memset(&p, 0, sizeof(p));
			p.dst_base = (uint32_t)sb;
			p.dst_stride = (uint32_t)argb_w;
			p.tmp_base = (uint32_t)tb;
			p.tmp_stride = (uint32_t)argb_w;
			p.rx = rect_x; p.ry = rect_y;
			p.w = rect_w; p.h = rect_h;
			p.dir = (uint32_t)dir;
			p.radius = (uint32_t)stages[stage];
			{
				unsigned i;
				for(i = 0; i < 9; i++)
					p.weights[i] = wk[stages[stage]][i];
			}
			rc = agx_dispatch(AGX_SHADER_BLUR, &p, sizeof(p),
					(uint32_t)rect_w, (uint32_t)rect_h, 1);
			if(rc != AGX_OK)
				break;
		}
	}
	pthread_mutex_unlock(&g_g2d_lock);
	return g2d_result(rc);
}

/* Fixed-point trig table copied from system/platform/aarch64/src/g2d_arch.c;
   kept here so the geometry helper matches the CPU reference bit-for-bit. */
#define G2D_FP_BITS 14
#define G2D_FP_ONE  (1 << G2D_FP_BITS)
static const int16_t g2d_sin_table[91] = {
	0, 286, 572, 857, 1143, 1428, 1713, 1997,
	2280, 2563, 2845, 3126, 3406, 3686, 3964, 4240,
	4516, 4790, 5063, 5334, 5604, 5872, 6138, 6402,
	6664, 6924, 7182, 7438, 7692, 7943, 8192, 8438,
	8682, 8923, 9162, 9397, 9630, 9860, 10087, 10311,
	10531, 10749, 10963, 11174, 11381, 11585, 11786, 11982,
	12176, 12365, 12551, 12733, 12911, 13085, 13255, 13421,
	13583, 13741, 13894, 14044, 14189, 14330, 14466, 14598,
	14726, 14849, 14968, 15082, 15191, 15296, 15396, 15491,
	15582, 15668, 15749, 15826, 15897, 15964, 16026, 16083,
	16135, 16182, 16225, 16262, 16294, 16322, 16344, 16362,
	16374, 16382, 16384
};

static int32_t g2d_norm_degree(int32_t degree) {
	return ((degree % 360) + 360) % 360;
}

static int32_t g2d_sin_fp(int32_t degree) {
	degree = g2d_norm_degree(degree);
	if(degree <= 90)
		return g2d_sin_table[degree];
	if(degree <= 180)
		return g2d_sin_table[180 - degree];
	if(degree <= 270)
		return -g2d_sin_table[degree - 180];
	return -g2d_sin_table[360 - degree];
}

static int32_t g2d_cos_fp(int32_t degree) {
	return g2d_sin_fp(degree + 90);
}

int32_t bsp_g2d_rotated_size(int32_t src_w, int32_t src_h, int32_t degree,
		int32_t* dst_w, int32_t* dst_h) {
	int32_t c, s, w, h;
	if(dst_w == NULL || dst_h == NULL)
		return 0;
	*dst_w = 0;
	*dst_h = 0;
	if(src_w <= 0 || src_h <= 0)
		return 0;
	degree = g2d_norm_degree(degree);
	if(degree % 90 == 0) {
		if(degree == 90 || degree == 270) {
			*dst_w = src_h;
			*dst_h = src_w;
		}
		else {
			*dst_w = src_w;
			*dst_h = src_h;
		}
		return 0;
	}
	c = g2d_cos_fp(degree);
	s = g2d_sin_fp(degree);
	if(c < 0) c = -c;
	if(s < 0) s = -s;
	w = (int32_t)(((int64_t)src_w * c + (int64_t)src_h * s + G2D_FP_ONE - 1) >> G2D_FP_BITS);
	h = (int32_t)(((int64_t)src_w * s + (int64_t)src_h * c + G2D_FP_ONE - 1) >> G2D_FP_BITS);
	*dst_w = (w < 1) ? 1 : w;
	*dst_h = (h < 1) ? 1 : h;
	return 0;
}
