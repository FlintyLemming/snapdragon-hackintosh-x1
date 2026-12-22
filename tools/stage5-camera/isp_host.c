/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Host run of x1_isp.h on a saved frame: isp_host <frame.raw> <out.ppm> [exposure] [--no-wb] [--mirror] [--black N]
 * Prints the channel means, the gray-world gains and the time per frame; writes a 1920x1080 binary PPM.
 * cc -O2 -std=c11 -Wall -Wextra -Werror -I. isp_host.c -lm -o /tmp/isp_host
 */
#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "x1_isp.h"

enum { W = 1928, H = 1092, STRIDE = 2416, OW = 1920, OH = 1080 };

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s frame.raw out.ppm [exposure] [--no-wb] [--mirror] [--black N]\n", argv[0]);
        return 2;
    }
    float exposure = 1.0f;
    int wb = 1, mirror = 0;
    uint32_t black = 64u;
    for (int i = 3; i < argc; ++i) {
        if (!strcmp(argv[i], "--no-wb")) wb = 0;
        else if (!strcmp(argv[i], "--mirror")) mirror = 1;
        else if (!strcmp(argv[i], "--black")) {
            if (i + 1 >= argc) {
                fprintf(stderr, "usage: %s frame.raw out.ppm [exposure] [--no-wb] [--mirror] [--black N]\n", argv[0]);
                return 2;
            }
            const char *s = argv[++i];
            char *end;
            long b = strtol(s, &end, 10);
            if (end == s || *end || b < 0 || b >= 1023) {
                fprintf(stderr, "--black: expected 0..1022, got '%s'\n", s);
                return 2;
            }
            black = (uint32_t)b;
        } else exposure = (float)atof(argv[i]);
    }
    static uint8_t raw[STRIDE * H];
    FILE *f = fopen(argv[1], "rb");
    if (!f || fread(raw, 1, sizeof(raw), f) != sizeof(raw)) {
        if (f) fclose(f);
        fprintf(stderr, "short frame\n");
        return 1;
    }
    fclose(f);
    static struct x1_isp isp;
    x1_isp_init(&isp, black);
    isp.exposure = exposure;
    float mean[3];
    x1_isp_means(raw, STRIDE, W, H, isp.black, mean);
    if (wb) x1_isp_gray_world(&isp, mean, 1.0f);
    printf("means r=%.1f g=%.1f b=%.1f  wb r=%.3f b=%.3f\n", mean[0], mean[1], mean[2], isp.wb[0], isp.wb[2]);
    static uint8_t rgb[OW * OH * 3];
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    const int reps = 5;
    for (int i = 0; i < reps; ++i)
        x1_isp_process(&isp, raw, STRIDE, W, H, (W - OW) / 2, (H - OH) / 2, OW, OH, rgb, OW * 3, X1_ISP_RGB, mirror);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    printf("process %.2f ms/frame\n", ((t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6) / reps);
    FILE *o = fopen(argv[2], "wb");
    if (!o) return 1;
    fprintf(o, "P6\n%d %d\n255\n", OW, OH);
    fwrite(rgb, 1, sizeof(rgb), o);
    fclose(o);
    return 0;
}
