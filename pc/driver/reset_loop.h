// RuBi: can the headset show this picture size? One that can't decode the pictures makes Steam Link restart the stream a few
// times a second, for good: 8 s of that send the size back to Steam Link's own 4:2:0. Everything else that restarts a stream must
// not: a headset that is still getting ready (1 to 3 s at the start of an AV1 stream, 1.1.2), and a struggling connection or PC.
// Once a size has streamed for 10 s without a restart the headset can show it, whatever comes later.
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
	bool restart(double now, double patience = 8000)
	{
		since = now;
		pictures = 0;
		if (works) return false;
		if (!count || now - last > 1500) { first = now; count = 0; }      // restarts that stop for a moment aren't a loop
		last = now;
		if (++count < 10 || now - first < patience) return false;
		seconds = (now - first) / 1000;
		times = count;
		count = 0;
		return true;
	}
	uint32_t w = 0, h = 0;
	int mode = -2;
	bool works = false;
	double seconds = 0;          // how long the loop went on, and how many restarts
	unsigned times = 0;
private:
	double since = 0, first = 0, last = 0;
	unsigned count = 0, pictures = 0;
};
