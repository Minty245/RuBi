// Host test for pc/driver/link_health.h: g++ -std=c++17 -I pc/driver pc/test/link_health_test.cpp && ./a.out
#include "link_health.h"
#include <cstdio>
#include <functional>
static int bad;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); ++bad; } } while (0)
struct Run {
	LinkHealth l; double t = 1000; int ev[3] = {};
	void restart() { ++ev[l.reconfigure(t, 30e6, true)]; ++ev[l.reconfigure(t, 232e6, false)]; ++ev[l.reconfigure(t + 14, 30e6, true)]; ++ev[l.reconfigure(t + 14, 232e6, false)]; }
	void play(double ms, std::function<double(double)> bps) { const double t0 = t; for (; t < t0 + ms; t += 11.1) { ++ev[l.reconfigure(t, bps(t - t0), false)]; l.frame(t); } }
};
int main()
{
	auto flat = [](double) { return 232e6; };
	{ // a healthy stream: start-up restarts and the ramp don't count
		Run r; r.restart(); r.play(50, [](double) { return 12e6; }); r.restart(); r.play(20000, flat);
		auto w = r.l.window(); CHECK(w.known && w.low > 231e6 && w.high < 233e6); CHECK(r.l.restarts == 0 && !r.ev[1] && !r.ev[2]);
	}
	{ // single odd calls (Steam Link retunes every picture) aren't a back-off, half a second of it is
		Run r; r.play(6000, flat); r.l.window();
		r.play(10000, [](double x) { return std::fmod(x, 1000) < 11 ? 120e6 : 232e6; });
		auto w = r.l.window(); CHECK(w.low > 0.9 * w.high);
		r.play(10000, [](double x) { return x > 4000 && x < 5000 ? 175e6 : 232e6; });
		w = r.l.window(); CHECK(w.low < 0.9 * w.high); printf("dip: %.0f-%.0f\n", w.low / 1e6, w.high / 1e6);
	}
	{ // restarts while streaming count once per burst; after a pause they don't
		Run r; r.play(8000, flat); r.restart(); r.play(8000, flat); CHECK(r.l.restarts == 1 && r.ev[1] == 1);
		r.t += 39000; r.restart(); CHECK(r.l.restarts == 1 && r.ev[2] == 1);
		r.play(4000, [](double) { return 100e6; }); auto w = r.l.window(); CHECK(w.low > 231e6);   // coming back: not a dip
		r.play(8000, flat); r.restart(); CHECK(r.l.restarts == 2);
	}
	{ // the user lowers Steam Link's bitrate: a dip for a minute, then the new normal
		Run r; r.play(20000, flat); r.l.window(); int dips = 0;
		for (int i = 0; i < 12; ++i) { r.play(10000, [](double) { return 100e6; }); auto w = r.l.window(); dips += w.low < 0.9 * w.high; }
		CHECK(dips <= 6); printf("dips after a lower setting: %d of 12\n", dips);
	}
	puts(bad ? "FAILED" : "link_health: OK");
	return bad != 0;
}
