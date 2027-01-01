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
	{ Run r; r.play(20); const double ms = r.restarts(1000, 220); CHECK(ms > 7900 && ms < 9000); }             // can't be decoded, from the start
	{ Run r; r.fps = 25; r.play(20); CHECK(r.restarts(1000, 220) > 0); }
	{ Run r; r.play(20); CHECK(r.restarts(1000, 130) > 0); }
	{ Run r; r.play(3000); CHECK(r.restarts(1000, 220) > 0); }                                                 // a few good seconds prove nothing
	{ Run r; r.play(20); CHECK(r.restarts(80, 8.3) < 0); r.play(60000); CHECK(r.l.works); }                    // still connecting
	// Mia's log: the headset needs 1 to 4 s before it shows AV1, with a restart every 130 ms or so until then
	for (double ms : {1200., 1700., 4000., 6000.}) { Run r; r.fps = 144; r.play(20); CHECK(r.restarts((int)(ms / 130), 130) < 0); r.play(60000); CHECK(r.l.works); }
	{ Run r; r.play(20); for (int i = 0; i < 50; i++) { CHECK(r.restarts(20, 130) < 0); r.play(2000); } }      // stops for a moment every time
	{ ResetLoop l; double t = 1; int n = 0; l.picture(t, 960, 3840, -1); while (!l.restart(t, 4000)) t += 130, n++; CHECK(n > 29 && n < 33); }   // less patience
	// the 1.1.0 report (960 wide): fine for minutes, then bursts of 4 to 10 restarts every minute or two, at 25 to 90 fps
	for (double fps : {18., 25., 50., 90.}) for (double gap : {150., 220., 480.}) { Run r; r.fps = fps; r.play(15000); for (int i = 0; i < 200; i++) { CHECK(r.restarts(4 + i % 7, gap) < 0); r.play(3000 + i % 5 * 20000); } CHECK(r.restarts(500, gap) < 0); }
	{ Run r; r.play(15000); CHECK(r.l.works); r.w = 1280; r.mode = 1; r.play(20); CHECK(r.restarts(1000, 220) > 0); }   // another size has to prove itself
	{ Run r; r.play(15000); r.mode = 3; r.play(20); CHECK(r.restarts(1000, 220) > 0); }                        // and so does another colour mode
	puts(bad ? "FAILED" : "reset_loop: OK");
	return bad != 0;
}
