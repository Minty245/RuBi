// Host test for pc/driver/reset_loop.h: g++ -std=c++17 -I pc/driver pc/test/reset_loop_test.cpp && ./a.out
#include "reset_loop.h"
#include <cstdio>
#include <initializer_list>
static int bad;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); ++bad; } } while (0)
struct Run {
	ResetLoop l; double t = 1e6; uint32_t w = 960; int mode = 4; double fps = 90;
	void play(double ms) { for (double e = t + ms; t < e; t += 1000 / fps) l.picture(t, w, 4 * w, mode); }
	// n restarts, every gap ms, each a pair 14 ms apart as Steam Link does it; after how many ms it gives up, -1 = never
	double restarts(int n, double gap) { const double t0 = t; while (n--) { if (l.restart(t) || l.restart(t + 14)) return t - t0; play(gap); } return -1; }
};
int main()
{
	{ Run r; r.play(20); const double ms = r.restarts(1000, 220); CHECK(ms > 1500 && ms < 2500); }             // can't be decoded, from the start
	{ Run r; r.fps = 25; r.play(20); CHECK(r.restarts(1000, 220) > 0); }
	{ Run r; r.play(20); CHECK(r.restarts(1000, 130) > 0); }
	{ Run r; r.play(3000); CHECK(r.restarts(1000, 220) > 0); }                                                 // a few good seconds prove nothing
	{ Run r; r.play(20); CHECK(r.restarts(80, 8.3) < 0); r.play(60000); CHECK(r.l.works); }                    // still connecting
	// the 1.1.0 report (960 wide): fine for minutes, then bursts of 4 to 10 restarts every minute or two, at 25 to 90 fps
	for (double fps : {18., 25., 50., 90.}) for (double gap : {150., 220., 480.}) { Run r; r.fps = fps; r.play(15000); for (int i = 0; i < 200; i++) { CHECK(r.restarts(4 + i % 7, gap) < 0); r.play(3000 + i % 5 * 20000); } CHECK(r.restarts(500, gap) < 0); }
	{ Run r; r.play(15000); CHECK(r.l.works); r.w = 1280; r.mode = 1; r.play(20); CHECK(r.restarts(1000, 220) > 0); }   // another size has to prove itself
	{ Run r; r.play(15000); r.mode = 3; r.play(20); CHECK(r.restarts(1000, 220) > 0); }                        // and so does another colour mode
	puts(bad ? "FAILED" : "reset_loop: OK");
	return bad != 0;
}
