// Rebuilds the pictures the stand-in encoder was given with the headset's own code (Steam Link Pyrowave, frame/decoder and
// frame/layer) and compares them with the atlas they came from.
// verify <folder> <first> <last> <expected mode: 5, 6 or -1 = Steam Link's own> <atlas.rgba16f> <view width>
#include "slp_unpack.hpp"
#include "volk.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
extern "C" int glue_marker(const uint8_t *, size_t, int[5]);
static std::vector<uint8_t> rd(const std::string &f) { FILE *p = fopen(f.c_str(), "rb"); std::vector<uint8_t> v; if (!p) return v; fseek(p, 0, SEEK_END); v.resize(ftell(p)); rewind(p); if (v.size() && fread(v.data(), 1, v.size(), p) != v.size()) v.clear(); fclose(p); return v; }
static float half(uint16_t h) { int e = h >> 10 & 31, m = h & 1023; float f = e ? ldexpf(1024 + m, e - 25) : ldexpf(m, -24); return h >> 15 ? -f : f; }
static float sat(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static double psnr(double e, double n) { return e > 0 ? 10 * log10(n / e) : 99; }
int main(int c, char **v)
{
	if (c < 7) return 1;
	const int W = atoi(v[6]), H = 4 * W, want = atoi(v[4]);
	auto at = rd(v[5]); if (at.size() != size_t(W) * H * 8) { printf("atlas?\n"); return 1; }
	std::vector<float> ref(size_t(W) * H * 3); for (size_t i = 0; i < size_t(W) * H; i++) for (int k = 0; k < 3; k++) ref[i * 3 + k] = sat(half(((uint16_t *)at.data())[i * 4 + k]));
	slp::Unpacker u; std::string err; if (!u.init(&err)) { printf("%s\n", err.c_str()); return 1; }
	int bad = 0;
	for (int f = atoi(v[2]); f <= atoi(v[3]); f++) {
		const std::string b = std::string(v[1]) + "/pic" + std::to_string(f);
		auto t = rd(b + ".txt"), y = rd(b + ".yuv"), h = rd(b + ".hevc"); t.push_back(0);
		int w = 0, hh = 0, crop = 0, m[5] = {-1}; if (sscanf((char *)t.data(), "%d %d %d", &w, &hh, &crop) != 3 || y.empty() || h.empty()) { printf("pic %d missing\n", f); return 1; }
		const bool got = glue_marker(h.data(), h.size(), m);
		// what follows the marker must be the encoder's bytes, untouched
		size_t s = got ? 256 : 0; const bool tail = h.size() == s + 60000 + f && !memcmp(&h[s], "\0\0\0\1", 4) && (h[s + 4] >> 1 & 63) <= 21 && h[s + 6] == 0x55 && h.back() == 0x55;
		bool ok = tail && w - crop == W && hh == H && (got ? m[0] : -1) == want && (want < 0 ? w == W : w == W + m[4] && m[1] == W && m[2] == H);
		// the decoder pads to 192 columns; the padding holds rubbish
		const int Ws = (w + 191) / 192 * 192; std::vector<uint16_t> yp(size_t(Ws) * hh, 0x4d40), uv(size_t(Ws) * hh / 2, 0xb2c0); const uint16_t *p = (uint16_t *)y.data();
		for (int j = 0; j < hh; j++) for (int i = 0; i < w; i++) yp[size_t(j) * Ws + i] = p[size_t(j) * w + i] & 0xffc0;
		for (int j = 0; j < hh / 2; j++) for (int i = 0; i < w; i++) uv[size_t(j) * Ws + i] = p[size_t(w) * hh + size_t(j) * w + i] & 0xffc0;
		slp::PackedLayout l; if (got) { l.mode = m[0]; l.width = m[1]; l.height = m[2]; l.packed_height = m[3]; l.strip = m[4]; } else { l.width = Ws; l.height = l.packed_height = hh; }
		const int q = u.create_test_surface(Ws, hh, VK_FORMAT_G16_B16R16_2PLANE_420_UNORM, yp, uv, &err); std::vector<uint32_t> px; double ms;
		if (q < 0 || !u.unpack(q, l, &ms, &err) || !u.readback_rgba(q, px, &err)) { printf("rebuild: %s\n", err.c_str()); return 1; }
		double e[2] = {}; for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) { const uint32_t x = px[size_t(j) * Ws + i]; const float cr = (x & 1023) / 1023.f - 512 / 1023.f, yy = (x >> 10 & 1023) / 1023.f, cb = (x >> 20 & 1023) / 1023.f - 512 / 1023.f, r = yy + 1.5748f * cr, bb = yy + 1.8556f * cb, g = (yy - .2126f * r - .0722f * bb) / .7152f; const float o[3] = {sat(r), sat(g), sat(bb)}; for (int k = 0; k < 3; k++) { const double d = o[k] - ref[(size_t(j) * W + i) * 3 + k]; e[j / W & 1] += d * d; } }
		const double n = 6.0 * W * W, in = psnr(e[0], n), wide = psnr(e[1], n);
		if (want == 5) ok &= in > 50; else ok &= fabs(in - wide) < 1;   // plain: the insets are Steam Link's own too
		printf("picture %d: %dx%d shown as %dx%d, marker %d, insets %.1f dB, wide views %.1f dB -> %s\n", f, w, hh, w - crop, hh, got ? m[0] : -1, in, wide, ok ? "ok" : "WRONG");
		bad += !ok; u.release(q);
	}
	return bad ? 2 : 0;
}
