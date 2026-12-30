// SPDX-License-Identifier:	LGPL-2.1+

#include <linux/types.h>
/* A copy of the kernel's include/uapi/drm/mstar_ge.h; the sysroot's lags it */
#include "mstar_ge.h"
#include <stdbool.h>

struct ge_cntx {
	int fd;
	struct mstar_ge_info info;
};

int libge_open(struct ge_cntx *ge);
int libge_queue_job(struct ge_cntx *ge,
					struct mstar_ge_opdata *opdata,
					unsigned int num_ops,
					int src_fd,
					int src_w, int src_h, __u32 src_fourcc, unsigned int src_pitch,
					int dst_fd,
					int dst_w, int dst_h, __u32 dst_fourcc, unsigned int dst_pitch,
					unsigned long *tag);
int libge_query_job(struct ge_cntx *ge, unsigned long tag);
int libge_close(struct ge_cntx *ge);

/*
 * Persistent buffer registration (ABI v2). Map a PRIME dma-buf fd into the GE
 * once and get back an opaque handle; subsequent ops that reference the handle
 * (libge_queue_job2) skip the per-call dma-buf attach/map/unmap that dominates
 * the classic libge_queue_job path. Registering the same underlying buffer
 * twice returns the same handle (and takes a reference), so registering by fd
 * is safe across PRIME fd-number reuse. Returns 0 on success.
 */
int libge_register_buffer(struct ge_cntx *ge, int fd, __u32 *handle);
int libge_unregister_buffer(struct ge_cntx *ge, __u32 handle);

/*
 * Register a DRM GEM buffer (a dumb buffer, say) in one go: export it as a
 * PRIME dma-buf, register that, and close the fd again, since the
 * registration holds its own reference to the dma-buf. drm_fd is the card
 * the handle belongs to. Returns 0 on success.
 */
int libge_register_gem(struct ge_cntx *ge, int drm_fd, __u32 gem_handle,
		       __u32 *handle);

static inline bool libge_has_buffer_registration(const struct ge_cntx *ge)
{
	return ge->info.caps & MSTAR_GE_CAP_BUFFER_REGISTRATION;
}

/*
 * Queue ops against already-registered buffers. src_handle == 0 means "no
 * source" (fill/line/draw ops). Blocks until the batch completes, like
 * libge_queue_job.
 */
int libge_queue_job2(struct ge_cntx *ge,
					 struct mstar_ge_opdata *opdata,
					 unsigned int num_ops,
					 __u32 src_handle,
					 int src_w, int src_h, __u32 src_fourcc, unsigned int src_pitch,
					 __u32 dst_handle,
					 int dst_w, int dst_h, __u32 dst_fourcc, unsigned int dst_pitch,
					 unsigned long *tag);

/*
 * Pre-compiled jobs (ABI v3). Only available when the kernel advertises
 * MSTAR_GE_CAP_COMPILED_JOBS (see libge_has_compiled_jobs()); on older
 * kernels the ioctls fail with EINVAL and the caller should fall back to
 * libge_queue_job()/libge_queue_job2().
 *
 * libge_compile_job() takes the same description as libge_queue_job2()
 * (ops plus registered buffer handles from libge_register_buffer();
 * src_handle == 0 means "no source") but instead of running it, the kernel
 * derives the register programming ONCE, stores it and returns a token.
 * libge_fire_job() then pushes the stored programming straight to the
 * engine - no per-op derivation, no dma-buf work - and blocks until the job
 * completes, byte-identical to queueing the same ops the normal way.
 * libge_free_job() drops the job; any compiled jobs left over are freed
 * when the device is closed. A compiled job keeps the registered buffers it
 * references mapped until it is freed. The kernel caps live compiled jobs
 * per open device (MSTAR_GE_MAX_COMPILED_JOBS); past that,
 * libge_compile_job() fails with EMFILE.
 */
int libge_compile_job(struct ge_cntx *ge,
					  struct mstar_ge_opdata *opdata,
					  unsigned int num_ops,
					  __u32 src_handle,
					  int src_w, int src_h, __u32 src_fourcc, unsigned int src_pitch,
					  __u32 dst_handle,
					  int dst_w, int dst_h, __u32 dst_fourcc, unsigned int dst_pitch,
					  __u32 *token);
int libge_fire_job(struct ge_cntx *ge, __u32 token);
int libge_free_job(struct ge_cntx *ge, __u32 token);

static inline bool libge_has_compiled_jobs(const struct ge_cntx *ge)
{
	return ge->info.caps & MSTAR_GE_CAP_COMPILED_JOBS;
}

/*
 * A registered buffer and its geometry. src may be NULL for fill/line ops. At
 * most MSTAR_GE_MAX_JOBS ops in one job.
 */
struct libge_surface {
	__u32 handle;
	__u32 width, height;
	__u32 pitch;
	__u32 fourcc;
};

int libge_queue_surfaces(struct ge_cntx *ge,
			 struct mstar_ge_opdata *opdata,
			 unsigned int num_ops,
			 const struct libge_surface *src,
			 const struct libge_surface *dst,
			 unsigned long *tag);
int libge_compile_surfaces(struct ge_cntx *ge,
			   struct mstar_ge_opdata *opdata,
			   unsigned int num_ops,
			   const struct libge_surface *src,
			   const struct libge_surface *dst,
			   __u32 *token);

static inline void libge_filljob_line(struct mstar_ge_opdata *opdata,
										  unsigned int x0,
										  unsigned int y0,
										  unsigned int x1,
										  unsigned int y1,
										  unsigned int a,
										  unsigned int r,
										  unsigned int g,
										  unsigned int b)
{
	opdata->op = MSTAR_GE_OP_LINE;

	opdata->line.x0 = x0;
	opdata->line.y0 = y0;
	opdata->line.x1 = x1;
	opdata->line.y1 = y1;

	opdata->line.start_color.a = a;
	opdata->line.start_color.r = r;
	opdata->line.start_color.g = g;
	opdata->line.start_color.b = b;
}

static inline void libge_filljob_fillrect(struct mstar_ge_opdata *opdata,
										  unsigned int x0,
										  unsigned int y0,
										  unsigned int x1,
										  unsigned int y1,
										  unsigned int a,
										  unsigned int r,
										  unsigned int g,
										  unsigned int b)
{
	opdata->op = MSTAR_GE_OP_RECTFILL;

	opdata->rectfill.x0 = x0;
	opdata->rectfill.y0 = y0;
	opdata->rectfill.x1 = x1;
	opdata->rectfill.y1 = y1;

	opdata->rectfill.start_color.a = a;
	opdata->rectfill.start_color.r = r;
	opdata->rectfill.start_color.g = g;
	opdata->rectfill.start_color.b = b;
}

static inline void libge_filljob_blit_fliprot(__u32 *flags,
											  bool src_v_flip,
											  bool dst_h_flip,
											  bool dst_v_flip,
											  unsigned int rotation)
{
	__u32 tmp = 0;

	if (src_v_flip)
		tmp |= MSTAR_GE_FLIP_SRC_V;
	if (dst_h_flip)
		tmp |= MSTAR_GE_FLIP_DST_H;
	if (dst_v_flip)
		tmp |= MSTAR_GE_FLIP_DST_V;

	tmp |= (rotation & MSTAR_GE_ROTATION_MASK);

	*flags = tmp;
}

static inline void libge_filljob_blit(struct mstar_ge_opdata *opdata,
								      unsigned int src_x0,
								      unsigned int src_y0,
									  unsigned int dst_x0,
									  unsigned int dst_y0,
								      unsigned int dst_x1,
								      unsigned int dst_y1,
									  bool src_v_flip,
									  bool dst_h_flip,
									  bool dst_v_flip,
									  unsigned int rotation)
{
	opdata->op = MSTAR_GE_OP_BITBLT;

	opdata->bitblt.src_x0 = src_x0;
	opdata->bitblt.src_y0 = src_y0;
	opdata->bitblt.dst_x0 = dst_x0;
	opdata->bitblt.dst_y0 = dst_y0;
	opdata->bitblt.dst_x1 = dst_x1;
	opdata->bitblt.dst_y1 = dst_y1;

	libge_filljob_blit_fliprot(&opdata->bitblt.flags,
							   src_v_flip,
							   dst_h_flip,
							   dst_v_flip,
							   rotation);
}

/*
 * Opaque copy of a rectangle, optionally turned: the plain blit above always
 * blends the source over the destination through the source alpha, which is
 * only a copy when the source has no alpha channel (RGB565) or is fully
 * opaque. This asks for the copy outright so an ARGB/XRGB source lands as
 * it is, alpha included. rotation is MSTAR_GE_ROTATION_*; the kernel turns
 * a 180 into the cheaper H+V flip itself.
 */
static inline void libge_filljob_blit_copy(struct mstar_ge_opdata *opdata,
					   unsigned int src_x0,
					   unsigned int src_y0,
					   unsigned int dst_x0,
					   unsigned int dst_y0,
					   unsigned int dst_x1,
					   unsigned int dst_y1,
					   unsigned int rotation)
{
	libge_filljob_blit(opdata, src_x0, src_y0, dst_x0, dst_y0, dst_x1, dst_y1,
			   false, false, false, rotation);

	opdata->bitblt.flags |= MSTAR_GE_BLIT_NO_BLEND;
}

/*
 * Gradient rectangle fill: the colour walks from start (a0/r0/g0/b0) on the
 * first pixel of an enabled axis (left column for horizontal, top row for
 * vertical) to end (a1/r1/g1/b1) on the last pixel of that axis. At least
 * one axis must be enabled.
 */
static inline void libge_filljob_fillrect_gradient(struct mstar_ge_opdata *opdata,
										  unsigned int x0,
										  unsigned int y0,
										  unsigned int x1,
										  unsigned int y1,
										  unsigned int a0,
										  unsigned int r0,
										  unsigned int g0,
										  unsigned int b0,
										  unsigned int a1,
										  unsigned int r1,
										  unsigned int g1,
										  unsigned int b1,
										  bool horizontal,
										  bool vertical)
{
	opdata->op = MSTAR_GE_OP_RECTFILL_GRADIENT;

	opdata->rectfill_gradient.x0 = x0;
	opdata->rectfill_gradient.y0 = y0;
	opdata->rectfill_gradient.x1 = x1;
	opdata->rectfill_gradient.y1 = y1;

	opdata->rectfill_gradient.start_argb = ((a0 & 0xff) << 24) |
										   ((r0 & 0xff) << 16) |
										   ((g0 & 0xff) << 8) |
										   (b0 & 0xff);
	opdata->rectfill_gradient.end_argb = ((a1 & 0xff) << 24) |
										 ((r1 & 0xff) << 16) |
										 ((g1 & 0xff) << 8) |
										 (b1 & 0xff);

	opdata->rectfill_gradient.flags = 0;
	if (horizontal)
		opdata->rectfill_gradient.flags |= MSTAR_GE_RECTFILL_GRADIENT_H;
	if (vertical)
		opdata->rectfill_gradient.flags |= MSTAR_GE_RECTFILL_GRADIENT_V;
}

/*
 * Source colour keyed blit: source pixels that exactly match key (a raw
 * source-format pixel value; RGB565 in [15:0], ARGB8888 in [31:0]) leave the
 * destination untouched. no_blend selects a plain copy for the pixels that
 * do get written instead of the default source-alpha blend.
 */
static inline void libge_filljob_blit_colorkey(struct mstar_ge_opdata *opdata,
									      unsigned int src_x0,
									      unsigned int src_y0,
										  unsigned int dst_x0,
										  unsigned int dst_y0,
									      unsigned int dst_x1,
									      unsigned int dst_y1,
										  __u32 key,
										  bool no_blend)
{
	libge_filljob_blit(opdata, src_x0, src_y0, dst_x0, dst_y0, dst_x1, dst_y1,
					   false, false, false, MSTAR_GE_ROTATION_0);

	opdata->bitblt.colorkey = key;
	opdata->bitblt.flags |= MSTAR_GE_BLIT_SRC_COLORKEY;
	if (no_blend)
		opdata->bitblt.flags |= MSTAR_GE_BLIT_NO_BLEND;
}

static inline void libge_filljob_strblit(struct mstar_ge_opdata *opdata,
								      unsigned int src_x0,
								      unsigned int src_y0,
									  unsigned int src_x1,
									  unsigned int src_y1,
									  unsigned int dst_x0,
									  unsigned int dst_y0,
								      unsigned int dst_x1,
								      unsigned int dst_y1,
									  bool src_v_flip,
									  bool dst_h_flip,
									  bool dst_v_flip,
									  unsigned int rotation)
{
	opdata->op = MSTAR_GE_OP_STRBLT;

	opdata->strblt.src_x0 = src_x0;
	opdata->strblt.src_y0 = src_y0;
	opdata->strblt.src_x1 = src_x1;
	opdata->strblt.src_y1 = src_y1;

	opdata->strblt.dst_x0 = dst_x0;
	opdata->strblt.dst_y0 = dst_y0;
	opdata->strblt.dst_x1 = dst_x1;
	opdata->strblt.dst_y1 = dst_y1;

	libge_filljob_blit_fliprot(&opdata->strblt.flags,
							   src_v_flip,
							   dst_h_flip,
							   dst_v_flip,
							   rotation);
}

/*
 * Stretch blit with an explicit scaling filter: nearest-neighbour when
 * nearest is true, otherwise the hardware default bilinear filter (which is
 * also what libge_filljob_strblit() gives you).
 */
static inline void libge_filljob_strblit_filtered(struct mstar_ge_opdata *opdata,
									      unsigned int src_x0,
									      unsigned int src_y0,
										  unsigned int src_x1,
										  unsigned int src_y1,
										  unsigned int dst_x0,
										  unsigned int dst_y0,
									      unsigned int dst_x1,
									      unsigned int dst_y1,
										  bool nearest)
{
	libge_filljob_strblit(opdata, src_x0, src_y0, src_x1, src_y1,
						  dst_x0, dst_y0, dst_x1, dst_y1,
						  false, false, false, MSTAR_GE_ROTATION_0);

	if (nearest)
		opdata->strblt.flags |= MSTAR_GE_STRBLT_NEAREST;
}
