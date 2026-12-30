// RuBi's own AV1 encoder: a second NVENC session (API 12.0) next to Steam Link's HEVC one. It doesn't include either NVENC
// header, so rubi.cpp (API 11.1) and av1_enc.cpp (API 12.0) can both use it.
#pragma once
#include <cstdint>
#include <cstddef>
#include <d3d11_4.h>

namespace av1 {
struct Rate { uint32_t w, h, fps_num, fps_den, avg, max, vbv, cbr; };   // cbr: constant bitrate at avg
struct Options { bool two_pass, aq; int aq_strength; int preset; };   // preset 1-7, 0 = P2
struct Picture {
	ID3D11Texture2D *src;
	void *key;                     // Steam Link's own bitstream buffer
	void *event;                   // the event it waits on for this picture
	uint32_t frame_idx;
	uint64_t timestamp, duration;
	bool idr;
	const int8_t *qmap;            // quantiser offsets (AV1's 0-255 scale), one per 64x64 block; may be null
	uint32_t qmap_n;
	const uint8_t *tail;           // added after the picture's own data (the colour marker); may be null
	uint32_t tail_n;
};
struct Locked { uint32_t frame_idx, bytes, pic_type, avg_qp; uint64_t timestamp; void *data; uint32_t w, h; };   // w, h: the picture's size

// All return 0 on success, else an NVENCSTATUS number (or -1); err gets a reason.
int open(ID3D11Device *dev, const Rate &r, const Options &o, char *err, size_t en);
bool is_open();
int encode(const Picture &pic, const Rate &r, char *err, size_t en);
bool owns(void *key);                          // a picture of ours is waiting under this key
int lock(void *key, bool nowait, Locked *out);
int unlock(void *key);
int invalidate(uint64_t timestamp);
void close(bool keep = false);                 // keep: pictures on their way are finished and can still be collected
void forget(void *key);                        // Steam Link destroyed this bitstream buffer
size_t buffers();
bool stream_size(const uint8_t *p, size_t n, uint32_t *w, uint32_t *h);   // the size a keyframe's sequence header gives
bool constant_bitrate();                       // CBR is in use (asked for, and not refused)
}
