// RuBi's own AV1 encoder (see av1_enc.h).
// Steam Link's NVENC session stays open but idle. Its pictures are copied into our textures and encoded here with Steam
// Link's own settings (P2, ultra-low latency, VBR, its bitrate and buffer, no regular keyframes). NVENC lets an event belong
// to one session only (NV_ENC_ERR_INVALID_PARAM on a 4080 Super otherwise), so ours has its own, and a small thread passes
// each "frame is ready" on to the event Steam Link waits on.
#include <windows.h>
#include <initguid.h>
#include "../third_party/nvenc12/nvEncodeAPI.h"
#include "av1_enc.h"
#include <atomic>
#include <cstdio>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace av1 {
namespace {
struct Slot {
	void *key = nullptr;
	ID3D11Texture2D *tex = nullptr;
	D3D11_TEXTURE2D_DESC desc = {};
	NV_ENC_REGISTERED_PTR reg = nullptr;
	NV_ENC_INPUT_PTR mapped = nullptr;
	NV_ENC_OUTPUT_PTR out = nullptr;
	HANDLE ev = nullptr;             // ours, registered with our session
	bool waiting = false, locked = false;   // being encoded; collected by Steam Link and not given back yet
	std::atomic<bool> ready{false};         // waiting, and data / res are already here
	uint64_t used = 0;
	uint32_t w = 0, h = 0;
	std::vector<uint8_t> tail, data;        // the marker; the picture with the marker behind it, in our own memory
	Locked res = {};
};

// Passes our events on to Steam Link's, in the order the pictures went in (NVENC finishes them in that order).
struct Relay {
	std::mutex m;
	std::condition_variable cv;
	std::deque<std::pair<HANDLE, HANDLE>> q;     // ours, Steam Link's
	bool quit = false;
	std::thread t;

	void run()
	{
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
		std::unique_lock<std::mutex> lk(m);
		for (;;) {
			cv.wait(lk, [&] { return quit || !q.empty(); });
			if (q.empty()) return;
			const auto p = q.front();
			lk.unlock();
			const DWORD r = WaitForSingleObject(p.first, 100);
			lk.lock();
			if (r == WAIT_TIMEOUT && !quit) continue;    // still encoding; when stopping, Steam Link isn't left waiting
			q.pop_front();
			SetEvent(p.second);
		}
	}
	void push(HANDLE ours, HANDLE theirs)
	{
		{ std::lock_guard<std::mutex> lk(m); q.emplace_back(ours, theirs); }
		cv.notify_one();
	}
	void flush(HANDLE ours)      // until the thread has let go of this event (200 ms at most)
	{
		for (int k = 0; k < 200; ++k) {
			{
				std::lock_guard<std::mutex> lk(m);
				bool there = false;
				for (auto &p : q) there |= p.first == ours;
				if (!there) return;
			}
			Sleep(1);
		}
	}
	void start() { quit = false; t = std::thread([this] { run(); }); }
	void stop()
	{
		{ std::lock_guard<std::mutex> lk(m); quit = true; }
		cv.notify_one();
		if (t.joinable()) t.join();
		q.clear();
	}
};
NV_ENCODE_API_FUNCTION_LIST api;
void *enc = nullptr;
ID3D11Device *dev = nullptr;
ID3D11DeviceContext *ctx = nullptr;
ID3D11Multithread *mt = nullptr;
NV_ENC_CONFIG cfg;
NV_ENC_INITIALIZE_PARAMS ip;
Rate last = {};
Options opts = {};
uint64_t since = 0;              // timestamp of this session's first picture (a keyframe)
bool started = false;
bool cbr_refused = false;        // by NVENC, in this session
std::vector<std::shared_ptr<Slot>> slots;   // one per bitstream buffer of Steam Link's; guarded by mx
std::atomic<int> collecting{0};  // threads inside NvEncLockBitstream, which runs without mx
uint64_t pictures = 0;
const size_t kKeep = 24;         // Steam Link uses 6 at a time and makes new ones for every picture size
Relay &relay = *new Relay;       // never destroyed: SteamVR can exit mid-stream, and a running std::thread's destructor aborts
std::recursive_mutex mx;

int fail(char *err, size_t en, const char *what, NVENCSTATUS r)
{
	const char *m = enc && api.nvEncGetLastErrorString ? api.nvEncGetLastErrorString(enc) : nullptr;
	snprintf(err, en, "%s (%d%s%s)", what, (int)r, m && *m ? ": " : "", m ? m : "");
	return r ? (int)r : -1;
}

void set_rate(const Rate &r)
{
	ip.encodeWidth = ip.darWidth = r.w;
	ip.encodeHeight = ip.darHeight = r.h;
	ip.frameRateNum = r.fps_num; ip.frameRateDen = r.fps_den ? r.fps_den : 1;
	const bool cbr = r.cbr && !cbr_refused;
	cfg.rcParams.rateControlMode = cbr ? NV_ENC_PARAMS_RC_CBR : NV_ENC_PARAMS_RC_VBR;
	cfg.rcParams.averageBitRate = r.avg;
	cfg.rcParams.maxBitRate = cbr ? r.avg : r.max;
	cfg.rcParams.vbvBufferSize = r.vbv;
	cfg.rcParams.vbvInitialDelay = 0;
	last = r;
}

void drop_input(Slot &s)
{
	if (s.mapped) { api.nvEncUnmapInputResource(enc, s.mapped); s.mapped = nullptr; }
	if (s.reg) { api.nvEncUnregisterResource(enc, s.reg); s.reg = nullptr; }
	if (s.tex) { s.tex->Release(); s.tex = nullptr; }
}
}   // namespace

namespace {
void drop_event(HANDLE &h)
{
	if (!h) return;
	NV_ENC_EVENT_PARAMS ep = {};
	ep.version = NV_ENC_EVENT_PARAMS_VER;
	ep.completionEvent = h;
	api.nvEncUnregisterAsyncEvent(enc, &ep);
	CloseHandle(h);
	h = nullptr;
}
}   // namespace

namespace {
Slot *find(void *key)
{
	for (auto &s : slots) if (s->key == key) return s.get();
	return nullptr;
}

// NVENC's buffer into our own memory, and back to NVENC right away. Without mx: it may wait.
NVENCSTATUS collect(Slot &s, bool nowait)
{
	NV_ENC_LOCK_BITSTREAM lb = {};
	lb.version = NV_ENC_LOCK_BITSTREAM_VER;
	lb.doNotWait = nowait ? 1 : 0;
	lb.outputBitstream = s.out;
	const NVENCSTATUS n = api.nvEncLockBitstream(enc, &lb);
	if (n != NV_ENC_SUCCESS) return n;
	const uint8_t *d = static_cast<const uint8_t *>(lb.bitstreamBufferPtr);
	s.data.assign(d, d + lb.bitstreamSizeInBytes);
	s.data.insert(s.data.end(), s.tail.begin(), s.tail.end());
	s.res = {lb.frameIdx, (uint32_t)s.data.size(), (uint32_t)lb.pictureType, lb.frameAvgQP, lb.outputTimeStamp, s.data.data(), s.w, s.h};
	api.nvEncUnlockBitstream(enc, s.out);
	s.ready = true;
	return NV_ENC_SUCCESS;
}

// a picture still being encoded: wait for it (ms at most), so that Steam Link can still collect it
void finish(Slot &s, int ms)
{
	for (; s.waiting && !s.ready && ms > 0; --ms) {
		const NVENCSTATUS n = collect(s, true);
		if (n != NV_ENC_ERR_LOCK_BUSY && n != NV_ENC_ERR_ENCODER_BUSY) break;
		Sleep(1);
	}
	if (s.ev) relay.flush(s.ev);
}

void drop(Slot &s)               // everything NVENC knows about; a collected picture stays
{
	drop_input(s);
	if (s.out) { api.nvEncDestroyBitstreamBuffer(enc, s.out); s.out = nullptr; }
	drop_event(s.ev);
}
void wait_collectors() { while (collecting.load()) Sleep(0); }
}   // namespace

bool is_open() { return enc != nullptr; }

void close(bool keep)
{
	std::lock_guard<std::recursive_mutex> lk(mx);
	wait_collectors();
	if (enc && keep)
		for (auto &s : slots) finish(*s, 1000);
	relay.stop();
	if (enc) {
		for (auto &s : slots) drop(*s);
		api.nvEncDestroyEncoder(enc);
	}
	enc = nullptr;
	if (!keep) slots.clear();
	if (mt) { mt->Release(); mt = nullptr; }
	if (ctx) { ctx->Release(); ctx = nullptr; }
	if (dev) { dev->Release(); dev = nullptr; }
}

void forget(void *key)
{
	std::lock_guard<std::recursive_mutex> lk(mx);
	for (size_t i = 0; i < slots.size(); ++i) {
		if (slots[i]->key != key) continue;
		wait_collectors();
		if (enc) { finish(*slots[i], 200); drop(*slots[i]); }
		slots.erase(slots.begin() + (ptrdiff_t)i);
		return;
	}
}
size_t buffers()
{
	std::lock_guard<std::recursive_mutex> lk(mx);
	return slots.size();
}

bool constant_bitrate()
{
	std::lock_guard<std::recursive_mutex> lk(mx);
	return enc && last.cbr && !cbr_refused;
}

int open(ID3D11Device *d, const Rate &r, const Options &o, char *err, size_t en)
{
	std::lock_guard<std::recursive_mutex> lk(mx);
	opts = o;
	started = false;
	close(true);        // pictures from a session before this one can still be collected
	HMODULE m = GetModuleHandleA("nvEncodeAPI64.dll");     // Steam Link has it loaded
	typedef NVENCSTATUS(NVENCAPI *Create)(NV_ENCODE_API_FUNCTION_LIST *);
	Create create = m ? reinterpret_cast<Create>(reinterpret_cast<void *>(GetProcAddress(m, "NvEncodeAPICreateInstance"))) : nullptr;
	if (!create) return fail(err, en, "nvEncodeAPI64.dll not found", NV_ENC_ERR_NO_ENCODE_DEVICE);
	memset(&api, 0, sizeof(api));
	api.version = NV_ENCODE_API_FUNCTION_LIST_VER;
	NVENCSTATUS n = create(&api);
	if (n != NV_ENC_SUCCESS) return fail(err, en, "this NVIDIA driver has no NVENC 12", n);

	NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS op = {};
	op.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
	op.deviceType = NV_ENC_DEVICE_TYPE_DIRECTX;
	op.device = d;
	op.apiVersion = NVENCAPI_VERSION;
	n = api.nvEncOpenEncodeSessionEx(&op, &enc);
	if (n != NV_ENC_SUCCESS) {
		int x = fail(err, en, "could not open a second encoder", n);
		if (enc) api.nvEncDestroyEncoder(enc);
		enc = nullptr;
		return x;
	}
	dev = d; dev->AddRef();
	dev->GetImmediateContext(&ctx);
	if (FAILED(ctx->QueryInterface(__uuidof(ID3D11Multithread), (void **)&mt))) mt = nullptr;
	auto stop = [&](const char *what, NVENCSTATUS s) { int x = fail(err, en, what, s); close(true); return x; };

	uint32_t count = 0, got = 0;
	api.nvEncGetEncodeGUIDCount(enc, &count);
	std::vector<GUID> guids(count ? count : 1);
	api.nvEncGetEncodeGUIDs(enc, guids.data(), count, &got);
	bool have = false;
	for (uint32_t i = 0; i < got && i < count; ++i) have |= !memcmp(&guids[i], &NV_ENC_CODEC_AV1_GUID, sizeof(GUID));
	if (!have) return stop("this graphics card has no AV1 encoder (RTX 40 or newer needed)", NV_ENC_ERR_UNSUPPORTED_DEVICE);

	NV_ENC_PRESET_CONFIG pc = {};
	pc.version = NV_ENC_PRESET_CONFIG_VER;
	pc.presetCfg.version = NV_ENC_CONFIG_VER;
	static const GUID presets[8] = {NV_ENC_PRESET_P2_GUID, NV_ENC_PRESET_P1_GUID, NV_ENC_PRESET_P2_GUID, NV_ENC_PRESET_P3_GUID,
	                                NV_ENC_PRESET_P4_GUID, NV_ENC_PRESET_P5_GUID, NV_ENC_PRESET_P6_GUID, NV_ENC_PRESET_P7_GUID};
	const GUID preset = presets[o.preset >= 1 && o.preset <= 7 ? o.preset : 0];
	n = api.nvEncGetEncodePresetConfigEx(enc, NV_ENC_CODEC_AV1_GUID, preset, NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY, &pc);
	if (n != NV_ENC_SUCCESS) return stop("no AV1 preset", n);
	cfg = pc.presetCfg;
	cfg.version = NV_ENC_CONFIG_VER;
	cfg.profileGUID = NV_ENC_AV1_PROFILE_MAIN_GUID;
	cfg.gopLength = NVENC_INFINITE_GOPLENGTH;
	cfg.frameIntervalP = 1;
	cfg.rcParams.version = NV_ENC_RC_PARAMS_VER;
	cfg.rcParams.multiPass = o.two_pass ? NV_ENC_TWO_PASS_QUARTER_RESOLUTION : NV_ENC_MULTI_PASS_DISABLED;
	cfg.rcParams.enableAQ = o.aq ? 1 : 0;
	cfg.rcParams.aqStrength = o.aq ? (uint32_t)o.aq_strength : 0;
	cfg.rcParams.enableTemporalAQ = 0;
	cfg.rcParams.enableLookahead = 0;
	cfg.rcParams.lookaheadDepth = 0;
	cfg.rcParams.zeroReorderDelay = 1;
	cfg.rcParams.qpMapMode = NV_ENC_QP_MAP_DELTA;
	NV_ENC_CONFIG_AV1 &a = cfg.encodeCodecConfig.av1Config;
	a.level = NV_ENC_LEVEL_AV1_AUTOSELECT;
	a.tier = NV_ENC_TIER_AV1_1;
	a.outputAnnexBFormat = 0;
	a.repeatSeqHdr = 1;
	a.chromaFormatIDC = 1;
	a.inputPixelBitDepthMinus8 = 2;
	a.pixelBitDepthMinus8 = 2;
	a.idrPeriod = NVENC_INFINITE_GOPLENGTH;
	a.enableCustomTileConfig = 0;
	a.numTileColumns = 1;
	a.numTileRows = 4;
	a.colorPrimaries = NV_ENC_VUI_COLOR_PRIMARIES_BT709;
	a.transferCharacteristics = NV_ENC_VUI_TRANSFER_CHARACTERISTIC_BT709;
	a.matrixCoefficients = NV_ENC_VUI_MATRIX_COEFFS_BT709;
	a.colorRange = 1;

	memset(&ip, 0, sizeof(ip));
	ip.version = NV_ENC_INITIALIZE_PARAMS_VER;
	ip.encodeGUID = NV_ENC_CODEC_AV1_GUID;
	ip.presetGUID = preset;
	ip.tuningInfo = NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY;
	ip.enableEncodeAsync = 1;
	ip.enablePTD = 1;
	// The picture's own size, not Steam Link's 3200x8192: some NVIDIA drivers write the maximum into the stream as the
	// picture size, and the headset then sets up for 3264x8192 and never gets going (first user report, 1.1.0).
	ip.maxEncodeWidth = r.w;
	ip.maxEncodeHeight = r.h;
	ip.encodeConfig = &cfg;
	cbr_refused = false;
	set_rate(r);
	n = api.nvEncInitializeEncoder(enc, &ip);
	if (n != NV_ENC_SUCCESS) return stop("AV1 encoder refused Steam Link's settings", n);
	relay.start();
	return 0;
}

int encode(const Picture &pic, const Rate &r, char *err, size_t en)
{
	std::lock_guard<std::recursive_mutex> lk(mx);
	if (!enc) { snprintf(err, en, "not open"); return -1; }
	ID3D11Texture2D *src = pic.src;
	void *key = pic.key;
	bool idr = pic.idr;
	NVENCSTATUS n;
	if (r.w != last.w || r.h != last.h) {      // another size: a new session, see open()
		ID3D11Device *d = dev;
		d->AddRef();
		const Options o = opts;
		const int e = open(d, r, o, err, en);
		d->Release();
		if (e) return e;
	} else if (memcmp(&r, &last, sizeof(r))) {
		set_rate(r);
		NV_ENC_RECONFIGURE_PARAMS rp = {};
		rp.version = NV_ENC_RECONFIGURE_PARAMS_VER;
		rp.reInitEncodeParams = ip;
		n = api.nvEncReconfigureEncoder(enc, &rp);
		if (n != NV_ENC_SUCCESS && r.cbr && !cbr_refused) {      // once more as variable bitrate
			cbr_refused = true;
			set_rate(r);
			rp.reInitEncodeParams = ip;
			if (api.nvEncReconfigureEncoder(enc, &rp) == NV_ENC_SUCCESS) n = NV_ENC_SUCCESS;
			else cbr_refused = false;
		}
		if (n != NV_ENC_SUCCESS) return fail(err, en, "changing the bitrate failed", n);
	}
	if (!started) { started = true; since = pic.timestamp; idr = true; }
	if (!pic.event) { snprintf(err, en, "Steam Link doesn't wait for frames with an event"); return -1; }
	Slot *s = find(key);
	if (!s) {
		while (slots.size() >= kKeep) {      // the longest unused one goes
			size_t old = slots.size();
			for (size_t i = 0; i < slots.size(); ++i)
				if (!slots[i]->waiting && !slots[i]->locked && (old == slots.size() || slots[i]->used < slots[old]->used)) old = i;
			if (old == slots.size()) break;
			drop(*slots[old]);
			slots.erase(slots.begin() + (ptrdiff_t)old);
		}
		if (slots.size() >= 64) { snprintf(err, en, "too many bitstream buffers in use"); return -1; }
		slots.push_back(std::make_shared<Slot>());
		s = slots.back().get();
		s->key = key;
	}
	if (!s->out) {
		NV_ENC_CREATE_BITSTREAM_BUFFER cb = {};
		cb.version = NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
		n = api.nvEncCreateBitstreamBuffer(enc, &cb);
		if (n != NV_ENC_SUCCESS) return fail(err, en, "no bitstream buffer", n);
		s->out = cb.bitstreamBuffer;
		s->ev = CreateEventA(nullptr, FALSE, FALSE, nullptr);
		NV_ENC_EVENT_PARAMS ep = {};
		ep.version = NV_ENC_EVENT_PARAMS_VER;
		ep.completionEvent = s->ev;
		n = s->ev ? api.nvEncRegisterAsyncEvent(enc, &ep) : NV_ENC_ERR_OUT_OF_MEMORY;
		if (n != NV_ENC_SUCCESS) {
			const int x = fail(err, en, "our event was refused", n);
			if (s->ev) { CloseHandle(s->ev); s->ev = nullptr; }
			api.nvEncDestroyBitstreamBuffer(enc, s->out);
			s->out = nullptr;
			return x;
		}
	}
	if (s->mapped) { api.nvEncUnmapInputResource(enc, s->mapped); s->mapped = nullptr; }
	s->waiting = s->locked = false;
	s->ready = false;
	s->used = ++pictures;
	s->w = r.w; s->h = r.h;

	D3D11_TEXTURE2D_DESC d;
	src->GetDesc(&d);
	if (!s->tex || d.Width != s->desc.Width || d.Height != s->desc.Height || d.Format != s->desc.Format) {
		drop_input(*s);
		s->desc = d;
		D3D11_TEXTURE2D_DESC c = d;
		c.MipLevels = 1; c.ArraySize = 1; c.Usage = D3D11_USAGE_DEFAULT; c.CPUAccessFlags = 0; c.MiscFlags = 0;
		HRESULT hr = dev->CreateTexture2D(&c, nullptr, &s->tex);
		if (FAILED(hr)) { s->tex = nullptr; snprintf(err, en, "no input texture (0x%08lx)", (unsigned long)hr); return -1; }
		NV_ENC_REGISTER_RESOURCE rr = {};
		rr.version = NV_ENC_REGISTER_RESOURCE_VER;
		rr.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
		rr.width = d.Width; rr.height = d.Height;
		rr.resourceToRegister = s->tex;
		rr.bufferFormat = NV_ENC_BUFFER_FORMAT_YUV420_10BIT;
		rr.bufferUsage = NV_ENC_INPUT_IMAGE;
		n = api.nvEncRegisterResource(enc, &rr);
		if (n != NV_ENC_SUCCESS) { drop_input(*s); return fail(err, en, "input texture refused", n); }
		s->reg = rr.registeredResource;
	}
	if (mt) mt->Enter();
	ctx->CopyResource(s->tex, src);
	if (mt) mt->Leave();
	NV_ENC_MAP_INPUT_RESOURCE mr = {};
	mr.version = NV_ENC_MAP_INPUT_RESOURCE_VER;
	mr.registeredResource = s->reg;
	n = api.nvEncMapInputResource(enc, &mr);
	if (n != NV_ENC_SUCCESS) return fail(err, en, "input texture could not be mapped", n);
	s->mapped = mr.mappedResource;

	NV_ENC_PIC_PARAMS p = {};
	p.version = NV_ENC_PIC_PARAMS_VER;
	p.inputWidth = r.w; p.inputHeight = r.h; p.inputPitch = r.w;
	p.encodePicFlags = idr ? (NV_ENC_PIC_FLAG_FORCEIDR | NV_ENC_PIC_FLAG_OUTPUT_SPSPPS) : 0;
	p.frameIdx = pic.frame_idx;
	p.inputTimeStamp = pic.timestamp;
	p.inputDuration = pic.duration;
	p.inputBuffer = s->mapped;
	p.outputBitstream = s->out;
	p.completionEvent = s->ev;
	p.bufferFmt = mr.mappedBufferFmt;
	p.pictureStruct = NV_ENC_PIC_STRUCT_FRAME;
	if (pic.qmap && pic.qmap_n == ((r.w + 63) / 64) * ((r.h + 63) / 64)) {
		p.qpDeltaMap = const_cast<int8_t *>(pic.qmap);
		p.qpDeltaMapSize = pic.qmap_n;
	}
	s->tail.assign(pic.tail, pic.tail + (pic.tail ? pic.tail_n : 0));
	p.codecPicParams.av1PicParams.numTileColumns = cfg.encodeCodecConfig.av1Config.numTileColumns;
	p.codecPicParams.av1PicParams.numTileRows = cfg.encodeCodecConfig.av1Config.numTileRows;
	n = api.nvEncEncodePicture(enc, &p);
	if (n != NV_ENC_SUCCESS) {
		int x = fail(err, en, "encoding failed", n);
		api.nvEncUnmapInputResource(enc, s->mapped);
		s->mapped = nullptr;
		return x;
	}
	s->waiting = true;
	relay.push(s->ev, (HANDLE)pic.event);
	return 0;
}

bool owns(void *key)
{
	std::lock_guard<std::recursive_mutex> lk(mx);
	const Slot *s = find(key);
	return s && (s->waiting || s->locked);
}

int lock(void *key, bool nowait, Locked *o)
{
	std::shared_ptr<Slot> s;
	bool ready;
	{
		std::lock_guard<std::recursive_mutex> lk(mx);
		for (auto &c : slots) if (c->key == key) s = c;
		if (!s || !s->waiting) return -1;
		ready = s->ready;
		if (!ready && !enc) return -1;       // its session closed before it was done
		if (!ready) ++collecting;            // keeps the session open meanwhile
	}
	if (!ready) {
		const NVENCSTATUS n = collect(*s, nowait);
		--collecting;
		if (n != NV_ENC_SUCCESS) return (int)n;
	}
	std::lock_guard<std::recursive_mutex> lk(mx);
	s->waiting = false; s->ready = false; s->locked = true;
	if (s->mapped) { api.nvEncUnmapInputResource(enc, s->mapped); s->mapped = nullptr; }
	*o = s->res;
	return 0;
}

int unlock(void *key)
{
	std::lock_guard<std::recursive_mutex> lk(mx);
	Slot *s = find(key);
	if (!s || !s->locked) return -1;
	s->locked = false;
	return 0;
}

int invalidate(uint64_t ts)
{
	std::lock_guard<std::recursive_mutex> lk(mx);
	if (enc && started && ts < since) return 0;       // older than this session's keyframe: nothing refers to it
	return enc ? (int)api.nvEncInvalidateRefFrames(enc, ts) : -1;
}

bool stream_size(const uint8_t *p, size_t n, uint32_t *w, uint32_t *h)
{
	if (n < 12 || p[0] != 0x12 || p[1] != 0 || p[2] != 0x0a || p[3] >= 0x80 || n < (size_t)p[3] + 4) return false;
	const uint8_t *d = p + 4;
	const size_t bits = (size_t)p[3] * 8;
	size_t at = 0;
	auto get = [&](int k) { uint32_t v = 0; while (k--) { v = v << 1 | (at < bits ? d[at / 8] >> (7 - at % 8) & 1u : 0u); ++at; } return v; };
	get(3);                                           // seq_profile
	get(1);                                           // still_picture
	if (get(1)) get(5);                               // reduced_still_picture_header: only the level
	else {
		if (get(1)) return false;                     // timing info: not from NVENC as we set it up
		const bool delay = get(1);
		for (uint32_t k = get(5) + 1; k; --k) {       // operating points
			get(12);
			if (get(5) > 7) get(1);
			if (delay && get(1)) get(4);
		}
	}
	const int wb = (int)get(4) + 1, hb = (int)get(4) + 1;
	*w = get(wb) + 1; *h = get(hb) + 1;
	return at <= bits;
}
}   // namespace av1
