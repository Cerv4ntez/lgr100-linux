// SPDX-License-Identifier: BSL-1.0
// Test patterns shared by xr_array_test and xr_gl_test, so both draw the
// same pixels.
//
// grid:   left eye dark blue, right eye dark red; white lines every 64 px, a
//         white diagonal from the top-left corner (x == y), and every 64 px
//         square numbered 1, 2, 3, ... row by row in yellow (bottom-left, clear of
//         the diagonal). Both eyes get the
//         same lines and numbers, so fused, every number must look crisp; if
//         the eyes lock onto the grid one square off, overlapping numbers
//         differ and look garbled.
// maddox (orient == 2): nothing the eyes can fuse: dark grey, a red vertical
//         line through the centre in the left eye only, a green dot in the
//         centre in the right eye only. Aligned eyes see the line run
//         through the dot.
// orient: the same image in both eyes: a yellow "F" left of the centre, red
//         top-left, green top-right, blue bottom-left corners, a crosshair
//         with rings in the centre.
//
// shift: move each eye's picture sideways by this many pixels, outwards
// (left eye to the left, right eye to the right) when positive, inwards when
// negative; with show_shift the value is shown big at the top centre of the
// left eye only (so it can't double up) and the orient picture leaves out its
// corner squares. Used to
// measure how far the eyes' pictures are off from where they should be.
//
// px: W*H RGBA (or BGRA) bytes, row y of the image at row y, or at row
// H-1-y with flip_rows (OpenGL, whose row 0 is the bottom).
#pragma once
#include <stdint.h>
#include <stdlib.h>

static const uint8_t xr_test_digits[10][5] = {
    // 3x5 font, bit 2 = left column
    {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},
    {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 2, 2, 2}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
};

// Is (x, y) inside cell number n drawn at (ox, oy) with scale s?
static inline int
xr_test_number_pixel(int n, int x, int y, int ox, int oy, int s)
{
	char buf[8];
	int len = 0;
	do {
		buf[len++] = (char)(n % 10);
		n /= 10;
	} while (n > 0);
	int dx = x - ox, dy = y - oy;
	if (dy < 0 || dy >= 5 * s || dx < 0) {
		return 0;
	}
	int i = dx / (4 * s), cx = (dx % (4 * s)) / s; // digit index, column 0..3 (3 = gap)
	if (i >= len || cx >= 3) {
		return 0;
	}
	int digit = buf[len - 1 - i];
	return (xr_test_digits[digit][dy / s] >> (2 - cx)) & 1;
}

static inline void
xr_test_fill_shifted(uint8_t *px, uint32_t W, uint32_t H, uint32_t eye, int orient, int bgra, int flip_rows,
                     int shift, int show_shift)
{
	int cx = (int)W / 2, cy = (int)H / 2, u = (int)(H / 16), c = 2 * u;
	int cols = (int)(W + 63) / 64;
	// shift readout: sign bar + digits, scale 8, top centre
	int ls = 8, mag = abs(shift), nd = mag >= 100 ? 3 : mag >= 10 ? 2 : 1;
	int lw = (nd + 1) * 4 * ls, lx = cx - lw / 2, ly = 3 * 64 + 12;
	for (uint32_t y = 0; y < H; y++) {
		for (uint32_t ox = 0; ox < W; ox++) {
			uint8_t r, g, b;
			// sample the unshifted picture at x
			int xs = (int)ox + (eye ? -shift : shift);
			if (show_shift && eye == 0 && (int)y >= ly - 8 && (int)y < ly + 5 * ls + 8 && (int)ox >= lx - 8 &&
			    (int)ox < lx + lw + 8) {
				int dx = (int)ox - lx, dy = (int)y - ly;
				int hbar = dx >= 0 && dx < 3 * ls && dy >= 2 * ls && dy < 3 * ls;
				int vbar = shift > 0 && dx >= ls && dx < 2 * ls && dy >= ls && dy < 4 * ls;
				int on = hbar || vbar || xr_test_number_pixel(mag, (int)ox, (int)y, lx + 4 * ls, ly, ls);
				r = g = b = on ? 255 : 0;
				goto store;
			}
			if (xs < 0 || xs >= (int)W) {
				// outside the shifted picture: its background, so nothing looks cut off
				r = g = b = orient == 2 ? 20 : orient ? 40 : 0;
				goto store;
			}
			uint32_t x = (uint32_t)xs;
			if (orient == 2) {
				int dx = (int)x - cx, dy = (int)y - cy;
				r = g = b = 20;
				if (eye == 0 && abs(dx) < 3) {
					r = 230, g = 0, b = 0;
				} else if (eye == 1 && dx * dx + dy * dy < 10 * 10) {
					r = 0, g = 220, b = 0;
				}
			} else if (!orient) {
				r = eye ? 120 : 10, g = 10, b = eye ? 10 : 120;
				if ((x % 64) < 3 || (y % 64) < 3 || abs((int)x - (int)y) < 3) {
					r = g = b = 255;
				} else {
					int col = (int)x / 64, row = (int)y / 64;
					if (xr_test_number_pixel(row * cols + col + 1, (int)x, (int)y, col * 64 + 6,
					                         row * 64 + 44, 3)) {
						r = 255, g = 220, b = 0;
					}
				}
			} else {
				int dx = (int)x - cx, dy = (int)y - cy;
				r = g = b = 40;
				int d2 = dx * dx + dy * dy, ring = (int)(__builtin_sqrt((double)d2)) % (2 * u);
				if (ring < 2) {
					r = g = b = 110;
				}
				if (abs(dx) < 2 || abs(dy) < 2) {
					r = g = b = 255;
				}
				int fx = (int)x - (cx - 5 * u), fy = (int)y - (cy - 3 * u);
				int in_f = (fx >= 0 && fx < u && fy >= 0 && fy < 6 * u) ||
				           (fx >= 0 && fx < 3 * u && fy >= 0 && fy < u) ||
				           (fx >= 0 && fx < 2 * u && fy >= 5 * u / 2 && fy < 7 * u / 2);
				if (in_f) {
					r = 230, g = 200, b = 0;
				}
				if (show_shift) {
					// measuring: no corner squares, they would move off the edge
				} else if (x < (uint32_t)c && y < (uint32_t)c) {
					r = 220, g = 0, b = 0;
				} else if (x >= W - c && y < (uint32_t)c) {
					r = 0, g = 200, b = 0;
				} else if (x < (uint32_t)c && y >= H - c) {
					r = 0, g = 60, b = 255;
				}
			}
		store:;
			uint8_t *p = px + ((size_t)(flip_rows ? H - 1 - y : y) * W + ox) * 4;
			p[0] = bgra ? b : r;
			p[1] = g;
			p[2] = bgra ? r : b;
			p[3] = 255;
		}
	}
}

static inline void
xr_test_fill(uint8_t *px, uint32_t W, uint32_t H, uint32_t eye, int orient, int bgra, int flip_rows)
{
	xr_test_fill_shifted(px, W, H, eye, orient, bgra, flip_rows, 0, 0);
}
