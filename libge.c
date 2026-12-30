// SPDX-License-Identifier:	LGPL-2.1+
/* Under the kernel's nolibc, which provides everything used here */
#ifndef NOLIBC
#define _GNU_SOURCE
#include <stdint.h>
#include <fcntl.h>
#include <errno.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <string.h>
#endif

#include <drm/drm.h>

#include "libge.h"

int libge_open(struct ge_cntx *ge)
{
	int fd, ret;

	fd = open("/dev/mstar-ge", O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return errno;

	ge->fd = fd;

	ret = ioctl(ge->fd, MSTAR_GE_IOCTL_INFO, &ge->info);
	if (ret) {
		close(fd);
		ge->fd = -1;
	}

	return ret;
}

int libge_queue_job(struct ge_cntx *ge,
					struct mstar_ge_opdata *opdata,
					unsigned int num_ops,
					int src_fd,
					int src_w, int src_h, __u32 src_fourcc, unsigned int src_pitch,
					int dst_fd,
					int dst_w, int dst_h, __u32 dst_fourcc, unsigned int dst_pitch,
					unsigned long *tag)
{
	struct mstar_ge_job_request req;
	struct mstar_ge_buf bufs[2];
	int ret, num_buf = 0;

	if (src_fd > 0) {
		bufs[num_buf].fd = src_fd;
		bufs[num_buf].cfg.width = src_w;
		bufs[num_buf].cfg.height = src_h;
		bufs[num_buf].cfg.fourcc = src_fourcc;
		bufs[num_buf].cfg.pitch = src_pitch;
		num_buf++;
	}

	if (dst_fd > 0) {
		bufs[num_buf].fd = dst_fd;
		bufs[num_buf].cfg.width = dst_w;
		bufs[num_buf].cfg.height = dst_h;
		bufs[num_buf].cfg.fourcc = dst_fourcc;
		bufs[num_buf].cfg.pitch = dst_pitch;
		num_buf++;
	}

	if (num_buf == 0)
		return -EINVAL;

	req.tag = tag;
	req.ops = opdata;
	req.num_ops = num_ops;
	req.bufs = bufs;
	req.num_bufs = num_buf;

	ret = ioctl(ge->fd, MSTAR_GE_IOCTL_QUEUE, &req);
	if (ret)
		goto out;

out:
	return ret;
}

int libge_register_buffer(struct ge_cntx *ge, int fd, __u32 *handle)
{
	struct mstar_ge_buf_reg reg;
	int ret;

	reg.fd = fd;
	reg.handle = 0;

	ret = ioctl(ge->fd, MSTAR_GE_IOCTL_REGISTER_BUFFER, &reg);
	if (ret)
		return ret;

	if (handle)
		*handle = reg.handle;

	return 0;
}

int libge_unregister_buffer(struct ge_cntx *ge, __u32 handle)
{
	return ioctl(ge->fd, MSTAR_GE_IOCTL_UNREGISTER_BUFFER, &handle);
}

int libge_register_gem(struct ge_cntx *ge, int drm_fd, __u32 gem_handle,
		       __u32 *handle)
{
	struct drm_prime_handle prime = {
		.handle = gem_handle,
		.flags = DRM_CLOEXEC,
		.fd = -1,
	};
	int ret;

	ret = ioctl(drm_fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &prime);
	if (ret)
		return ret;

	ret = libge_register_buffer(ge, prime.fd, handle);

	/* the registration holds its own reference to the dma-buf */
	close(prime.fd);

	return ret;
}

static void set_buf(struct mstar_ge_buf2 *buf, __u32 handle, int w, int h,
		    __u32 fourcc, unsigned int pitch)
{
	buf->handle = handle;
	buf->_pad = 0;
	buf->cfg.width = w;
	buf->cfg.height = h;
	buf->cfg.fourcc = fourcc;
	buf->cfg.pitch = pitch;
}

int libge_queue_job2(struct ge_cntx *ge,
					 struct mstar_ge_opdata *opdata,
					 unsigned int num_ops,
					 __u32 src_handle,
					 int src_w, int src_h, __u32 src_fourcc, unsigned int src_pitch,
					 __u32 dst_handle,
					 int dst_w, int dst_h, __u32 dst_fourcc, unsigned int dst_pitch,
					 unsigned long *tag)
{
	struct mstar_ge_job_request2 req;
	struct mstar_ge_buf2 bufs[2];
	int num_buf = 0;

	if (src_handle)
		set_buf(&bufs[num_buf++], src_handle, src_w, src_h, src_fourcc,
			src_pitch);
	if (dst_handle)
		set_buf(&bufs[num_buf++], dst_handle, dst_w, dst_h, dst_fourcc,
			dst_pitch);

	if (num_buf == 0)
		return -EINVAL;

	req.tag = tag;
	req.ops = opdata;
	req.num_ops = num_ops;
	req.bufs = bufs;
	req.num_bufs = num_buf;
	req.flags = 0;
	req._pad = 0;

	return ioctl(ge->fd, MSTAR_GE_IOCTL_QUEUE2, &req);
}

int libge_compile_job(struct ge_cntx *ge,
					  struct mstar_ge_opdata *opdata,
					  unsigned int num_ops,
					  __u32 src_handle,
					  int src_w, int src_h, __u32 src_fourcc, unsigned int src_pitch,
					  __u32 dst_handle,
					  int dst_w, int dst_h, __u32 dst_fourcc, unsigned int dst_pitch,
					  __u32 *token)
{
	struct mstar_ge_compile_request req;
	struct mstar_ge_buf2 bufs[2];
	int ret, num_buf = 0;

	if (src_handle)
		set_buf(&bufs[num_buf++], src_handle, src_w, src_h, src_fourcc,
			src_pitch);
	if (dst_handle)
		set_buf(&bufs[num_buf++], dst_handle, dst_w, dst_h, dst_fourcc,
			dst_pitch);

	if (num_buf == 0)
		return -EINVAL;

	req.ops = opdata;
	req.num_ops = num_ops;
	req.bufs = bufs;
	req.num_bufs = num_buf;
	req.flags = 0;
	req.token = 0;

	ret = ioctl(ge->fd, MSTAR_GE_IOCTL_COMPILE_JOB, &req);
	if (ret)
		return ret;

	if (token)
		*token = req.token;

	return 0;
}

int libge_queue_surfaces(struct ge_cntx *ge,
			 struct mstar_ge_opdata *opdata,
			 unsigned int num_ops,
			 const struct libge_surface *src,
			 const struct libge_surface *dst,
			 unsigned long *tag)
{
	if (!dst)
		return -EINVAL;

	return libge_queue_job2(ge, opdata, num_ops,
				src ? src->handle : 0,
				src ? (int)src->width : 0,
				src ? (int)src->height : 0,
				src ? src->fourcc : 0,
				src ? src->pitch : 0,
				dst->handle, (int)dst->width, (int)dst->height,
				dst->fourcc, dst->pitch, tag);
}

int libge_compile_surfaces(struct ge_cntx *ge,
			   struct mstar_ge_opdata *opdata,
			   unsigned int num_ops,
			   const struct libge_surface *src,
			   const struct libge_surface *dst,
			   __u32 *token)
{
	if (!dst)
		return -EINVAL;

	return libge_compile_job(ge, opdata, num_ops,
				 src ? src->handle : 0,
				 src ? (int)src->width : 0,
				 src ? (int)src->height : 0,
				 src ? src->fourcc : 0,
				 src ? src->pitch : 0,
				 dst->handle, (int)dst->width, (int)dst->height,
				 dst->fourcc, dst->pitch, token);
}

int libge_fire_job(struct ge_cntx *ge, __u32 token)
{
	struct mstar_ge_fire_request req;

	req.token = token;
	req.flags = 0;

	return ioctl(ge->fd, MSTAR_GE_IOCTL_FIRE_JOB, &req);
}

int libge_free_job(struct ge_cntx *ge, __u32 token)
{
	return ioctl(ge->fd, MSTAR_GE_IOCTL_FREE_JOB, &token);
}

int libge_query_job(struct ge_cntx *ge, unsigned long tag)
{
	int ret;

	ret = ioctl(ge->fd, MSTAR_GE_IOCTL_QUERY, &tag);
	if (ret)
		goto out;

out:
	return ret;
}

int libge_close(struct ge_cntx *ge)
{
	close(ge->fd);

	return 0;
}
