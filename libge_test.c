// SPDX-License-Identifier: LGPL-2.1+
/*
 * Prove the GE works, path by path, without needing anybody to look at a screen:
 * fill a buffer with the engine and read the pixels back.
 *
 *	libge_test [-D /dev/dri/card0] [-g WxH] [-v]
 *
 * Each path is tried in turn and reported on its own line, because they fail
 * independently - the classic per-job dma-buf path (ABI v1), registered buffers
 * (v2) and pre-compiled jobs (v3) are three different amounts of kernel code,
 * and "the GE does not work" is not a useful thing to know when one of them does.
 *
 * The buffer is a DRM dumb buffer, mapped for the CPU and exported to the engine,
 * which is how anything drawing on this SoC has to do it: the engine cannot reach
 * ordinary memory. Built against smoldrm (header only) and nolibc.
 */
#include "smoldrm.h"

#include "libge.h"

#ifndef NOLIBC
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

#define FILL_COLOUR	0xf800		/* RGB565 red */
#define SEED		0x1234

static bool verbose;
static unsigned int failures;

static void fill_cpu(struct smoldrm_dumbbuffer *buffer, unsigned int w,
		     unsigned int h, uint16_t value)
{
	unsigned int x, y;

	for (y = 0; y < h; y++) {
		uint16_t *row = (uint16_t *) ((uint8_t *) buffer->mapped +
					      (size_t) y * SMOLDRM_DUMBBUFFER_PITCH(buffer));

		for (x = 0; x < w; x++)
			row[x] = value;
	}
}

/* Fill the buffer with something that is not the colour the engine will use */
static void seed(struct smoldrm_dumbbuffer *buffer, unsigned int w, unsigned int h)
{
	fill_cpu(buffer, w, h, SEED);
}

/*
 * How much of the buffer the engine actually painted. Not just "did anything
 * change": a job that half runs, or that writes at the wrong stride, is a
 * different bug to one that does nothing at all.
 */
static unsigned int painted(struct smoldrm_dumbbuffer *buffer,
			    unsigned int w, unsigned int h)
{
	unsigned int x, y, n = 0;

	for (y = 0; y < h; y++) {
		uint16_t *row = (uint16_t *) ((uint8_t *) buffer->mapped +
					      (size_t) y * SMOLDRM_DUMBBUFFER_PITCH(buffer));

		for (x = 0; x < w; x++)
			if (row[x] == FILL_COLOUR)
				n++;
	}

	return n;
}

/*
 * The pixel count is reported even when the ioctl failed, because that is what
 * tells the two failures apart: a job that never ran leaves the buffer as it
 * was, while a job that ran and whose completion interrupt never arrived paints
 * the lot and still times out.
 */
static void report(const char *what, unsigned int want, unsigned int got, int ret)
{
	bool ok = !ret && got == want;

	printf("%-7s %-28s %u of %u pixels", ok ? "ok" : "FAILED", what, got, want);

	if (ret)
		printf(", the ioctl said %d", ret);

	printf("\n");

	if (!ok)
		failures++;
}

/*
 * The colour goes in as 8 bits a channel and the engine truncates it to the
 * destination format, so the red here is what RGB565 red reads back as.
 */
static void fillop(struct mstar_ge_opdata *op, unsigned int w, unsigned int h)
{
	memset(op, 0, sizeof(*op));
	libge_filljob_fillrect(op, 0, 0, w - 1, h - 1, 0xff, 0xff, 0x00, 0x00);
}

/* Export a GEM handle as a dma-buf the engine can be pointed at */
static int export(int card, uint32_t gem)
{
	struct drm_prime_handle handle = {
		.handle = gem,
		.flags = DRM_CLOEXEC | DRM_RDWR,
	};

	if (ioctl(card, DRM_IOCTL_PRIME_HANDLE_TO_FD, &handle))
		return -1;

	return handle.fd;
}

int main(int argc, char **argv, char **envp)
{
	struct smoldrm_dumbbuffer source = { 0 };
	struct smoldrm_dumbbuffer buffer = { 0 };
	struct mstar_ge_opdata op;
	struct ge_cntx ge = { 0 };
	const char *card = NULL;
	unsigned int w = 64, h = 64, want;
	__u32 handle = 0, token = 0;
	unsigned long tag = 0;
	int fd, ret, opt, prime = -1;

	(void) envp;

	while ((opt = getopt(argc, argv, "D:g:v")) != -1) {
		switch (opt) {
		case 'D':
			card = optarg;
			break;
		case 'g':
			w = (unsigned int) atoi(optarg);
			h = (unsigned int) atoi(strchr(optarg, 'x') ?
					       strchr(optarg, 'x') + 1 : optarg);
			break;
		case 'v':
			verbose = true;
			break;
		default:
			fprintf(stderr, "usage: %s [-D card] [-g WxH] [-v]\n", argv[0]);
			return 1;
		}
	}

	want = w * h;

	fd = smoldrm_open(card);
	if (fd < 0) {
		fprintf(stderr, "no DRM device (%d): is something else its master?\n", fd);
		return 1;
	}

	if (smoldrm_createdumbbuffer(fd, (uint16_t) w, (uint16_t) h, 16, &buffer) ||
	    smoldrm_mmapdumbbuffer(&buffer)) {
		fprintf(stderr, "could not get a dumb buffer\n");
		return 1;
	}

	printf("%ux%u RGB565 dumb buffer, pitch %u\n", w, h,
	       SMOLDRM_DUMBBUFFER_PITCH(&buffer));

	if (libge_open(&ge)) {
		fprintf(stderr, "no GE device\n");
		return 1;
	}

	printf("GE: caps 0x%x%s%s\n", ge.info.caps,
	       libge_has_buffer_registration(&ge) ? ", registration" : "",
	       libge_has_compiled_jobs(&ge) ? ", compiled jobs" : "");

	prime = export(fd, buffer.dmcb.handle);
	if (prime < 0) {
		fprintf(stderr, "could not export the buffer\n");
		return 1;
	}

	/*
	 * The blit first: a fill that wedges the engine would otherwise fail
	 * the blit as well.
	 */
	{
		int srcprime;

		if (smoldrm_createdumbbuffer(fd, (uint16_t) w, (uint16_t) h, 16,
					     &source) ||
		    smoldrm_mmapdumbbuffer(&source)) {
			fprintf(stderr, "could not get a second dumb buffer\n");
			return 1;
		}

		fill_cpu(&source, w, h, FILL_COLOUR);
		seed(&buffer, w, h);

		srcprime = export(fd, source.dmcb.handle);
		if (srcprime < 0) {
			fprintf(stderr, "could not export the source\n");
			return 1;
		}

		memset(&op, 0, sizeof(op));
		libge_filljob_blit_copy(&op, 0, 0, 0, 0, w - 1, h - 1,
					MSTAR_GE_ROTATION_0);

		ret = libge_queue_job(&ge, &op, 1,
				      srcprime, (int) w, (int) h, DRM_FORMAT_RGB565,
				      SMOLDRM_DUMBBUFFER_PITCH(&source),
				      prime, (int) w, (int) h, DRM_FORMAT_RGB565,
				      SMOLDRM_DUMBBUFFER_PITCH(&buffer), &tag);
		report("blit, per-job dma-buf (v1)", want,
		       painted(&buffer, w, h), ret);

		close(srcprime);
	}

	seed(&buffer, w, h);
	fillop(&op, w, h);
	/*
	 * A tag, not NULL: the v1 ioctl writes one back and fails with EFAULT if
	 * there is nowhere to put it, even though the job runs perfectly well.
	 */
	ret = libge_queue_job(&ge, &op, 1, -1, 0, 0, 0, 0,
			      prime, (int) w, (int) h, DRM_FORMAT_RGB565,
			      SMOLDRM_DUMBBUFFER_PITCH(&buffer), &tag);
	report("fill, per-job dma-buf (v1)", want, painted(&buffer, w, h), ret);

	/* ABI v2: the same buffer registered once and referred to by handle */
	if (libge_has_buffer_registration(&ge)) {
		ret = libge_register_buffer(&ge, prime, &handle);
		if (ret) {
			printf("FAILED  %-28s registering said %d\n",
			       "fill, registered buffer (v2)", ret);
			failures++;
		} else {
			seed(&buffer, w, h);
			fillop(&op, w, h);
			ret = libge_queue_job2(&ge, &op, 1, 0, 0, 0, 0, 0,
					       handle, (int) w, (int) h,
					       DRM_FORMAT_RGB565,
					       SMOLDRM_DUMBBUFFER_PITCH(&buffer), NULL);
			report("fill, registered buffer (v2)", want,
			       painted(&buffer, w, h), ret);
		}
	}

	/* ABI v3: the register programming worked out once and fired per frame */
	if (handle && libge_has_compiled_jobs(&ge)) {
		fillop(&op, w, h);
		ret = libge_compile_job(&ge, &op, 1, 0, 0, 0, 0, 0,
					handle, (int) w, (int) h, DRM_FORMAT_RGB565,
					SMOLDRM_DUMBBUFFER_PITCH(&buffer), &token);
		if (ret) {
			printf("FAILED  %-28s compiling said %d\n",
			       "fill, compiled job (v3)", ret);
			failures++;
		} else {
			seed(&buffer, w, h);
			ret = libge_fire_job(&ge, token);
			report("fill, compiled job (v3)", want,
			       painted(&buffer, w, h), ret);

			/* and again, since firing twice is the point of it */
			seed(&buffer, w, h);
			ret = libge_fire_job(&ge, token);
			report("fill, compiled job, again", want,
			       painted(&buffer, w, h), ret);

			libge_free_job(&ge, token);
		}
	}

	if (handle)
		libge_unregister_buffer(&ge, handle);

	close(prime);
	libge_close(&ge);
	smoldrm_cleanupdumbbuffer(&source);
	smoldrm_cleanupdumbbuffer(&buffer);
	smoldrm_close(fd);

	if (failures)
		printf("%u path%s failed\n", failures, failures == 1 ? "" : "s");
	else
		printf("every path painted the buffer\n");

	return failures ? 1 : 0;
}
