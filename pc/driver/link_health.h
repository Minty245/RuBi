// RuBi 1.1.2: how well the link is coping, from what Steam Link asks its encoder for. Steam Link lowers its bitrate target
// when packets get lost or late, and restarts the encoder when a picture never arrived. Both show as hitches, and the app
// suggests a lower bitrate multiplier when they keep coming. No Windows or NVENC in here: tested on its own (pc/test).
// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

struct LinkHealth {
	static constexpr double kSettle = 5000;   // ms after a stream start or a pause in which nothing counts

	// one per reconfigure: Steam Link's own target (before our multiplier). Returns what the log should say, if anything.
	enum Event { None, Restart, RestartAfterPause };
	Event reconfigure(double now, double bps, bool reset)
	{
		if (!started) { started = true; settled_at = now + kSettle; }
		pause_check(now);
		Event e = None;
		// restarts come as a pair of calls within a few ms, and a broken stream repeats them: one per 500 ms is enough
		if (reset && now - last_reset > 500) {
			last_reset = now;
			if (paused) { e = RestartAfterPause; paused = false; }
			else if (now >= settled_at) { e = Restart; ++restarts; }
		}
		if (bps <= 0 || reset) return e;      // a restart itself asks for a fixed 30 Mbps first, then the real target
		if (now < settled_at) { target = 0; last_target = now; return e; }
		if (target <= 0) target = bps;        // Steam Link retunes almost every picture: about half a second's average
		else target += (bps - target) * (1 - std::exp(-std::max(0.0, now - last_target) / 500.0));
		last_target = now;
		lo = std::min(lo, target);
		hi = std::max(hi, target);
		return e;
	}
	void frame(double now) { pause_check(now); last_frame = now; }

	// one per 10 s summary line. known: false when there was nothing to measure (just started or resumed).
	struct Window { bool known = false; double low = 0, high = 0; };
	Window window()
	{
		Window w;
		if (hi > 0) {
			peaks[n++ % 6] = hi;          // against the best of the last minute: a target that stays lower isn't a dip for long
			w.known = true;
			w.low = lo;
			w.high = *std::max_element(peaks, peaks + 6);
		}
		lo = 1e18; hi = 0;
		return w;
	}

	unsigned restarts = 0;
	double target = 0;

private:
	void pause_check(double now)     // no picture for over a second: headset off, loading, or reconnecting
	{
		if (last_frame <= 0 || now - last_frame < 1000 || last_frame == paused_from) return;
		paused_from = last_frame;
		paused = true;
		settled_at = now + kSettle;
		target = 0;
	}
	bool started = false, paused = false;
	double settled_at = 0, last_reset = -1e9, last_target = 0, last_frame = 0, paused_from = -1, lo = 1e18, hi = 0;
	double peaks[6] = {};
	unsigned n = 0;
};
