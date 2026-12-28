// RuBi's own AV1 encoder: a second NVENC session (API 12.0) next to Steam Link's HEVC one. It doesn't include either NVENC
// header, so rubi.cpp (API 11.1) and av1_enc.cpp (API 12.0) can both use it.
#pragma once
#include <cstdint>
#include <cstddef>
#include <d3d11_4.h>

namespace av1 {
struct Rate { uint32_t w, h, fps_num, fps_den, avg, max, vbv; };
struct Options { bool two_pass, aq; int aq_strength; uint32_t max_w, max_h; };
struct Locked { uint32_t frame_idx, bytes, pic_type, avg_qp; uint64_t timestamp; void *data; double ms; };

// All return 0 on success, else an NVENCSTATUS number (or -1); err gets a reason.
int open(ID3D11Device *dev, const Rate &r, const Options &o, char *err, size_t en);
bool is_open();
// key: Steam Link's own bitstream buffer; event: the event it waits on for this picture
int encode(ID3D11Texture2D *src, void *key, void *event, const Rate &r, uint32_t frame_idx, uint64_t timestamp,
           uint64_t duration, bool idr, char *err, size_t en);
bool owns(void *key);                          // a picture of ours is waiting under this key
int lock(void *key, bool nowait, Locked *out);
int unlock(void *key);
int invalidate(uint64_t timestamp);
void close();
}
