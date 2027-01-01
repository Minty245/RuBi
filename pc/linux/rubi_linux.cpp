// RuBi for Linux: full colour (4:4:4 in the gaze insets) for Steam Link VR on a PC with Linux.
//
// Steam Link's own driver (driver_vrlink.so, in the same vrserver process) encodes with Vulkan Video on every graphics card.
// This is a second SteamVR driver. It changes no file of Steam's: one pointer in vrlink's memory (its dlsym) is swapped while
// SteamVR runs, so the Vulkan functions vrlink loads lead through here first. What changes on the way:
//   - vkCreateImage: the picture Steam Link hands to the encoder (W x 4W, four square views) is made E = W/2 wider (rounded
//     up to 64). Steam Link keeps drawing into its left part and never notices.
//   - vkCmdPipelineBarrier2: right before that picture goes to the encoder, one compute pass (pack.comp) puts the insets'
//     full colour into the new column, read from Steam Link's own RGB picture ("atlas").
//   - vkCreateVideoSessionParametersKHR, vkCmdBeginVideoCodingKHR, vkCmdEncodeVideoKHR: the encoder is told the wider size.
//     The stream's header marks the column as cropped away, so the visible picture keeps Steam Link's own size.
//   - vkGetQueryPoolResults: a marker for the headset (an SEI message) is put in front of each finished picture.
// The headset part (Steam Link Pyrowave's Frame layer, v7.39 or newer) finds the marker and rebuilds the picture.
//
// Anything unexpected leaves Steam Link's own picture: a size that doesn't fit is never touched, and a single picture that
// couldn't be packed is sent as plain 4:2:0 and marked as such.
//
// Settings: ~/.local/share/RuBi/settings.txt, "mode=444f" (default) or "mode=off", "rate_control=cbr" (default; see Rate) or "vbr",
// read whenever a stream starts.
// Off switch: a file /tmp/rubi_off when SteamVR starts. Log: ~/.local/share/RuBi/logs/rubi.log (sizes and timings only; no
// picture, account or address).
// SPDX-License-Identifier: MIT
#include <openvr_driver.h>
#include <vulkan/vulkan.h>
#include <vk_video/vulkan_video_codec_h265std_encode.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../driver/reset_loop.h"
#include "pack_spv.h"

#ifndef RUBI_VERSION
#define RUBI_VERSION "dev"
#endif
#define H(x) ((unsigned long long)(uintptr_t)(x))

// ------------------------------------------------------------------------------------------------------------- log
static int g_log = -1;
static size_t g_log_size;
static vr::IVRDriverLog *g_vrlog;
static double now_ms() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

__attribute__((format(printf, 1, 2))) static void rubi_log(const char *f, ...)
{
	char b[1024];
	timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
	tm m; localtime_r(&ts.tv_sec, &m);
	int n = (int)strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", &m);
	n += snprintf(b + n, sizeof b - n, ".%03d [RuBi] ", (int)(ts.tv_nsec / 1000000));
	va_list a; va_start(a, f);
	int k = vsnprintf(b + n, sizeof b - n - 1, f, a);
	va_end(a);
	n = std::min<int>(n + std::max(k, 0), sizeof b - 2);
	b[n++] = '\n';
	if (g_log >= 0 && g_log_size < (4u << 20)) { g_log_size += n; ssize_t r = write(g_log, b, n); (void)r; }
}

static std::string data_dir()
{
	const char *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
	std::string p;
	if (x && *x == '/') p = x;
	else if (h && *h == '/') {
		p = h;
		for (const char *s : {"/.local", "/share"}) { p += s; mkdir(p.c_str(), 0755); }
	} else return "";
	p += "/RuBi";
	mkdir(p.c_str(), 0755);
	return p;
}
static void open_log()
{
	const std::string d = data_dir();
	if (d.empty()) return;
	const std::string l = d + "/logs", f = l + "/rubi.log";
	mkdir(l.c_str(), 0755);
	for (int i = 4; i > 1; i--) rename((l + "/rubi.previous" + (i > 2 ? std::to_string(i - 1) : "") + ".log").c_str(), (l + "/rubi.previous" + std::to_string(i) + ".log").c_str());
	rename(f.c_str(), (l + "/rubi.previous.log").c_str());
	g_log = open(f.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0644);
}

// settings.txt. mode is read when a stream starts, everything else once a second.
struct Settings {
	bool on = true;             // mode: only one layout exists here so far, so every mode but off means 4:4:4 Foveated
	bool cbr = true;            // rate_control=cbr|vbr
	bool steady = true;         // rate_updates=steady|every: see Rate
	double cap = 2.5;           // picture_cap: the largest single picture, times the average one (0 = off)
	double multiplier = 1.0;    // Steam Link's bitrate times this, 0.5 to 2.0
	int quality = 0;            // quality=speed|balanced|quality|high: the encoder's own levels
	bool operator!=(const Settings &o) const { return cbr != o.cbr || steady != o.steady || cap != o.cap || multiplier != o.multiplier || quality != o.quality; }
};
static const char *const k_quality[4] = {"speed", "balanced", "quality", "high"};
static Settings g_opt;              // guarded by g_mx once Steam Link streams
static Settings read_settings()
{
	Settings r;
	const std::string d = data_dir();
	FILE *f = d.empty() ? nullptr : fopen((d + "/settings.txt").c_str(), "re");
	if (!f) return r;
	char l[256], v[32];
	double x;
	while (fgets(l, sizeof l, f)) {
		if (sscanf(l, " mode = %31[A-Za-z0-9]", v) == 1) r.on = strcasecmp(v, "off") != 0;
		else if (sscanf(l, " rate_control = %31[A-Za-z]", v) == 1) r.cbr = strcasecmp(v, "vbr") != 0;
		else if (sscanf(l, " rate_updates = %31[A-Za-z]", v) == 1) r.steady = strcasecmp(v, "every") != 0;
		else if (sscanf(l, " picture_cap = %lf", &x) == 1) r.cap = x > 0 ? std::max(1.5, std::min(20.0, x)) : 0;
		else if (sscanf(l, " multiplier = %lf", &x) == 1) r.multiplier = x > 0 ? std::max(0.5, std::min(2.0, x)) : 1;
		else if (sscanf(l, " quality = %31[A-Za-z]", v) == 1) for (int i = 0; i < 4; i++) if (!strcasecmp(v, k_quality[i])) r.quality = i;
	}
	fclose(f);
	return r;
}
static void log_settings(const Settings &s)
{
	char cap[32] = "off";
	if (s.cap > 0) snprintf(cap, sizeof cap, "%.1fx the average", s.cap);
	rubi_log("settings: rate_control=%s, rate_updates=%s, picture_cap=%s, quality=%s, multiplier=%.2f", s.cbr ? "cbr" : "vbr", s.steady ? "steady" : "every", cap, k_quality[s.quality], s.multiplier);
}

// ------------------------------------------------------------------------------------------------------------ state
static const VkFormat k_p010 = VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16;
static const uint64_t k_frame_pixels = 1536ull * 6144ull;   // Steam Link sets the Frame's decoder up for this much
static uint32_t column(uint32_t w) { return (w / 2 + 63) & ~63u; }

struct Img { uint32_t w = 0, h = 0, full = 0; VkFormat fmt = VK_FORMAT_UNDEFINED; VkImageUsageFlags usage = 0; bool packed = false; int ts = -1; };   // w: as Steam Link asked; full: real width
struct View { VkImage img = VK_NULL_HANDLE; VkFormat fmt = VK_FORMAT_UNDEFINED; };
struct Set { VkImageView in = VK_NULL_HANDLE, luma = VK_NULL_HANDLE, chroma = VK_NULL_HANDLE; };   // bindings 4, 12, 13 of Steam Link's encode shaders
struct Par { uint32_t w = 0, h = 0, e = 0, ctb = 64; VkVideoSessionParametersKHR alt[4] = {}; };   // session parameters that describe a packed stream; alt: the same for quality levels 1 to 3
struct Cmd {
	VkPipeline pipe = VK_NULL_HANDLE; VkPipelineLayout lay = VK_NULL_HANDLE; VkDescriptorSet set = VK_NULL_HANDLE;   // last bound
	Par par; int query = -1, quality = 0;                      // video
	std::vector<int> encodes;                                  // query slots this command buffer encodes into
	int ts = -1;                                               // its pair of timestamps (see g_clk)
};
struct Buf { VkDeviceMemory mem = VK_NULL_HANDLE; VkDeviceSize off = 0; };
struct Shot { bool live = false; int mode = 0; uint8_t *at = nullptr; uint32_t w = 0, h = 0, e = 0; double submit = 0; bool counted = false; int ts = -1; };   // one encoded picture, by query slot

static std::mutex g_mx;                                        // guards everything below
static VkDevice g_dev;                                         // the device Steam Link encodes on
static std::map<VkImage, Img> g_img;
static std::map<VkImageView, View> g_view;
static std::map<VkDescriptorSet, Set> g_set;
static std::map<VkCommandBuffer, Cmd> g_cmd;
static std::map<VkBuffer, Buf> g_buf;
static std::map<VkDeviceMemory, uint8_t *> g_map;
static std::map<VkVideoSessionParametersKHR, Par> g_par;
static std::map<int, Shot> g_shot;
static VkQueryPool g_vpool;
static VkVideoEncodeFeedbackFlagsKHR g_feedback;
static VkExtent2D g_session{};                                 // the encoder session's largest picture
static VkDeviceSize g_align = 256;                             // where a picture may start in the bitstream buffer
static bool g_wanted = true;                                   // full colour, as of the last stream start
static bool g_pack = true;                                     // the running stream is (or, before the first one, will be) packed
static std::vector<uint32_t> g_refused;                        // widths the encoder didn't take
static std::vector<uint32_t> g_cant;                           // widths the headset couldn't show; forgotten when it reconnects
static double g_last_submit;                                   // last picture
static ResetLoop g_loop;                                       // can the headset show this size?
struct Rate;
static double g_fps;                                           // Steam Link's frame rate, smoothed
static std::shared_ptr<Rate> g_rate;                           // the rate control the encoder has
static int g_quality;                                          // the encoder's quality level now
static int g_levels = 1;                                       // how many it has
static struct { int n, packed, plain, idr, starts, split, large, rates; double bytes, big, filler, ms, ms_max, t, wait, draw, enc; } g_s;
// Where the encode time goes: timestamps around the drawing of each picture, before it goes to the encoder. The GPU's clock is
// read together with ours (VK_KHR_calibrated_timestamps, added to Steam Link's device); without that there is no split.
// The wait before the drawing is the game still rendering that same picture: Steam Link hands its work over early.
static VkInstance g_inst;
static std::set<VkCommandBuffer> g_ours;                       // command buffers of Steam Link's encode device
static struct { bool tried; VkQueryPool pool; double period, sub[16], off, off_t; int next; PFN_vkGetCalibratedTimestampsKHR both; } g_clk;
static struct {                                                // our one compute pass
	bool tried = false, ok = false;
	VkDescriptorSetLayout dsl = VK_NULL_HANDLE; VkPipelineLayout lay = VK_NULL_HANDLE; VkPipeline pipe = VK_NULL_HANDLE; VkDescriptorPool pool = VK_NULL_HANDLE;
	std::map<VkImage, VkDescriptorSet> sets;                   // one per encode picture: it's free again when Steam Link records for it
} g_pass;

static bool has(const std::vector<uint32_t> &v, uint32_t w) { return std::find(v.begin(), v.end(), w) != v.end(); }
static bool refused(uint32_t w) { return has(g_refused, w) || has(g_cant, w); }

// ---------------------------------------------------------------------------------------------- the functions we stand in for
#define FUNCS(X) \
	X(vkGetInstanceProcAddr) X(vkGetDeviceProcAddr) X(vkCreateDevice) X(vkDestroyDevice) X(vkGetPhysicalDeviceVideoCapabilitiesKHR) \
	X(vkCreateImage) X(vkDestroyImage) X(vkCreateImageView) X(vkDestroyImageView) X(vkBindBufferMemory) X(vkDestroyBuffer) X(vkMapMemory) X(vkUnmapMemory) X(vkFreeMemory) \
	X(vkCreateQueryPool) X(vkGetQueryPoolResults) X(vkUpdateDescriptorSets) X(vkBeginCommandBuffer) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) \
	X(vkAllocateCommandBuffers) X(vkCmdPipelineBarrier2) X(vkCmdBeginQuery) X(vkQueueSubmit) X(vkCmdBeginVideoCodingKHR) X(vkCmdControlVideoCodingKHR) X(vkCmdEncodeVideoKHR) \
	X(vkCreateVideoSessionKHR) X(vkCreateVideoSessionParametersKHR) X(vkDestroyVideoSessionParametersKHR)
#define X(n) static PFN_##n r_##n;
FUNCS(X)
#undef X
static PFN_vkVoidFunction wrap(const char *name, PFN_vkVoidFunction real);
template <class T> static T dev_fn(const char *n) { return (T)r_vkGetDeviceProcAddr(g_dev, n); }
#define DEV(n) auto n = dev_fn<PFN_##n>(#n)

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL w_vkGetInstanceProcAddr(VkInstance i, const char *n) { if (i) g_inst = i; return wrap(n, r_vkGetInstanceProcAddr(i, n)); }
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL w_vkGetDeviceProcAddr(VkDevice d, const char *n) { return wrap(n, r_vkGetDeviceProcAddr(d, n)); }

// ------------------------------------------------------------------------------------------------------------ device
static void pass_destroy()   // caller holds g_mx
{
	if (g_dev && g_pass.tried) {
		DEV(vkDestroyPipeline); DEV(vkDestroyPipelineLayout); DEV(vkDestroyDescriptorSetLayout); DEV(vkDestroyDescriptorPool);
		if (g_pass.pipe) vkDestroyPipeline(g_dev, g_pass.pipe, nullptr);
		if (g_pass.lay) vkDestroyPipelineLayout(g_dev, g_pass.lay, nullptr);
		if (g_pass.pool) vkDestroyDescriptorPool(g_dev, g_pass.pool, nullptr);
		if (g_pass.dsl) vkDestroyDescriptorSetLayout(g_dev, g_pass.dsl, nullptr);
	}
	g_pass = {};
}
static bool pass_create()   // caller holds g_mx
{
	if (g_pass.tried) return g_pass.ok;
	g_pass.tried = true;
	const double t0 = now_ms();
	DEV(vkCreateDescriptorSetLayout); DEV(vkCreatePipelineLayout); DEV(vkCreateShaderModule); DEV(vkDestroyShaderModule); DEV(vkCreateComputePipelines); DEV(vkCreateDescriptorPool);
	if (!vkCreateDescriptorSetLayout || !vkCreatePipelineLayout || !vkCreateShaderModule || !vkDestroyShaderModule || !vkCreateComputePipelines || !vkCreateDescriptorPool) return false;
	VkDescriptorSetLayoutBinding b[3] = {};
	for (uint32_t i = 0; i < 3; i++) b[i] = {i, i ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
	VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 3, b};
	VkPushConstantRange pc{VK_SHADER_STAGE_COMPUTE_BIT, 0, 8};
	VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeof rubi_pack_spv, rubi_pack_spv};
	VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 64}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 128}};
	VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT, 64, 2, ps};
	VkShaderModule mod = VK_NULL_HANDLE;
	VkResult r = vkCreateDescriptorSetLayout(g_dev, &dl, nullptr, &g_pass.dsl);
	if (r == VK_SUCCESS) {
		VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &g_pass.dsl, 1, &pc};
		r = vkCreatePipelineLayout(g_dev, &pl, nullptr, &g_pass.lay);
	}
	if (r == VK_SUCCESS) r = vkCreateShaderModule(g_dev, &sm, nullptr, &mod);
	if (r == VK_SUCCESS) {
		VkComputePipelineCreateInfo cp{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, nullptr, 0, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, mod, "main", nullptr}, g_pass.lay, VK_NULL_HANDLE, 0};
		r = vkCreateComputePipelines(g_dev, VK_NULL_HANDLE, 1, &cp, nullptr, &g_pass.pipe);
	}
	if (r == VK_SUCCESS) r = vkCreateDescriptorPool(g_dev, &dp, nullptr, &g_pass.pool);
	if (mod) vkDestroyShaderModule(g_dev, mod, nullptr);
	g_pass.ok = r == VK_SUCCESS;
	rubi_log("full colour pass %s in %.1f ms", g_pass.ok ? "ready" : "could not be set up", now_ms() - t0);
	if (!g_pass.ok) rubi_log("  error %d: Steam Link's own picture", r);
	return g_pass.ok;
}

static VKAPI_ATTR VkResult VKAPI_CALL w_vkCreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *a, VkDevice *o)
{
	bool enc = false;
	const char *cal = nullptr;
	for (uint32_t i = 0; i < ci->enabledExtensionCount; i++) enc |= !strcmp(ci->ppEnabledExtensionNames[i], VK_KHR_VIDEO_ENCODE_H265_EXTENSION_NAME);
	if (auto f = enc ? (PFN_vkEnumerateDeviceExtensionProperties)r_vkGetInstanceProcAddr(g_inst, "vkEnumerateDeviceExtensionProperties") : nullptr) {
		uint32_t n = 0;
		std::vector<VkExtensionProperties> e;
		if (f(pd, nullptr, &n, nullptr) == VK_SUCCESS) { e.resize(n); if (f(pd, nullptr, &n, e.data()) < 0) n = 0; }
		for (uint32_t i = 0; i < n && !cal; i++) for (const char *x : {"VK_KHR_calibrated_timestamps", "VK_EXT_calibrated_timestamps"}) if (!strcmp(e[i].extensionName, x)) cal = x;
		for (uint32_t i = 0; cal && i < ci->enabledExtensionCount; i++) if (!strcmp(ci->ppEnabledExtensionNames[i], cal)) { cal = nullptr; break; }
	}
	VkResult r = VK_ERROR_EXTENSION_NOT_PRESENT;
	if (cal) {
		std::vector<const char *> e(ci->ppEnabledExtensionNames, ci->ppEnabledExtensionNames + ci->enabledExtensionCount);
		e.push_back(cal);
		VkDeviceCreateInfo c = *ci; c.enabledExtensionCount = (uint32_t)e.size(); c.ppEnabledExtensionNames = e.data();
		r = r_vkCreateDevice(pd, &c, a, o);
	}
	if (r != VK_SUCCESS) { cal = nullptr; r = r_vkCreateDevice(pd, ci, a, o); }
	if (r != VK_SUCCESS || !enc) return r;
	std::lock_guard<std::mutex> l(g_mx);
	if (!g_dev) {
		g_dev = *o;
		VkPhysicalDeviceProperties p{};
		if (auto f = (PFN_vkGetPhysicalDeviceProperties)r_vkGetInstanceProcAddr(g_inst, "vkGetPhysicalDeviceProperties")) f(pd, &p);
		g_clk = {};
		if (cal) g_clk.both = dev_fn<PFN_vkGetCalibratedTimestampsKHR>(strstr(cal, "KHR") ? "vkGetCalibratedTimestampsKHR" : "vkGetCalibratedTimestampsEXT");
		g_clk.period = p.limits.timestampComputeAndGraphics && g_clk.both ? p.limits.timestampPeriod * 1e-6 : 0;
		rubi_log("Steam Link's encoder device is ready: %s", p.deviceName);
	}
	else rubi_log("a second encoder device: left alone");
	return r;
}
static VKAPI_ATTR void VKAPI_CALL w_vkDestroyDevice(VkDevice d, const VkAllocationCallbacks *a)
{
	{
		std::lock_guard<std::mutex> l(g_mx);
		if (d && d == g_dev) {
			DEV(vkDeviceWaitIdle);
			if ((g_pass.tried || g_clk.pool) && vkDeviceWaitIdle) vkDeviceWaitIdle(d);
			pass_destroy();
			DEV(vkDestroyQueryPool);
			if (g_clk.pool) vkDestroyQueryPool(g_dev, g_clk.pool, nullptr);
			g_clk = {}; g_ours.clear();
			g_img.clear(); g_view.clear(); g_set.clear(); g_cmd.clear(); g_buf.clear(); g_map.clear(); g_par.clear(); g_shot.clear();
			g_vpool = VK_NULL_HANDLE; g_session = {}; g_pack = true; g_dev = VK_NULL_HANDLE; g_rate = nullptr; g_quality = 0; g_fps = 0;
			rubi_log("Steam Link closed its encoder device");
		}
	}
	r_vkDestroyDevice(d, a);
}
static VKAPI_ATTR VkResult VKAPI_CALL w_vkGetPhysicalDeviceVideoCapabilitiesKHR(VkPhysicalDevice p, const VkVideoProfileInfoKHR *i, VkVideoCapabilitiesKHR *c)
{
	const VkResult r = r_vkGetPhysicalDeviceVideoCapabilitiesKHR(p, i, c);
	if (r == VK_SUCCESS && i->videoCodecOperation == VK_VIDEO_CODEC_OPERATION_ENCODE_H265_BIT_KHR) {
		std::lock_guard<std::mutex> l(g_mx);
		g_align = std::max<VkDeviceSize>(256, c->minBitstreamBufferOffsetAlignment);
		VkVideoEncodeH265CapabilitiesKHR hc{VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_CAPABILITIES_KHR};
		VkVideoEncodeCapabilitiesKHR ec{VK_STRUCTURE_TYPE_VIDEO_ENCODE_CAPABILITIES_KHR, &hc};
		VkVideoCapabilitiesKHR mine{VK_STRUCTURE_TYPE_VIDEO_CAPABILITIES_KHR, &ec};
		if (r_vkGetPhysicalDeviceVideoCapabilitiesKHR(p, i, &mine) == VK_SUCCESS) g_levels = (int)std::max(1u, ec.maxQualityLevels);
		static VkExtent2D told;
		if (told.width != c->maxCodedExtent.width || told.height != c->maxCodedExtent.height) {
			told = c->maxCodedExtent;
			rubi_log("HEVC encoder: up to %ux%u, %d quality levels, pictures start every %llu bytes", c->maxCodedExtent.width, c->maxCodedExtent.height, g_levels, (unsigned long long)c->minBitstreamBufferOffsetAlignment);
		}
	}
	return r;
}

// ------------------------------------------------------------------------------------------------------- rate control
// Above 1.0x a stream restart (a lost picture) takes half of the extra bitrate away for a moment, at most twice a second. As on Windows.
static struct { double eff = 1, last = 0, until = 0, braked = 0; } g_mul;
static double mul_now(double now)   // caller holds g_mx
{
	const double m = g_opt.multiplier, dt = g_mul.last ? std::min(1000.0, now - g_mul.last) : 0;
	g_mul.last = now;
	if (m <= 1 || g_mul.eff > m) g_mul.eff = m;
	else if (now >= g_mul.until && g_mul.eff < m) g_mul.eff = std::min(m, std::max(1.0, g_mul.eff) + (m - 1) * dt / 300);
	return g_mul.eff;
}
static void mul_brake()
{
	const double now = now_ms();
	if (g_opt.multiplier <= 1 || g_mul.eff <= 1 || now - g_mul.braked < 500) return;
	g_mul.braked = now; g_mul.until = now + 100;
	g_mul.eff = 1 + (g_mul.eff - 1) / 2;
}
// Steam Link sends its bitrate with every picture, together with the frame rate it measures at that moment (70 to 300 a second
// at 120 Hz), and AMD's driver starts the encoder's whole rate control over each time. So the encoder never knows what it has just
// spent, and single pictures get very large (up to 1.8 MB against 0.2 MB on average, 45 ms for the headset). Here the settings only
// go on when they really change, with a smoothed frame rate. Two more measures against large pictures:
//  - constant bitrate at the same average: with variable bitrate AMD's encoder keeps to no limit for a single picture. What it fills
//    calm pictures up with is taken off again (see strip).
//  - a limit for a single picture.
struct Rate {
	VkVideoEncodeRateControlInfoKHR rc; VkVideoEncodeH265RateControlInfoKHR h;
	std::vector<VkVideoEncodeRateControlLayerInfoKHR> l; std::vector<VkVideoEncodeH265RateControlLayerInfoKHR> hl;
	double fps = 0, sent = 0; Settings set;
	Rate(const Rate &) = delete; Rate() = default;
	bool copy(const void *next)     // only what Steam Link is known to send
	{
		const auto *in = (const VkVideoEncodeRateControlInfoKHR *)next;
		if (!in || in->sType != VK_STRUCTURE_TYPE_VIDEO_ENCODE_RATE_CONTROL_INFO_KHR || in->layerCount != 1) return false;
		const auto *x = (const VkVideoEncodeH265RateControlInfoKHR *)in->pNext;
		if (x && (x->sType != VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_RATE_CONTROL_INFO_KHR || x->pNext)) return false;
		rc = *in; l.assign(in->pLayers, in->pLayers + in->layerCount); hl.resize(l.size());
		if (x) { h = *x; rc.pNext = &h; }
		for (size_t i = 0; i < l.size(); i++) {
			const auto *y = (const VkVideoEncodeH265RateControlLayerInfoKHR *)l[i].pNext;
			if (!y) continue;
			if (y->sType != VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_RATE_CONTROL_LAYER_INFO_KHR || y->pNext) return false;
			hl[i] = *y; l[i].pNext = &hl[i];
		}
		rc.pLayers = l.data();
		fps = l[0].frameRateDenominator ? (double)l[0].frameRateNumerator / l[0].frameRateDenominator : 0;
		return true;
	}
	void apply(bool packed, double m, double smooth)
	{
		const bool vary = rc.rateControlMode & (VK_VIDEO_ENCODE_RATE_CONTROL_MODE_CBR_BIT_KHR | VK_VIDEO_ENCODE_RATE_CONTROL_MODE_VBR_BIT_KHR);
		if (!vary) return;
		for (auto &x : l) {
			x.averageBitrate = std::min<uint64_t>(1000000000, (uint64_t)(x.averageBitrate * m)); x.maxBitrate = std::min<uint64_t>(1000000000, (uint64_t)(x.maxBitrate * m));
		}
		if (!packed) return;        // mode=off and fallbacks: Steam Link's own, but for the multiplier
		if (set.cbr && rc.rateControlMode == VK_VIDEO_ENCODE_RATE_CONTROL_MODE_VBR_BIT_KHR) {
			rc.rateControlMode = VK_VIDEO_ENCODE_RATE_CONTROL_MODE_CBR_BIT_KHR;
			for (auto &x : l) x.maxBitrate = x.averageBitrate;
		}
		if (set.steady && smooth > 0) {
			fps = smooth;
			for (auto &x : l) { x.frameRateNumerator = (uint32_t)(smooth * 1000 + 0.5); x.frameRateDenominator = 1000; }
			if (rc.virtualBufferSizeInMs) rc.virtualBufferSizeInMs = (uint32_t)ceil(1000 / smooth);       // one picture, as Steam Link has it
			rc.initialVirtualBufferSizeInMs = std::min(rc.initialVirtualBufferSizeInMs, rc.virtualBufferSizeInMs);
		}
		if (set.cap > 0 && fps > 0) for (size_t i = 0; i < l.size(); i++) {
			if (!l[i].pNext || hl[i].useMaxFrameSize) continue;
			// In bits, although Vulkan says bytes: Mesa (26.3) hands the number on as it is, and AMD's encoder counts this limit in
			// bits. Should either change, the limit is just 8 times looser; the other way round it would ruin the picture.
			const uint32_t bits = (uint32_t)std::min(1e9, l[i].averageBitrate / fps * set.cap);
			hl[i].useMaxFrameSize = VK_TRUE;
			hl[i].maxFrameSize = {bits / 2 * 3, bits, bits};
		}
	}
	// whether the encoder has to hear about this, when `now_` is what it has
	bool news(const Rate &now_, double t) const
	{
		if (!set.steady || set != now_.set || rc.rateControlMode != now_.rc.rateControlMode || l.size() != now_.l.size()) return true;
		const double a = (double)l[0].averageBitrate / (double)std::max<uint64_t>(1, now_.l[0].averageBitrate), f = fps / std::max(1.0, now_.fps);
		if (fabs(a - 1) > 0.05 || fabs(f - 1) > 0.1) return true;
		return t - now_.sent > 1000 && (fabs(a - 1) > 0.005 || fabs(f - 1) > 0.03);
	}
};
static void smooth_fps(double f)           // caller holds g_mx
{
	if (!(f >= 20 && f <= 400)) return;
	// its numbers swing both ways around the real rate: average the time per picture, not the rate
	static int n;
	if (!g_fps) n = 0;
	const double k = std::max(0.03, 1.0 / ++n), per = g_fps ? 1000 / g_fps + (1000 / std::max(g_fps / 2, std::min(g_fps * 2, f)) - 1000 / g_fps) * k : 1000 / f;
	g_fps = 1000 / per;
}

// ------------------------------------------------------------------------------------------- pictures, views, buffers
static VKAPI_ATTR VkResult VKAPI_CALL w_vkCreateImage(VkDevice d, const VkImageCreateInfo *c, const VkAllocationCallbacks *a, VkImage *o)
{
	VkImageCreateInfo q = *c;
	bool wide = false;
	const VkImageUsageFlags src = VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR | VK_IMAGE_USAGE_STORAGE_BIT;
	const uint32_t w = c->extent.width, h = c->extent.height;
	if (d == g_dev && c->format == k_p010 && (c->usage & src) == src) {
		std::lock_guard<std::mutex> l(g_mx);
		const uint32_t full = w + column(w);
		const char *why = nullptr;
		g_wanted = read_settings().on;
		if (!g_wanted) why = "full colour is off";
		else if (h != 4 * w || w < 256 || (w & 63)) why = "not four square views in whole blocks";
		else if (full > g_session.width || h > g_session.height) why = "wider than the encoder is set up for";
		else if ((uint64_t)full * h > k_frame_pixels) why = "too big for the headset's decoder";
		else if (refused(w)) why = "didn't work before";
		else if (!pass_create()) why = "no full colour pass";
		static uint32_t told_w; static const char *told;
		if (told_w != w || told != why) {
			told_w = w; told = why;
			if (why) rubi_log("stream size %ux%u: Steam Link's own picture (%s)", w, h, why);
			else rubi_log("stream size %ux%u: pictures made %u wide for full colour", w, h, full);
		}
		if (!why) { q.extent.width = full; wide = true; }
	}
	VkResult r = r_vkCreateImage(d, &q, a, o);
	if (r != VK_SUCCESS && wide) {
		rubi_log("a %ux%u picture was refused (%d): Steam Link's own size", q.extent.width, h, r);
		wide = false;
		r = r_vkCreateImage(d, c, a, o);
	}
	if (r == VK_SUCCESS && d == g_dev && (c->format == k_p010 || c->format == VK_FORMAT_R16G16B16A16_SFLOAT)) {
		std::lock_guard<std::mutex> l(g_mx);
		Img i; i.w = w; i.h = h; i.full = wide ? q.extent.width : w; i.fmt = c->format; i.usage = c->usage;
		g_img[*o] = i;
	}
	return r;
}
static VKAPI_ATTR void VKAPI_CALL w_vkDestroyImage(VkDevice d, VkImage i, const VkAllocationCallbacks *a)
{
	if (i && d == g_dev) {
		std::lock_guard<std::mutex> l(g_mx);
		g_img.erase(i);
		auto s = g_pass.sets.find(i);
		if (s != g_pass.sets.end()) {
			DEV(vkFreeDescriptorSets);
			if (vkFreeDescriptorSets) vkFreeDescriptorSets(d, g_pass.pool, 1, &s->second);
			g_pass.sets.erase(s);
		}
	}
	r_vkDestroyImage(d, i, a);
}
static VKAPI_ATTR VkResult VKAPI_CALL w_vkCreateImageView(VkDevice d, const VkImageViewCreateInfo *c, const VkAllocationCallbacks *a, VkImageView *o)
{
	const VkResult r = r_vkCreateImageView(d, c, a, o);
	if (r == VK_SUCCESS && d == g_dev) {
		std::lock_guard<std::mutex> l(g_mx);
		if (g_img.count(c->image)) g_view[*o] = {c->image, c->format}; else g_view.erase(*o);
	}
	return r;
}
static VKAPI_ATTR void VKAPI_CALL w_vkDestroyImageView(VkDevice d, VkImageView v, const VkAllocationCallbacks *a)
{
	if (v && d == g_dev) { std::lock_guard<std::mutex> l(g_mx); g_view.erase(v); }
	r_vkDestroyImageView(d, v, a);
}
static VKAPI_ATTR VkResult VKAPI_CALL w_vkBindBufferMemory(VkDevice d, VkBuffer b, VkDeviceMemory m, VkDeviceSize o)
{
	const VkResult r = r_vkBindBufferMemory(d, b, m, o);
	if (r == VK_SUCCESS && d == g_dev) { std::lock_guard<std::mutex> l(g_mx); g_buf[b] = {m, o}; }
	return r;
}
static VKAPI_ATTR void VKAPI_CALL w_vkDestroyBuffer(VkDevice d, VkBuffer b, const VkAllocationCallbacks *a)
{
	if (b && d == g_dev) { std::lock_guard<std::mutex> l(g_mx); g_buf.erase(b); }
	r_vkDestroyBuffer(d, b, a);
}
static VKAPI_ATTR VkResult VKAPI_CALL w_vkMapMemory(VkDevice d, VkDeviceMemory m, VkDeviceSize o, VkDeviceSize s, VkMemoryMapFlags f, void **p)
{
	const VkResult r = r_vkMapMemory(d, m, o, s, f, p);
	if (r == VK_SUCCESS && d == g_dev) { std::lock_guard<std::mutex> l(g_mx); g_map[m] = (uint8_t *)*p - o; }
	return r;
}
static void unmapped(VkDevice d, VkDeviceMemory m)   // pictures in it can't get a marker any more
{
	if (!m || d != g_dev) return;
	std::lock_guard<std::mutex> l(g_mx);
	if (g_map.erase(m)) for (auto &s : g_shot) s.second.at = nullptr;
}
static VKAPI_ATTR void VKAPI_CALL w_vkUnmapMemory(VkDevice d, VkDeviceMemory m) { unmapped(d, m); r_vkUnmapMemory(d, m); }
static VKAPI_ATTR void VKAPI_CALL w_vkFreeMemory(VkDevice d, VkDeviceMemory m, const VkAllocationCallbacks *a) { unmapped(d, m); r_vkFreeMemory(d, m, a); }

// ------------------------------------------------------------------------------------- Steam Link's compute work, and ours
static VKAPI_ATTR void VKAPI_CALL w_vkUpdateDescriptorSets(VkDevice d, uint32_t n, const VkWriteDescriptorSet *w, uint32_t cn, const VkCopyDescriptorSet *c)
{
	if (d == g_dev) {
		std::lock_guard<std::mutex> l(g_mx);
		for (uint32_t i = 0; i < n; i++) {
			if (!w[i].pImageInfo || !w[i].descriptorCount || w[i].dstArrayElement) continue;
			if (w[i].descriptorType != VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE && w[i].descriptorType != VK_DESCRIPTOR_TYPE_STORAGE_IMAGE) continue;
			for (uint32_t k = 0; k < w[i].descriptorCount; k++) {
				const uint32_t b = w[i].dstBinding + k;   // in case several bindings are written at once
				if (b == 4) g_set[w[i].dstSet].in = w[i].pImageInfo[k].imageView;
				if (b == 12) g_set[w[i].dstSet].luma = w[i].pImageInfo[k].imageView;
				if (b == 13) g_set[w[i].dstSet].chroma = w[i].pImageInfo[k].imageView;
			}
		}
	}
	r_vkUpdateDescriptorSets(d, n, w, cn, c);
}
static VKAPI_ATTR VkResult VKAPI_CALL w_vkBeginCommandBuffer(VkCommandBuffer c, const VkCommandBufferBeginInfo *i)
{
	{ std::lock_guard<std::mutex> l(g_mx); g_cmd[c] = {}; }
	return r_vkBeginCommandBuffer(c, i);
}
static VKAPI_ATTR VkResult VKAPI_CALL w_vkAllocateCommandBuffers(VkDevice d, const VkCommandBufferAllocateInfo *i, VkCommandBuffer *o)
{
	const VkResult r = r_vkAllocateCommandBuffers(d, i, o);
	std::lock_guard<std::mutex> l(g_mx);
	if (r == VK_SUCCESS) for (uint32_t k = 0; k < i->commandBufferCount; k++) { if (d == g_dev) g_ours.insert(o[k]); else g_ours.erase(o[k]); }
	return r;
}
// Timestamps before the first and after the last step of a picture's drawing. Callers hold g_mx.
static void clock_start(VkCommandBuffer c)
{
	Cmd &m = g_cmd[c];
	if (m.ts >= 0 || !g_dev || !g_clk.period || !g_ours.count(c)) return;
	DEV(vkCreateQueryPool); DEV(vkCmdResetQueryPool); DEV(vkCmdWriteTimestamp);
	if (!g_clk.tried) {
		g_clk.tried = true;
		VkQueryPoolCreateInfo q{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, nullptr, 0, VK_QUERY_TYPE_TIMESTAMP, 32};
		if (!vkCreateQueryPool || !vkCmdResetQueryPool || !vkCmdWriteTimestamp || r_vkCreateQueryPool(g_dev, &q, nullptr, &g_clk.pool) != VK_SUCCESS) g_clk.pool = VK_NULL_HANDLE;
	}
	if (!g_clk.pool) return;
	m.ts = g_clk.next++ % 16;
	g_clk.sub[m.ts] = 0;
	vkCmdResetQueryPool(c, g_clk.pool, 2 * m.ts, 2);
	vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_clk.pool, 2 * m.ts);
}
static int clock_end(VkCommandBuffer c)
{
	const int t = g_cmd[c].ts;
	DEV(vkCmdWriteTimestamp);
	if (t >= 0) vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, g_clk.pool, 2 * t + 1);
	return t;
}
static void clock_read(int t, double now)      // once the picture is done
{
	uint64_t g[2];
	if (t < 0 || !g_clk.pool || !g_clk.sub[t] || r_vkGetQueryPoolResults(g_dev, g_clk.pool, 2 * t, 2, sizeof g, g, 8, VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) return;
	const double a = g[0] * g_clk.period, b = g[1] * g_clk.period, sub = g_clk.sub[t];
	if (b < a) return;
	if (!g_clk.off_t || now - g_clk.off_t > 1000) {
		const VkCalibratedTimestampInfoKHR i[2] = {{VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR, nullptr, VK_TIME_DOMAIN_DEVICE_KHR}, {VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR, nullptr, VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR}};
		uint64_t t2[2], dev;
		if (!g_clk.both || g_clk.both(g_dev, 2, i, t2, &dev) != VK_SUCCESS) { g_clk.both = nullptr; return; }
		g_clk.off = t2[1] * 1e-6 - t2[0] * g_clk.period; g_clk.off_t = now;
	}
	const double off = g_clk.off;
	g_s.split++; g_s.wait += a + off - sub; g_s.draw += b - a; g_s.enc += now - (b + off);
}
static VKAPI_ATTR void VKAPI_CALL w_vkCmdBindPipeline(VkCommandBuffer c, VkPipelineBindPoint b, VkPipeline p)
{
	if (b == VK_PIPELINE_BIND_POINT_COMPUTE) { std::lock_guard<std::mutex> l(g_mx); g_cmd[c].pipe = p; clock_start(c); }
	r_vkCmdBindPipeline(c, b, p);
}
static VKAPI_ATTR void VKAPI_CALL w_vkCmdBindDescriptorSets(VkCommandBuffer c, VkPipelineBindPoint b, VkPipelineLayout y, uint32_t f, uint32_t n, const VkDescriptorSet *s, uint32_t dn, const uint32_t *dy)
{
	if (b == VK_PIPELINE_BIND_POINT_COMPUTE && f == 0 && n) { std::lock_guard<std::mutex> l(g_mx); Cmd &m = g_cmd[c]; m.set = s[0]; m.lay = y; clock_start(c); }
	r_vkCmdBindDescriptorSets(c, b, y, f, n, s, dn, dy);
}

static VkImage image_of(VkImageView v, VkFormat f)
{
	auto i = g_view.find(v);
	return i != g_view.end() && i->second.fmt == f ? i->second.img : VK_NULL_HANDLE;
}
// Adds the insets' colour to the picture Steam Link has just finished (image i, command buffer c). Caller holds g_mx.
static const char *pack(VkCommandBuffer c, VkImage i, Img &im)
{
	const Cmd &m = g_cmd[c];
	auto s = g_set.find(m.set);
	if (s == g_set.end()) return "no shader inputs seen";
	// the last thing bound must be Steam Link's RGB -> YUV step from its atlas into this very picture
	if (image_of(s->second.luma, VK_FORMAT_R16_UNORM) != i || image_of(s->second.chroma, VK_FORMAT_R16G16_UNORM) != i) return "the last step wrote another picture";
	auto a = g_img.find(image_of(s->second.in, VK_FORMAT_R16G16B16A16_SFLOAT));
	if (a == g_img.end()) return "the RGB picture wasn't found";
	if (a->second.w != im.w || a->second.h != im.h) return "the RGB picture has another size";
	DEV(vkAllocateDescriptorSets); DEV(vkCmdDispatch); DEV(vkCmdPushConstants);
	if (!g_pass.ok || !vkAllocateDescriptorSets || !vkCmdDispatch || !vkCmdPushConstants) return "no full colour pass";
	VkDescriptorSet &set = g_pass.sets[i];
	if (!set) {
		VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, g_pass.pool, 1, &g_pass.dsl};
		if (vkAllocateDescriptorSets(g_dev, &da, &set) != VK_SUCCESS) { g_pass.sets.erase(i); return "no descriptor set"; }
	}
	const VkDescriptorImageInfo di[3] = {{VK_NULL_HANDLE, s->second.in, VK_IMAGE_LAYOUT_GENERAL}, {VK_NULL_HANDLE, s->second.luma, VK_IMAGE_LAYOUT_GENERAL}, {VK_NULL_HANDLE, s->second.chroma, VK_IMAGE_LAYOUT_GENERAL}};
	VkWriteDescriptorSet w[3];
	for (uint32_t k = 0; k < 3; k++) w[k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, k, 0, 1, k ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &di[k], nullptr, nullptr};
	r_vkUpdateDescriptorSets(g_dev, 3, w, 0, nullptr);
	VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
	VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dep.memoryBarrierCount = 1; dep.pMemoryBarriers = &mb;
	r_vkCmdPipelineBarrier2(c, &dep);
	const int32_t pc[2] = {(int32_t)im.w, (int32_t)(im.full - im.w)};
	r_vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, g_pass.pipe);
	r_vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, g_pass.lay, 0, 1, &set, 0, nullptr);
	vkCmdPushConstants(c, g_pass.lay, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, pc);
	vkCmdDispatch(c, (im.w + 7) / 8, (2 * im.w + 7) / 8, 1);
	if (m.pipe) r_vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, m.pipe);   // as Steam Link left it
	if (m.set) r_vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, m.lay, 0, 1, &m.set, 0, nullptr);
	return nullptr;
}
static VKAPI_ATTR void VKAPI_CALL w_vkCmdPipelineBarrier2(VkCommandBuffer c, const VkDependencyInfo *d)
{
	{
		std::lock_guard<std::mutex> l(g_mx);
		for (uint32_t k = 0; k < d->imageMemoryBarrierCount; k++) {
			const VkImageMemoryBarrier2 &b = d->pImageMemoryBarriers[k];
			auto i = g_img.find(b.image);
			if (i == g_img.end() || i->second.fmt != k_p010) continue;
			if (b.oldLayout == VK_IMAGE_LAYOUT_UNDEFINED) { i->second.packed = false; i->second.ts = -1; }   // Steam Link starts a new picture in it
			// the hand-over to the encoder, on the compute side (the encoder's command buffer repeats it, with nothing bound)
			if (b.newLayout != VK_IMAGE_LAYOUT_VIDEO_ENCODE_SRC_KHR || !(b.srcStageMask & VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT) || !g_cmd[c].set) continue;
			struct End { VkCommandBuffer c; Img &i; ~End() { i.ts = clock_end(c); } } end{c, i->second};   // after our pass, or without it
			// In a stock stream the insets must stay as Steam Link drew them. (The first picture is drawn before the stream's
			// header is made: if that then can't be a packed one, a single picture has wrong colours.)
			if (!g_pack || i->second.full == i->second.w || refused(i->second.w)) continue;
			const char *why = pack(c, b.image, i->second);
			i->second.packed = !why;
			static int told;
			if (why && told < 20) { told++; rubi_log("a picture without full colour: %s", why); }
		}
	}
	r_vkCmdPipelineBarrier2(c, d);
}

// ---------------------------------------------------------------------------------------------------------- the encoder
static VKAPI_ATTR VkResult VKAPI_CALL w_vkCreateVideoSessionKHR(VkDevice d, const VkVideoSessionCreateInfoKHR *c, const VkAllocationCallbacks *a, VkVideoSessionKHR *o)
{
	const VkResult r = r_vkCreateVideoSessionKHR(d, c, a, o);
	if (r == VK_SUCCESS && d == g_dev) {
		std::lock_guard<std::mutex> l(g_mx);
		const bool hevc10 = c->pVideoProfile->videoCodecOperation == VK_VIDEO_CODEC_OPERATION_ENCODE_H265_BIT_KHR && c->pictureFormat == k_p010;
		g_session = hevc10 ? c->maxCodedExtent : VkExtent2D{0, 0};
		rubi_log("encoder session: %s, up to %ux%u", hevc10 ? "HEVC 10-bit" : "not HEVC 10-bit, left alone", c->maxCodedExtent.width, c->maxCodedExtent.height);
	}
	return r;
}

// Whether a stream of this size can be packed now; the reason if not. Caller holds g_mx.
static const char *can_pack(const StdVideoH265SequenceParameterSet &s, Par &p)
{
	p.w = s.pic_width_in_luma_samples; p.h = s.pic_height_in_luma_samples; p.e = column(p.w);
	p.ctb = 8u << (s.log2_min_luma_coding_block_size_minus3 + s.log2_diff_max_min_luma_coding_block_size);
	if (!(g_wanted = read_settings().on)) return "full colour is off";
	if (refused(p.w)) return "this size didn't work before";
	if (s.chroma_format_idc != STD_VIDEO_H265_CHROMA_FORMAT_IDC_420 || s.flags.conformance_window_flag || p.w % p.ctb || p.e % p.ctb) return "unexpected stream header";
	bool src = false, dpb = true;
	for (auto &i : g_img) {
		if (i.second.fmt != k_p010) continue;
		if (i.second.full == p.w + p.e && i.second.w == p.w && i.second.h == p.h) src = true;
		if ((i.second.usage & VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR) && (i.second.full < p.w + p.e || i.second.h < p.h)) dpb = false;
	}
	return !src ? "no wide pictures of this size" : !dpb ? "the encoder's reference pictures are too narrow" : nullptr;
}
static VKAPI_ATTR VkResult VKAPI_CALL w_vkCreateVideoSessionParametersKHR(VkDevice d, const VkVideoSessionParametersCreateInfoKHR *c, const VkAllocationCallbacks *a, VkVideoSessionParametersKHR *o)
{
	const VkVideoEncodeH265SessionParametersCreateInfoKHR *hc = nullptr;
	if (d == g_dev) for (auto *b = (const VkBaseInStructure *)c->pNext; b; b = b->pNext)
		if (b->sType == VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_SESSION_PARAMETERS_CREATE_INFO_KHR) hc = (const VkVideoEncodeH265SessionParametersCreateInfoKHR *)b;
	const VkVideoEncodeH265SessionParametersAddInfoKHR *add = hc ? hc->pParametersAddInfo : nullptr;
	Par p;
	bool go = false;
	if (add && add->stdSPSCount == 1 && hc == c->pNext) {      // Steam Link sends one of each, straight behind the create info
		std::lock_guard<std::mutex> l(g_mx);
		g_s.starts++;
		if (g_last_submit && now_ms() - g_last_submit > 1500) { g_cant.clear(); g_loop = {}; }   // the headset reconnects: try again
		const char *why = can_pack(add->pStdSPSs[0], p);
		if (!why) {
			if (g_last_submit && g_loop.restart(now_ms())) {       // see reset_loop.h
				g_cant.push_back(p.w);
				rubi_log("Steam Link restarted the stream %u times in %.1f s: the headset can't show %ux%u", g_loop.times, g_loop.seconds, p.w + p.e, p.h);
				why = "the headset can't show the wide one";
			}
		}
		if (g_last_submit && now_ms() - g_last_submit < 1500) mul_brake();
		g_pack = go = !why;
		static uint32_t told_w; static const char *told; static bool said;
		if (!said || told_w != p.w || told != why) {
			said = true; told_w = p.w; told = why;
			if (why) rubi_log("stream %ux%u: Steam Link's own 4:2:0 picture (%s)", p.w, p.h, why);
			else rubi_log("stream %ux%u: 4:4:4 Foveated, side by side in %ux%u", p.w, p.h, p.w + p.e, p.h);
		}
	}
	if (go) {
		StdVideoH265SequenceParameterSet s = add->pStdSPSs[0];
		s.pic_width_in_luma_samples = p.w + p.e;
		s.flags.conformance_window_flag = 1;                   // the column is cropped away: visible size as before
		s.conf_win_left_offset = s.conf_win_top_offset = s.conf_win_bottom_offset = 0;
		s.conf_win_right_offset = p.e / 2;                     // in chroma samples
		VkVideoEncodeH265SessionParametersAddInfoKHR add2 = *add; add2.pStdSPSs = &s;
		VkVideoEncodeH265SessionParametersCreateInfoKHR hc2 = *hc; hc2.pParametersAddInfo = &add2;
		VkVideoSessionParametersCreateInfoKHR c2 = *c; c2.pNext = &hc2;
		const VkResult r = r_vkCreateVideoSessionParametersKHR(d, &c2, a, o);
		// Parameters belong to one quality level, so there is a set for each: that way the level can change during the stream
		for (int i = 1; r == VK_SUCCESS && i < std::min(4, g_levels); i++) {
			VkVideoEncodeQualityLevelInfoKHR ql{VK_STRUCTURE_TYPE_VIDEO_ENCODE_QUALITY_LEVEL_INFO_KHR, &hc2, (uint32_t)i};
			c2.pNext = &ql;
			if (r_vkCreateVideoSessionParametersKHR(d, &c2, a, &p.alt[i]) != VK_SUCCESS) p.alt[i] = VK_NULL_HANDLE;
		}
		std::lock_guard<std::mutex> l(g_mx);
		if (r == VK_SUCCESS) { g_par[*o] = p; return r; }
		g_pack = false;
		g_refused.push_back(p.w);
		rubi_log("the encoder refused a %ux%u stream (%d): Steam Link's own picture at this size", p.w + p.e, p.h, r);
	}
	const VkResult r = r_vkCreateVideoSessionParametersKHR(d, c, a, o);
	if (r == VK_SUCCESS && d == g_dev) { std::lock_guard<std::mutex> l(g_mx); g_par.erase(*o); }
	return r;
}
static VKAPI_ATTR void VKAPI_CALL w_vkDestroyVideoSessionParametersKHR(VkDevice d, VkVideoSessionParametersKHR p, const VkAllocationCallbacks *a)
{
	Par x;
	if (p && d == g_dev) { std::lock_guard<std::mutex> l(g_mx); auto i = g_par.find(p); if (i != g_par.end()) { x = i->second; g_par.erase(i); } }
	for (auto y : x.alt) if (y) r_vkDestroyVideoSessionParametersKHR(d, y, a);
	r_vkDestroyVideoSessionParametersKHR(d, p, a);
}

static void widen(VkVideoPictureResourceInfoKHR &r, const Par &p) { if (r.codedExtent.width == p.w && r.codedExtent.height == p.h) r.codedExtent.width = p.w + p.e; }
struct Slots {   // reference slots with the wider picture size
	std::vector<VkVideoReferenceSlotInfoKHR> s; std::vector<VkVideoPictureResourceInfoKHR> r;
	const VkVideoReferenceSlotInfoKHR *make(const VkVideoReferenceSlotInfoKHR *in, uint32_t n, const Par &p)
	{
		if (!in || !n) return in;
		s.assign(in, in + n); r.resize(n);
		for (uint32_t i = 0; i < n; i++) if (in[i].pPictureResource) { r[i] = *in[i].pPictureResource; widen(r[i], p); s[i].pPictureResource = &r[i]; }
		return s.data();
	}
};
static VKAPI_ATTR void VKAPI_CALL w_vkCmdBeginVideoCodingKHR(VkCommandBuffer c, const VkVideoBeginCodingInfoKHR *b)
{
	Par p;
	int quality = 0;
	std::shared_ptr<Rate> have;
	{
		std::lock_guard<std::mutex> l(g_mx);
		auto i = g_par.find(b->videoSessionParameters);
		if (i != g_par.end()) p = i->second;
		Cmd &m = g_cmd[c];
		m.par = p;
		static double looked;
		const double now = now_ms();
		if (now - looked > 1000) {
			const Settings n = read_settings();
			if (!looked || n != g_opt) log_settings(n);
			looked = now; g_opt = n;
		}
		m.quality = p.w && p.alt[g_opt.quality] ? g_opt.quality : 0;
		quality = m.quality; have = g_rate;
	}
	Slots s;
	VkVideoBeginCodingInfoKHR q = *b;
	if (p.w) q.pReferenceSlots = s.make(b->pReferenceSlots, b->referenceSlotCount, p);
	if (quality) q.videoSessionParameters = p.alt[quality];
	// this call repeats the rate control in force
	if (have && b->pNext && ((const VkBaseInStructure *)b->pNext)->sType == VK_STRUCTURE_TYPE_VIDEO_ENCODE_RATE_CONTROL_INFO_KHR) q.pNext = &have->rc;
	r_vkCmdBeginVideoCodingKHR(c, &q);
}
static VKAPI_ATTR void VKAPI_CALL w_vkCmdControlVideoCodingKHR(VkCommandBuffer c, const VkVideoCodingControlInfoKHR *i)
{
	VkVideoCodingControlInfoKHR q = *i;
	VkVideoEncodeQualityLevelInfoKHR ql{VK_STRUCTURE_TYPE_VIDEO_ENCODE_QUALITY_LEVEL_INFO_KHR, nullptr, 0};
	std::shared_ptr<Rate> n;
	{
		std::lock_guard<std::mutex> l(g_mx);
		const Cmd &m = g_cmd[c];
		const bool reset = i->flags & VK_VIDEO_CODING_CONTROL_RESET_BIT_KHR;
		if (reset) { g_quality = 0; g_rate = nullptr; }
		if (i->flags & VK_VIDEO_CODING_CONTROL_ENCODE_RATE_CONTROL_BIT_KHR) {
			n = std::make_shared<Rate>();
			if (!n->copy(i->pNext)) { n = nullptr; g_rate = nullptr; }      // something new: hands off
			else {
				const double now = now_ms();
				smooth_fps(n->fps);
				n->set = g_opt; n->sent = now;
				if (!m.par.w) n->set.steady = false;                        // not our stream: every one goes on
				n->apply(m.par.w, mul_now(now), g_fps);
				q.pNext = &n->rc;
				if (!g_rate || m.quality != g_quality || n->news(*g_rate, now)) { g_rate = n; g_s.rates++; }
				else { q.flags &= ~(VkFlags)VK_VIDEO_CODING_CONTROL_ENCODE_RATE_CONTROL_BIT_KHR; q.pNext = nullptr; }
				if (m.quality != g_quality && !(i->flags & VK_VIDEO_CODING_CONTROL_ENCODE_QUALITY_LEVEL_BIT_KHR)) {
					ql.qualityLevel = (uint32_t)(g_quality = m.quality);
					ql.pNext = q.pNext; q.pNext = &ql; q.flags |= VK_VIDEO_CODING_CONTROL_ENCODE_QUALITY_LEVEL_BIT_KHR;
				}
			}
		}
	}
	if (q.flags) r_vkCmdControlVideoCodingKHR(c, &q);
}
static VKAPI_ATTR void VKAPI_CALL w_vkCmdBeginQuery(VkCommandBuffer c, VkQueryPool p, uint32_t q, VkQueryControlFlags f)
{
	{ std::lock_guard<std::mutex> l(g_mx); if (p == g_vpool && p) g_cmd[c].query = (int)q; }
	r_vkCmdBeginQuery(c, p, q, f);
}
static VKAPI_ATTR void VKAPI_CALL w_vkCmdEncodeVideoKHR(VkCommandBuffer c, const VkVideoEncodeInfoKHR *e)
{
	const VkVideoEncodeH265PictureInfoKHR *hp = nullptr;
	for (auto *b = (const VkBaseInStructure *)e->pNext; b; b = b->pNext)
		if (b->sType == VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_PICTURE_INFO_KHR) hp = (const VkVideoEncodeH265PictureInfoKHR *)b;
	Par p;
	uint32_t head = 0;
	{
		std::lock_guard<std::mutex> l(g_mx);
		Cmd &m = g_cmd[c];
		p = m.par;
		Shot s;
		s.live = true;
		if (hp && hp->pStdPictureInfo && hp->pStdPictureInfo->flags.IrapPicFlag) g_s.idr++;
		auto v = g_view.find(e->srcPictureResource.imageViewBinding);
		auto i = v == g_view.end() ? g_img.end() : g_img.find(v->second.img);
		if (i != g_img.end()) s.ts = i->second.ts;
		if (p.w) {
			s.mode = i != g_img.end() && i->second.packed ? 5 : 6;   // 6: this one picture is plain 4:2:0 beside an unused column
			s.w = p.w; s.h = p.h; s.e = p.e;
			g_loop.picture(now_ms(), p.w + p.e, p.h, 5);
			auto b = g_buf.find(e->dstBuffer);
			auto mm = b == g_buf.end() ? g_map.end() : g_map.find(b->second.mem);
			// room for the marker in front of the picture (it's written once the picture is done)
			if (m.query >= 0 && mm != g_map.end() && e->dstBufferRange > 16 * g_align && e->dstBufferOffset % g_align == 0) {
				head = (uint32_t)g_align;
				s.at = mm->second + b->second.off + e->dstBufferOffset;
			} else {
				static int told;
				if (told++ < 3) rubi_log("no room for the headset's marker: this picture shows wrong colours (query %d, buffer %s)", m.query, mm != g_map.end() ? "mapped" : "not mapped");
			}
		}
		if (m.query >= 0) { g_shot[m.query] = s; m.encodes.push_back(m.query); }
	}
	if (!p.w) { r_vkCmdEncodeVideoKHR(c, e); return; }
	VkVideoEncodeInfoKHR q = *e;
	widen(q.srcPictureResource, p);
	Slots refs, setup;
	q.pReferenceSlots = refs.make(e->pReferenceSlots, e->referenceSlotCount, p);
	q.pSetupReferenceSlot = setup.make(e->pSetupReferenceSlot, 1, p);
	q.dstBufferOffset += head; q.dstBufferRange -= head;
	// the slices start at the same rows, but a row has more blocks now
	VkVideoEncodeH265PictureInfoKHR hq;
	std::vector<VkVideoEncodeH265NaluSliceSegmentInfoKHR> ns;
	std::vector<StdVideoEncodeH265SliceSegmentHeader> sh;
	if (hp && hp == e->pNext && hp->naluSliceSegmentEntryCount) {
		hq = *hp;
		ns.assign(hp->pNaluSliceSegmentEntries, hp->pNaluSliceSegmentEntries + hp->naluSliceSegmentEntryCount);
		sh.resize(ns.size());
		const uint32_t from = p.w / p.ctb, to = (p.w + p.e) / p.ctb;
		for (size_t i = 0; i < ns.size(); i++) {
			sh[i] = *ns[i].pStdSliceSegmentHeader;
			sh[i].slice_segment_address = sh[i].slice_segment_address / from * to;
			ns[i].pStdSliceSegmentHeader = &sh[i];
		}
		hq.pNaluSliceSegmentEntries = ns.data();
		q.pNext = &hq;
	}
	r_vkCmdEncodeVideoKHR(c, &q);
}
static VKAPI_ATTR VkResult VKAPI_CALL w_vkQueueSubmit(VkQueue q, uint32_t n, const VkSubmitInfo *s, VkFence f)
{
	{
		std::lock_guard<std::mutex> l(g_mx);
		const double t = now_ms();
		for (uint32_t i = 0; i < n; i++) for (uint32_t k = 0; k < s[i].commandBufferCount; k++) {
			auto m = g_cmd.find(s[i].pCommandBuffers[k]);
			if (m != g_cmd.end() && m->second.ts >= 0) g_clk.sub[m->second.ts] = t;
			if (m == g_cmd.end() || m->second.encodes.empty()) continue;
			for (int x : m->second.encodes) g_shot[x].submit = t;
			g_last_submit = t;
		}
	}
	return r_vkQueueSubmit(q, n, s, f);
}

static VKAPI_ATTR VkResult VKAPI_CALL w_vkCreateQueryPool(VkDevice d, const VkQueryPoolCreateInfo *c, const VkAllocationCallbacks *a, VkQueryPool *o)
{
	const VkResult r = r_vkCreateQueryPool(d, c, a, o);
	if (r == VK_SUCCESS && d == g_dev && c->queryType == VK_QUERY_TYPE_VIDEO_ENCODE_FEEDBACK_KHR) {
		std::lock_guard<std::mutex> l(g_mx);
		g_vpool = *o; g_feedback = 0; g_shot.clear();
		for (auto *b = (const VkBaseInStructure *)c->pNext; b; b = b->pNext)
			if (b->sType == VK_STRUCTURE_TYPE_QUERY_POOL_VIDEO_ENCODE_FEEDBACK_CREATE_INFO_KHR) g_feedback = ((const VkQueryPoolVideoEncodeFeedbackCreateInfoKHR *)b)->encodeFeedbackFlags;
	}
	return r;
}

// The headset's marker: an HEVC message (prefix SEI, "user data") of exactly n bytes, so it joins the picture without a gap.
static bool marker(uint8_t *o, uint32_t n, int mode, uint32_t w, uint32_t h, uint32_t e)
{
	static const uint8_t uuid[16] = {'S', 'L', 'F', 'C', '-', 'p', 'a', 'c', 'k', 'e', 'd', '-', 'v', '1', '.', '1'};
	// start code 4, NAL header 2, type 1, size k bytes, payload, stop bit 1
	uint32_t k = 1, pay = 0;
	for (;; k++) { if (n < 8 + k + 28) return false; pay = n - 8 - k; if (pay / 255 + 1 <= k) break; }
	if (pay / 255 + 1 != k) return false;
	uint8_t *q = o;
	for (uint8_t b : {0, 0, 0, 1, 39 << 1, 1, 5}) *q++ = b;
	for (uint32_t r = pay; ; r -= 255) { *q++ = (uint8_t)std::min(r, 255u); if (r < 255) break; }
	uint8_t *p = q;
	memcpy(p, uuid, 16);
	p[16] = (uint8_t)mode; p[17] = 1;
	const uint16_t f[5] = {(uint16_t)w, (uint16_t)h, (uint16_t)h, (uint16_t)e, 0x5a5a};
	memcpy(p + 18, f, sizeof f);
	memset(p + 28, 0x5a, pay - 28);
	p[pay] = 0x80;
	for (uint32_t i = 6; i + 2 < n; i++) if (!o[i] && !o[i + 1] && o[i + 2] <= 3) return false;   // would need an escape byte: no such size exists
	return true;
}

// The size of a picture without the filler behind it: HEVC NAL type 38, FF bytes and an 80. Constant bitrate fills calm pictures
// up to the full rate with it; the headset doesn't need it, and the connection is better off without.
static size_t strip(const uint8_t *p, size_t n)
{
	for (;;) {
		size_t e = n;
		while (e && !p[e - 1]) e--;
		if (e < 7 || p[e - 1] != 0x80) return n;
		size_t k = e - 1;
		while (k >= 8) { uint64_t v; memcpy(&v, p + k - 8, 8); if (v != ~0ull) break; k -= 8; }
		while (k && p[k - 1] == 0xFF) k--;
		if (k < 6 || p[k - 1] != 1 || p[k - 2] != 38 << 1 || p[k - 3] != 1 || p[k - 4] || p[k - 5]) return n;
		k -= 5;
		if (k && !p[k - 1]) k--;
		n = k;
	}
}

static void stats(double now)   // caller holds g_mx
{
	if (!g_s.t) g_s.t = now;
	if (now - g_s.t < 10000) return;
	const double s = (now - g_s.t) / 1000;
	char split[96] = "", fill[48] = "";
	if (g_s.split) snprintf(split, sizeof split, " (%.1f game still rendering, %.1f drawing, %.1f encoding)", g_s.wait / g_s.split, g_s.draw / g_s.split, g_s.enc / g_s.split);
	if (g_s.filler) snprintf(fill, sizeof fill, " without %.1f Mbps of filler", g_s.filler * 8e-6 / s);
	if (g_s.n) rubi_log("last %.0f s: %.1f fps, %.1f Mbps%s, encode %.2f ms avg %.2f max%s, biggest picture %.0f KB, %d over 500 KB, %d rate updates, quality %s, %d in full colour, %d plain%s, %d keyframes, %d stream starts", s, g_s.n / s, g_s.bytes * 8e-6 / s, fill, g_s.ms / g_s.n, g_s.ms_max, split,
	                    g_s.big / 1000, g_s.large, g_s.rates, k_quality[g_quality & 3], g_s.packed, g_s.plain, g_s.packed + g_s.plain < g_s.n ? " (and Steam Link's own)" : "", g_s.idr, g_s.starts);
	g_s = {}; g_s.t = now;
}
template <class T> static void patch_result(T *v, Shot &s, double now)   // Steam Link reads: [offset] [bytes] ... status
{
	const int io = g_feedback & VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BUFFER_OFFSET_BIT_KHR ? 0 : -1;
	const int ib = g_feedback & VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BYTES_WRITTEN_BIT_KHR ? io + 1 : -1;
	if (ib < 0) return;
	const uint32_t head = s.at ? (uint32_t)g_align : 0;
	if (head) {
		const size_t off = io >= 0 ? (size_t)v[io] : 0;        // from where we told the encoder to start, head bytes further in
		const size_t real = g_rate && g_rate->rc.rateControlMode == VK_VIDEO_ENCODE_RATE_CONTROL_MODE_CBR_BIT_KHR ? strip(s.at + head + off, (size_t)v[ib]) : (size_t)v[ib];
		g_s.filler += (double)v[ib] - (double)real;
		v[ib] = (T)real;
		if (marker(s.at + off, head, s.mode, s.w, s.h, s.e)) v[ib] = (T)(v[ib] + head);
		else {
			static int told;
			if (!told++) rubi_log("the headset's marker doesn't fit %u bytes", head);
			if (io >= 0) v[io] = (T)(v[io] + head);
		}
	}
	if (s.counted) return;
	s.counted = true;
	g_s.n++; g_s.large += v[ib] > 500000; g_s.bytes += (double)v[ib]; g_s.big = std::max(g_s.big, (double)v[ib]);
	if (s.submit) { const double ms = now - s.submit; g_s.ms += ms; g_s.ms_max = std::max(g_s.ms_max, ms); }
	clock_read(s.ts, now);
	if (s.mode == 5) g_s.packed++; else if (s.mode == 6) g_s.plain++;
	stats(now);
}
static VKAPI_ATTR VkResult VKAPI_CALL w_vkGetQueryPoolResults(VkDevice d, VkQueryPool p, uint32_t first, uint32_t cnt, size_t sz, void *data, VkDeviceSize stride, VkQueryResultFlags f)
{
	const VkResult r = r_vkGetQueryPoolResults(d, p, first, cnt, sz, data, stride, f);
	if (r != VK_SUCCESS || p != g_vpool || !p || !data) return r;
	std::lock_guard<std::mutex> l(g_mx);
	const double now = now_ms();
	const bool q64 = f & VK_QUERY_RESULT_64_BIT, st = f & VK_QUERY_RESULT_WITH_STATUS_BIT_KHR;
	const int nv = __builtin_popcount(g_feedback);
	for (uint32_t i = 0; i < cnt; i++) {
		auto s = g_shot.find((int)(first + i));
		if (s == g_shot.end() || !s->second.live) continue;
		uint8_t *at = (uint8_t *)data + i * stride;
		if (at + (nv + st) * (q64 ? 8 : 4) > (uint8_t *)data + sz) break;
		const int64_t status = !st ? 1 : q64 ? ((int64_t *)at)[nv] : ((int32_t *)at)[nv];
		if (status <= 0) {
			static int told;
			if (status < 0 && told++ < 10) rubi_log("the encoder failed on a picture (%lld)", (long long)status);
			continue;
		}
		if (q64) patch_result((uint64_t *)at, s->second, now); else patch_result((uint32_t *)at, s->second, now);
	}
	return r;
}

static PFN_vkVoidFunction wrap(const char *name, PFN_vkVoidFunction real)
{
	if (!real || !name) return real;
#define X(n) if (!strcmp(name, #n)) { if ((PFN_vkVoidFunction)w_##n != real) r_##n = (PFN_##n)real; return (PFN_vkVoidFunction)w_##n; }
	FUNCS(X)
#undef X
	if (!strcmp(name, "vkCmdPipelineBarrier2KHR")) { if (!r_vkCmdPipelineBarrier2) r_vkCmdPipelineBarrier2 = (PFN_vkCmdPipelineBarrier2)real; return (PFN_vkVoidFunction)w_vkCmdPipelineBarrier2; }
	return real;
}

// ------------------------------------------------------------------------------------------- the one swapped pointer
static void *(*r_dlsym)(void *, const char *);
static void *w_dlsym(void *h, const char *n)
{
	void *p = r_dlsym(h, n);
	if (p && n && !strcmp(n, "vkGetInstanceProcAddr")) {
		rubi_log("Steam Link starts Vulkan: hooked");
		if (p != (void *)w_vkGetInstanceProcAddr) r_vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)p;
		return (void *)w_vkGetInstanceProcAddr;
	}
	return p;
}
struct Found { bool lib = false, slot = false; std::string why; };
static int each_lib(dl_phdr_info *i, size_t, void *u)
{
	Found &f = *(Found *)u;
	const char *b = i->dlpi_name ? strrchr(i->dlpi_name, '/') : nullptr;
	if (!b || strcmp(b, "/driver_vrlink.so")) return 0;
	f.lib = true;
	const uintptr_t base = i->dlpi_addr;
	const ElfW(Dyn) *dyn = nullptr; uintptr_t relro = 0, relro_end = 0;
	for (int k = 0; k < i->dlpi_phnum; k++) {
		if (i->dlpi_phdr[k].p_type == PT_DYNAMIC) dyn = (const ElfW(Dyn) *)(base + i->dlpi_phdr[k].p_vaddr);
		if (i->dlpi_phdr[k].p_type == PT_GNU_RELRO) { relro = base + i->dlpi_phdr[k].p_vaddr; relro_end = relro + i->dlpi_phdr[k].p_memsz; }
	}
	if (!dyn) { f.why = "no dynamic section"; return 1; }
	const char *str = nullptr; const ElfW(Sym) *sym = nullptr; const ElfW(Rela) *jmp = nullptr, *rela = nullptr; size_t nj = 0, nr = 0;
	auto at = [&](uintptr_t p) { return p < base ? p + base : p; };
	for (; dyn->d_tag != DT_NULL; dyn++) switch (dyn->d_tag) {
	case DT_STRTAB: str = (const char *)at(dyn->d_un.d_ptr); break;
	case DT_SYMTAB: sym = (const ElfW(Sym) *)at(dyn->d_un.d_ptr); break;
	case DT_JMPREL: jmp = (const ElfW(Rela) *)at(dyn->d_un.d_ptr); break;
	case DT_PLTRELSZ: nj = dyn->d_un.d_val / sizeof(ElfW(Rela)); break;
	case DT_RELA: rela = (const ElfW(Rela) *)at(dyn->d_un.d_ptr); break;
	case DT_RELASZ: nr = dyn->d_un.d_val / sizeof(ElfW(Rela)); break;
	default: break;
	}
	if (!str || !sym) { f.why = "no symbols"; return 1; }
	for (int pass = 0; pass < 2; pass++) for (size_t k = 0; k < (pass ? nr : nj); k++) {
		const ElfW(Rela) &r = (pass ? rela : jmp)[k];
		const uint32_t type = ELF64_R_TYPE(r.r_info);
		if (type != R_X86_64_JUMP_SLOT && type != R_X86_64_GLOB_DAT) continue;
		if (strcmp(str + sym[ELF64_R_SYM(r.r_info)].st_name, "dlsym")) continue;
		void **slot = (void **)(base + r.r_offset);
		if ((uintptr_t)slot >= relro && (uintptr_t)slot < relro_end) {   // read-only after loading (only if Valve changes the build)
			const uintptr_t pg = (uintptr_t)slot & ~(uintptr_t)4095;
			if (mprotect((void *)pg, 4096, PROT_READ | PROT_WRITE)) { f.why = "its pointer is read-only"; return 1; }
		}
		__atomic_store_n(slot, (void *)w_dlsym, __ATOMIC_SEQ_CST);
		f.slot = true;
	}
	if (!f.slot) f.why = "no dlsym pointer";
	return 1;
}

// --------------------------------------------------------------------------------------------------- SteamVR driver
class Provider : public vr::IServerTrackedDeviceProvider
{
	bool m_done = false, m_waiting = false;
	void hook()
	{
		if (m_done) return;
		Found f; dl_iterate_phdr(each_lib, &f);
		if (f.lib) {
			m_done = true;
			if (f.slot) rubi_log("waiting for Steam Link to start a stream");
			else rubi_log("this Steam Link version can't be hooked: %s", f.why.c_str());
			if (g_vrlog) g_vrlog->Log(f.slot ? "[RuBi] ready\n" : "[RuBi] can't hook this Steam Link version\n");
		} else if (!m_waiting) { m_waiting = true; rubi_log("Steam Link's driver isn't loaded yet, waiting for it"); }
	}
public:
	vr::EVRInitError Init(vr::IVRDriverContext *ctx) override
	{
		if (g_log < 0) open_log();
		vr::EVRInitError e;
		g_vrlog = ctx ? (vr::IVRDriverLog *)ctx->GetGenericInterface(vr::IVRDriverLog_Version, &e) : nullptr;
		if (!r_dlsym) r_dlsym = dlsym;
		rubi_log("RuBi " RUBI_VERSION " for Linux, full colour %s", read_settings().on ? "on (4:4:4 Foveated)" : "off");
		struct stat st;
		if (!stat("/tmp/rubi_off", &st)) { rubi_log("/tmp/rubi_off exists: doing nothing"); m_done = true; }
		hook();
		return vr::VRInitError_None;
	}
	void Cleanup() override { rubi_log("SteamVR closes"); g_vrlog = nullptr; }   // the pointer stays swapped: Steam Link may still be calling through it
	const char *const *GetInterfaceVersions() override { return vr::k_InterfaceVersions; }
	void RunFrame() override { hook(); }
	bool ShouldBlockStandbyMode() override { return false; }
	void EnterStandby() override {}
	void LeaveStandby() override {}
};
static Provider g_provider;

extern "C" __attribute__((visibility("default"))) void *HmdDriverFactory(const char *n, int *rc)
{
	if (n && !strcmp(n, vr::IServerTrackedDeviceProvider_Version)) { if (rc) *rc = vr::VRInitError_None; return &g_provider; }
	if (rc) *rc = vr::VRInitError_Init_InterfaceNotFound;
	return nullptr;
}
