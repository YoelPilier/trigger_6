// SPDX-License-Identifier: GPL-2.0-only
/* 1080p diagnostic. Only the plane30 endpoint accepts the live trial. */
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <turbojpeg.h>

enum { W = 1920, H = 1080, RAW = W * H * 3, MAX_JPEG = 1024 * 1024 - 2048 };

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

static void pattern(unsigned char *bgr)
{
	unsigned int seed = 17;
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++) {
			seed = seed * 1664525u + 1013904223u;
			int n = (seed >> 27) + 38 * ((x / 32 + y / 32) % 2);
			*bgr++ = x / 12 + n;
			*bgr++ = y / 7 + n;
			*bgr++ = (x + y) / 18 + n;
		}
}

int main(int argc, char **argv)
{
	int fixture = argc == 2 && !strcmp(argv[1], "--fixture");
	int live = argc == 2 && !strcmp(argv[1], "--live");
	if (!live && !fixture && argc != 1) {
		fprintf(stderr, "Usage: trigger6-stream [--fixture|--live]\n");
		return 2;
	}
	struct rlimit core = { 0, 0 };
	if (setrlimit(RLIMIT_CORE, &core)) return 1;
	tjhandle encoder = tj3Init(TJINIT_COMPRESS);
	unsigned char *bgr = malloc(RAW), *jpeg = NULL;
	size_t size = 0;
	int rc = 1, frames = 0, fd = -1;
	double start, elapsed, encode = 0, bytes = 0, next = 0, write_time = 0;
	if (!encoder || !bgr) goto done;
	if (tj3Set(encoder, TJPARAM_SUBSAMP, TJSAMP_420) ||
	    tj3Set(encoder, TJPARAM_QUALITY, 82) ||
	    tj3Set(encoder, TJPARAM_FASTDCT, 1) ||
	    tj3Set(encoder, TJPARAM_RESTARTBLOCKS, 1)) goto done;
	if (live) {
		fd = open("/dev/trigger6-plane30", O_RDWR | O_CLOEXEC);
		if (fd < 0) { perror("open plane30"); goto done; }
	} else pattern(bgr);
	if (fixture) {
		/* Saturated BGR swatches above a textured area spanning several URBs. */
		for (int y = 0; y < 128; y++)
			for (int x = 0; x < W; x++)
				for (int c = 0; c < 3; c++)
					bgr[(y * W + x) * 3 + c] = (x / 240) & (1 << c) ? 255 : 0;
	}
	start = now();
	while (live ? (frames < 360 && now() - start < 12.0) : frames < 60) {
		if (live) {
			double wait = next - now();
			if (wait > 0) usleep((useconds_t)(wait * 1e6));
			if (now() - start >= 12.0) break;
			next = now() + 1.0 / 30;
			ssize_t got = read(fd, bgr, RAW);
			if (got < 0 && errno == EAGAIN) continue;
			if (got != RAW) { perror("read BGR24"); goto done; }
		}
		double t = now();
		if (tj3Compress8(encoder, bgr, W, 0, H, TJPF_BGR, &jpeg, &size)) {
			fprintf(stderr, "%s\n", tj3GetErrorStr(encoder));
			goto done;
		}
		encode += now() - t;
		if (size > MAX_JPEG) {
			fprintf(stderr, "JPEG too large (%zu)\n", size);
			goto done;
		}
		if (fixture) {
			rc = fwrite(jpeg, 1, size, stdout) == size ? 0 : 1;
			goto done;
		}
		if (live) {
			t = now();
			if (write(fd, jpeg, size) != (ssize_t)size) {
				perror("JPEG transfer or sequence reply");
				goto done;
			}
			write_time += now() - t;
			if (!frames) {
				puts("JPEG_READY");
				fflush(stdout);
			}
		}
		bytes += size;
		frames++;
	}
	elapsed = now() - start;
	if (!frames) goto done;
	printf("%s | %d frames | %.2f ms/encode | %.1f kB/JPEG | %.1f frames/s | %.1f MB/s JPEG\n",
	       live ? "USB" : "Synthetic CPU", frames, encode * 1000 / frames,
	       bytes / frames / 1000, frames / elapsed, bytes / elapsed / 1e6);
	if (live) printf("USB + respuesta: %.2f ms/cuadro\n", 1000 * write_time / frames);
	rc = 0;
done:
	if (fd >= 0) close(fd);
	if (encoder) tj3Destroy(encoder);
	tj3Free(jpeg);
	free(bgr);
	return rc;
}
