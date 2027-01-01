// RuBi: can the headset show this picture size? One that can't decode the pictures makes Steam Link restart the stream a few
// times a second, for good: 10 restarts within 4 s send the size back to Steam Link's own 4:2:0. Everything else that restarts
// a stream must not: a headset that is still connecting (a dozen within a moment: they count as one), and, 1.1.2, a struggling
// connection or PC. Once a size has streamed for 10 s without a restart the headset can show it, whatever comes later.
// No Windows, NVENC or Vulkan in here: tested on its own (pc/test).
// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>

struct ResetLoop {
	// every picture that goes to the encoder, with its colour mode
	void picture(double now, uint32_t pw, uint32_t ph, int pmode)
	{
		if (pw != w || ph != h || pmode != mode) { *this = {}; w = pw; h = ph; mode = pmode; since = now; }
		if (++pictures >= 100 && now - since >= 10000) works = true;
	}
	// every restart of the stream. true: this size has to go back to 4:2:0.
	bool restart(double now)
	{
		since = now;
		pictures = 0;
		if (works || (n && now - t[(n - 1) % 10] < 100)) return false;
		t[n++ % 10] = now;
		if (n < 10 || now - t[n % 10] > 4000) return false;
		seconds = (now - t[n % 10]) / 1000;
		n = 0;
		return true;
	}
	uint32_t w = 0, h = 0;
	int mode = -2;
	bool works = false;
	double seconds = 0;          // how long the 10 took
private:
	double t[10] = {}, since = 0;
	unsigned n = 0, pictures = 0;
};
