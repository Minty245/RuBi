// Host test for how the app reads the driver's log: g++ -std=c++17 -I app/src app/test/status_test.cpp app/src/settings_model.cpp
// Arguments: real logs, which must show no problems.
#include "settings_model.h"
#include <cstdio>
#include <fstream>
#include <iterator>
using namespace rubi;
static int bad;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); ++bad; } } while (0)
static std::string L(const std::string &l) { return "12:00:00.000 " + l + "\n"; }
static const std::string up = L("[RuBi] RuBi driver 1.1.2 loaded") + L("[RuBi] driver_vrlink.dll found: patched imports CreateInstance=0 GetProcAddress=1 D3D11CreateDevice=1") +
                              L("[RuBi] NVENC function list patched (active)");
static const std::string stream = L("[RuBi] Steam Link's encoder: preset P2, tuning ultra-low latency, async 1, ptd 1");
static const std::string works = L("[RuBi] reconfigure 1088x4352 -> 1088x6528, 4:4:4 in the gaze insets");
static std::string ids(const Status &s) { std::string o; for (auto &p : s.problems) o += p.first + " "; return o; }
static std::string win(int lo, int hi, int n) { char b[200]; snprintf(b, sizeof b, "[RuBi] HEVC: VBR, 90 fps, 300.0 Mbps (asked for 348.0), encode 8.00 ms avg 9.00 max, average QP 24.0, Steam Link's target %d-%d Mbps, %d restarts", lo, hi, n); return L(b); }
int main(int argc, char **argv)
{
	{   // AV1 that keeps running proves the headset part is there; restarts, HEVC or a new start of SteamVR don't
		auto av1 = [](int n) { std::string w = win(200, 200, n); return w.replace(w.find("HEVC"), 4, "AV1"); };
		CHECK(!parse_log(up + stream + works + av1(0) + av1(0)).headset_works);
		CHECK(parse_log(up + stream + works + av1(0) + av1(0) + av1(0)).headset_works);
		CHECK(!parse_log(up + stream + works + av1(0) + av1(0) + av1(3)).headset_works);
		CHECK(!parse_log(up + stream + works + win(200, 200, 0) + win(200, 200, 0) + win(200, 200, 0)).headset_works);
		CHECK(!parse_log(up + stream + works + av1(0) + av1(0) + av1(0) + up).headset_works);
	}
	struct { const char *line, *id; char until; } c[] = {
		{"[RuBi] Steam Link Pyrowave is loaded in SteamVR: staying out (disable one of the two)", "pyrowave", 'd'},
		{"[RuBi] Steam Link Pyrowave is loaded in SteamVR: not hooking (disable one of the two)", "pyrowave", 'd'},
		{"[RuBi] %TEMP%\\rubi_off (or slfc_off) present: inactive", "switched_off", 'd'},
		{"[RuBi] NVENC function list version 0x7002000c (expected 0x7002000b): staying out", "unknown_version", 'd'},
		{"[RuBi] NVENC function list patched (INCOMPLETE, inactive)", "unknown_version", 'd'},
		{"[RuBi] driver_vrlink.dll found: patched imports CreateInstance=0 GetProcAddress=0 D3D11CreateDevice=1", "unknown_version", 'd'},
		{"[RuBi] back to Steam Link's own 1088x4352 (reset): FAILED - the stream will likely stop (20: x)", "stream_lost", 's'},
		{"[RuBi] Steam Link's own encode 1088x4352 failed (20: Internal Error)", "stream_lost", 's'},
		{"[RuBi] encode failed: vrlink's D3D11 device was REMOVED (0x887a0005)", "stream_lost", 's'},
		{"[RuBi] AV1 stopped while streaming: restart the stream (the headset still expects AV1)", "av1_stopped", 's'},
		{"[RuBi] AV1 not used for this stream: the headset shows no AV1 picture (is the headset part up to date?)", "av1_off", 's'},
		{"[RuBi] could not build the packed picture (texture found, 8-bit NV12 input: full colour needs 10-bit); back to Steam Link's own picture (done), stock for the rest of this stream", "needs_10bit", 's'},
		{"[RuBi] could not build the packed picture (texture NOT found, unexpected input format); back to Steam Link's own picture (done), stock for the rest of this stream", "colour_failed", 's'},
		{"[RuBi] EncodePicture (packed 1088x6528) failed (8: x); back to Steam Link's own picture at 1088x4352: ok (0)", "colour_failed", 's'},
		{"[RuBi] 1088x4352 H.264 stream: left as it is (full colour is HEVC only)", "needs_hevc", 's'},
		{"[RuBi] watching vrlink's D3D11 device for its RGB atlas (late: no full colour until the stream restarts)", "late", 's'},
		{"[RuBi] 1280x5120: Steam Link restarted the stream 10 times in 2.1 s while packed (4:2:2): the headset can't decode this picture size", "headset_decode", 'c'},
		{"[RuBi] 1280x5120: stock 4:2:0 picture from now on: the headset couldn't decode it packed. Lower ...", "headset_decode", 'c'},
		{"[RuBi] reconfigure to 1088x6528 failed (8: x): stock picture at this size", "encoder_refused", 'c'},
		{"[RuBi] AV1 at 1088x6528 (4:4:4 in the gaze insets): x failed; plain 4:2:0 at this size", "encoder_refused", 'c'},
		{"[RuBi] check at 1088x4352: our luma vs Steam Link's differs by 80.00 of 1023 on average -> NOT aligned: Steam Link's own 4:2:0 picture at this size", "colour_failed", 'c'},
		{"[RuBi] NVENC refused the bitrate x1.50 (8: x): Steam Link's own bitrate for this stream", "multiplier_refused", 's'},
		{"[RuBi] NVENC refused constant bitrate (8: x): Steam Link's variable bitrate for this stream", "cbr_refused", 's'},
		{"[RuBi] NVENC refused our preset / two-pass / AQ (8: x): Steam Link's own settings for this stream", "options_refused", 's'},
		{"[RuBi] adaptive quantisation: buffers failed - off", "aq_off", 'd'},
		{"[RuBi] adaptive quantisation: Steam Link sent no QP map, so it has nothing to add to - off", "aq_off", 'd'},
		{"[vrlink patch] no slow reset: Steam Link's code not found - left stock", "pacing_failed", 'd'},
		{"[RuBi] GPU priority +3 refused by Windows (0x80070005); left at 0", "priority_refused", 'd'},
		{"[RuBi] shader main failed: x", "other", 's'},
		// not problems
		{"[RuBi] packed reconfigure 1088x6528 refused (20: x); trying again with an encoder reset", "", 0},
		{"[RuBi] reconfigure refused: vrlink's D3D11 device is fine (0x00000000)", "", 0},
		{"[RuBi] back to Steam Link's own 1088x4352: ok (0)", "", 0},
		{"[RuBi] 1088x4352: stock 4:2:0 picture", "", 0},
		{"[RuBi] adaptive quantisation ready: 40x214 cells of 32 px", "", 0},
		{"[vrlink patch] no slow reset: on", "", 0}, {"[vrlink patch] no slow reset: off (Steam Link's own)", "", 0},
		{"[RuBi] Steam Link restarted the encoder (#1 while streaming): its target was 232 Mbps, the last picture took 8.0 ms", "", 0},
	};
	for (auto &t : c) {
		const std::string want = *t.id ? std::string(t.id) + " " : "", base = up + stream + L(t.line);
		const std::string got = ids(parse_log(base));
		if (got != want) { printf("FAILED: %s\n   -> '%s', wanted '%s'\n", t.line, got.c_str(), want.c_str()); ++bad; }
		if (!*t.id) continue;
		const bool after_size = !ids(parse_log(base + works)).empty(), after_stream = !ids(parse_log(base + stream)).empty();
		CHECK(after_size == (t.until != 'c')); CHECK(after_stream == (t.until == 'd')); CHECK(ids(parse_log(base + up)).empty());
	}
	CHECK(!ids(parse_log(up + stream + L(c[17].line) + L("[RuBi] reconfigure 1280x5120 -> 1280x5120, off (no full colour mode fits this size)"))).empty());

	// the sizes each mode takes, as the driver decides them
	CHECK(mode_max_width(4) == 1216 && mode_max_width(3) == 1024 && mode_max_width(1) == 1280);
	CHECK(mode_at(4, 1280, 5120) == 1 && mode_at(4, 1216, 4864) == 4 && mode_at(3, 1088, 4352) == 1 && mode_at(1, 1344, 5376) == -1 && mode_at(-1, 768, 3072) == -1);

	// the link at a multiplier
	const std::string set = L("[RuBi] settings: mode off (stock 4:2:0)") + L("[RuBi]   RuBi adaptive quantisation on") + L("[RuBi]   bitrate multiplier 1.50x (live)") + L("[RuBi]   faster recovery off");
	auto reps = [](const std::string &s, int n) { std::string o; while (n--) o += s; return o; };
	CHECK(!parse_log(up + set + stream + reps(win(232, 232, 0), 90)).link_struggling);
	{ Status s = parse_log(up + set + stream + reps(win(232, 232, 0), 5) + win(190, 232, 0) + win(232, 232, 1)); CHECK(!s.link_struggling && s.multiplier == 1.5 && s.link_dips == 1 && s.link_restarts == 1); }
	const std::string rough = reps(win(232, 232, 0), 5) + win(190, 232, 0) + win(185, 232, 1) + win(175, 232, 1) + reps(win(232, 232, 1), 40);
	{ Status s = parse_log(up + set + stream + rough); CHECK(s.link_struggling && s.link_dips == 3 && s.link_restarts == 1); }
	{ Status s = parse_log(up + set + stream + rough + L("[RuBi] settings: mode off") + L("[RuBi]   bitrate multiplier 1.25x (live)") + win(180, 232, 1) + reps(win(232, 232, 1), 5)); CHECK(!s.link_struggling && s.multiplier == 1.25); }
	{ Status s = parse_log(up + set + stream + rough + L("[RuBi] settings: mode off") + win(232, 232, 1)); CHECK(!s.link_struggling && s.multiplier == 1); }
	CHECK(!parse_log(up + set + stream + reps(win(190, 232, 0) + reps(win(232, 232, 0), 11), 20)).link_struggling);   // one dip every two minutes
	CHECK(!parse_log(up + set + stream + rough + up).link_struggling);
	CHECK(parse_log(L("[RuBi] bitrate 1.30x (set 1.30x): Steam Link 232 Mbps -> 302 Mbps, 3 brakes so far")).multiplier == 1.3);   // start scrolled away

	for (int i = 1; i < argc; ++i) {
		std::ifstream f(argv[i]);
		Status s = parse_log(std::string(std::istreambuf_iterator<char>(f), {}));
		printf("%s: %dx%d %s, %.2fx, live %d, problems: %s\n", argv[i], s.width, s.height, s.mode.c_str(), s.multiplier, s.live, ids(s).c_str());
		CHECK(s.problems.empty());
	}
	puts(bad ? "FAILED" : "status: OK");
	return bad != 0;
}
