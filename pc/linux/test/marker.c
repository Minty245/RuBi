/* The headset layer's own marker check (Steam Link Pyrowave, frame/layer), for verify.cpp */
#include "slp_layer.c"
int glue_marker(const uint8_t *p, size_t n, int out[5]) { pk_layout_l l; if (!pk_parse_marker(p, n, &l)) return 0; out[0] = l.mode; out[1] = l.w; out[2] = l.h; out[3] = l.hp; out[4] = l.e; return 1; }
