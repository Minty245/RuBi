// Test stand-in for libvulkan.so.1: the real loader (lavapipe) for the ordinary calls, stand-ins for Vulkan Video. "Encoding" a
// picture copies what the encoder would read (codedExtent of the source) into $OUT/picN.yuv, next to what it was told
// ($OUT/picN.txt). Checks the rules AMD's driver relies on. Anything wrong is counted and printed as FAKE:.
#include <vulkan/vulkan.h>
#include <vk_video/vulkan_video_codec_h265std_encode.h>
#include <dlfcn.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>
static std::recursive_mutex mx;
static int bad; __attribute__((destructor)) static void fin() { extern void last(); last(); fprintf(stderr, "FAKE: %d problems\n", bad); }
#define BAD(...) do { bad++; fprintf(stderr, "FAKE: " __VA_ARGS__); fputc('\n', stderr); } while (0)
static void *lib() { static void *l = dlopen("/usr/lib/x86_64-linux-gnu/libvulkan.so.1", RTLD_NOW | RTLD_LOCAL); return l; }
static PFN_vkGetInstanceProcAddr gipa() { static auto p = (PFN_vkGetInstanceProcAddr)dlsym(lib(), "vkGetInstanceProcAddr"); return p; }
static VkInstance I; static VkDevice D; static VkPhysicalDevice P;
#define R(n) ((PFN_##n)gipa()(I, #n))
static int env(const char *n) { const char *e = getenv(n); return e ? atoi(e) : 0; }
struct Img { VkExtent3D e; VkFormat f; VkImageUsageFlags u; };
static std::map<VkImage, Img> imgs; static std::map<VkImageView, VkImage> views;
struct Pic { uint32_t w, h, pw, ph, crop; VkBuffer b; VkDeviceMemory m; uint8_t *p; VkDeviceSize off, range; std::string text; bool idr; };
static std::map<uint32_t, Pic> pics; static uint32_t cur_q, n_pic; static uint8_t *bs; static VkDeviceMemory bs_mem; static VkBuffer bs_buf;
struct Sps { uint32_t w, h, crop, quality; }; static std::map<uintptr_t, Sps> pars; static Sps sps_now; static uint32_t quality_now, n_rate; static VkExtent2D sess;
static int refuse_wide() { return env("FAKE_REFUSE"); }

static VKAPI_ATTR VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo *c, const VkAllocationCallbacks *a, VkInstance *o) { auto r = ((PFN_vkCreateInstance)gipa()(nullptr, "vkCreateInstance"))(c, a, o); I = *o; return r; }
static VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice p, const VkDeviceCreateInfo *c, const VkAllocationCallbacks *a, VkDevice *o)
{
	std::vector<const char *> e; for (uint32_t i = 0; i < c->enabledExtensionCount; i++) if (!strstr(c->ppEnabledExtensionNames[i], "video")) e.push_back(c->ppEnabledExtensionNames[i]);
	VkDeviceCreateInfo d = *c; d.enabledExtensionCount = e.size(); d.ppEnabledExtensionNames = e.data(); auto r = R(vkCreateDevice)(p, &d, a, o); D = *o; P = p; return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL Caps(VkPhysicalDevice, const VkVideoProfileInfoKHR *, VkVideoCapabilitiesKHR *c) { c->maxCodedExtent = {8192, 4352}; c->minBitstreamBufferOffsetAlignment = 256; c->minBitstreamBufferSizeAlignment = 8; for (auto *b = (VkBaseOutStructure *)c->pNext; b; b = b->pNext) if (b->sType == VK_STRUCTURE_TYPE_VIDEO_ENCODE_CAPABILITIES_KHR) ((VkVideoEncodeCapabilitiesKHR *)b)->maxQualityLevels = 4; return VK_SUCCESS; }
static VKAPI_ATTR VkResult VKAPI_CALL CreateImage(VkDevice d, const VkImageCreateInfo *c, const VkAllocationCallbacks *a, VkImage *o)
{
	std::lock_guard<std::recursive_mutex> l(mx);
	if (env("FAKE_NOWIDE") && c->extent.width == 1664) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
	VkImageCreateInfo i = *c; const VkImageUsageFlags vid = VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR | VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR;
	if (i.usage & vid) { i.pNext = nullptr; i.usage = (i.usage & ~vid) | VK_IMAGE_USAGE_TRANSFER_SRC_BIT; }
	auto r = R(vkCreateImage)(d, &i, a, o); if (!r) imgs[*o] = {c->extent, c->format, c->usage}; return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL CreateView(VkDevice d, const VkImageViewCreateInfo *c, const VkAllocationCallbacks *a, VkImageView *o)
{
	std::lock_guard<std::recursive_mutex> l(mx); VkImageViewCreateInfo v = *c; VkImageViewUsageCreateInfo u;
	if (c->pNext && ((VkBaseInStructure *)c->pNext)->sType == VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO) { u = *(VkImageViewUsageCreateInfo *)c->pNext; if (u.usage & VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR) { static uintptr_t k = 0x9000000; *o = (VkImageView)k++; views[*o] = c->image; return VK_SUCCESS; } }
	if (imgs[c->image].u & VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR) { static uintptr_t k = 0x9100000; *o = (VkImageView)k++; views[*o] = c->image; return VK_SUCCESS; }
	auto r = R(vkCreateImageView)(d, &v, a, o); if (!r) views[*o] = c->image; return r;
}
static VKAPI_ATTR void VKAPI_CALL DestroyView(VkDevice d, VkImageView v, const VkAllocationCallbacks *a) { if ((uintptr_t)v >> 24 != 9) R(vkDestroyImageView)(d, v, a); }
static VkImageLayout lay(VkImageLayout l) { return l == VK_IMAGE_LAYOUT_VIDEO_ENCODE_SRC_KHR || l == VK_IMAGE_LAYOUT_VIDEO_ENCODE_DPB_KHR ? VK_IMAGE_LAYOUT_GENERAL : l; }
static VKAPI_ATTR void VKAPI_CALL Barrier2(VkCommandBuffer c, const VkDependencyInfo *d)
{
	std::vector<VkImageMemoryBarrier2> b(d->pImageMemoryBarriers, d->pImageMemoryBarriers + d->imageMemoryBarrierCount);
	for (auto &x : b) { x.oldLayout = lay(x.oldLayout); x.newLayout = lay(x.newLayout); x.srcQueueFamilyIndex = x.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; if (x.srcStageMask >= 0x4000000) x.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; if (x.dstStageMask >= 0x4000000 || !x.dstStageMask) { x.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; x.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT; } }
	VkDependencyInfo q = *d; q.pImageMemoryBarriers = b.data(); R(vkCmdPipelineBarrier2)(c, &q);
}
static VKAPI_ATTR VkResult VKAPI_CALL CreateSession(VkDevice, const VkVideoSessionCreateInfoKHR *c, const VkAllocationCallbacks *, VkVideoSessionKHR *o) { sess = c->maxCodedExtent; *o = (VkVideoSessionKHR)0x1111; return VK_SUCCESS; }
static VKAPI_ATTR void VKAPI_CALL DestroySession(VkDevice, VkVideoSessionKHR, const VkAllocationCallbacks *) {}
static VKAPI_ATTR VkResult VKAPI_CALL CreateParams(VkDevice, const VkVideoSessionParametersCreateInfoKHR *c, const VkAllocationCallbacks *, VkVideoSessionParametersKHR *o)
{
	std::lock_guard<std::recursive_mutex> l(mx); static uintptr_t k = 0x2222; uint32_t ql = 0; auto *cb = (const VkBaseInStructure *)c->pNext; if (cb->sType == VK_STRUCTURE_TYPE_VIDEO_ENCODE_QUALITY_LEVEL_INFO_KHR) { ql = ((const VkVideoEncodeQualityLevelInfoKHR *)cb)->qualityLevel; cb = cb->pNext; } auto h = (const VkVideoEncodeH265SessionParametersCreateInfoKHR *)cb; auto &s = h->pParametersAddInfo->pStdSPSs[0];
	if (refuse_wide() && s.flags.conformance_window_flag) return VK_ERROR_INVALID_VIDEO_STD_PARAMETERS_KHR;
	if (s.pic_width_in_luma_samples > sess.width || s.pic_height_in_luma_samples > sess.height) BAD("stream %ux%u bigger than the session", s.pic_width_in_luma_samples, s.pic_height_in_luma_samples);
	*o = (VkVideoSessionParametersKHR)k++; pars[(uintptr_t)*o] = {s.pic_width_in_luma_samples, s.pic_height_in_luma_samples, s.flags.conformance_window_flag ? s.conf_win_right_offset * 2 : 0, ql}; return VK_SUCCESS;
}
static VKAPI_ATTR void VKAPI_CALL DestroyParams(VkDevice, VkVideoSessionParametersKHR p, const VkAllocationCallbacks *) { std::lock_guard<std::recursive_mutex> l(mx); if (!pars.erase((uintptr_t)p)) BAD("destroys parameters that don't exist"); }
static VKAPI_ATTR VkResult VKAPI_CALL GetParams(VkDevice, const VkVideoEncodeSessionParametersGetInfoKHR *, VkVideoEncodeSessionParametersFeedbackInfoKHR *, size_t *n, void *p) { if (p) memset(p, 0x40, *n); else *n = 87; return VK_SUCCESS; }
static VKAPI_ATTR VkResult VKAPI_CALL CreateQP(VkDevice d, const VkQueryPoolCreateInfo *c, const VkAllocationCallbacks *a, VkQueryPool *o) { if (c->queryType == VK_QUERY_TYPE_VIDEO_ENCODE_FEEDBACK_KHR) { *o = (VkQueryPool)0x5150; return VK_SUCCESS; } return R(vkCreateQueryPool)(d, c, a, o); }
static VKAPI_ATTR void VKAPI_CALL DestroyQP(VkDevice d, VkQueryPool q, const VkAllocationCallbacks *a) { if (q != (VkQueryPool)0x5150) R(vkDestroyQueryPool)(d, q, a); }
static VKAPI_ATTR void VKAPI_CALL ResetQP(VkDevice, VkQueryPool, uint32_t, uint32_t) {}
static VKAPI_ATTR void VKAPI_CALL BeginQ(VkCommandBuffer, VkQueryPool, uint32_t q, VkQueryControlFlags) { std::lock_guard<std::recursive_mutex> l(mx); cur_q = q; }
static VKAPI_ATTR void VKAPI_CALL EndQ(VkCommandBuffer, VkQueryPool, uint32_t) {}
static void slot(const VkVideoReferenceSlotInfoKHR *s, const char *what) { if (!s || !s->pPictureResource) return; auto &r = *s->pPictureResource; if (r.codedExtent.width != sps_now.w || r.codedExtent.height != sps_now.h) BAD("%s slot %d is %ux%u, stream %ux%u", what, s->slotIndex, r.codedExtent.width, r.codedExtent.height, sps_now.w, sps_now.h); auto i = imgs[views[r.imageViewBinding]]; if (i.e.width < r.codedExtent.width) BAD("%s picture too narrow", what); }
static uint32_t rc_now[6], rc_said;   // mode, maximum, average, picture limit, frame rate x 1000, buffer in force: a begin has to repeat what the last control set
static bool rc_of(const void *n, uint32_t *o)
{
	for (auto *b = (const VkBaseInStructure *)n; b; b = b->pNext) if (b->sType == VK_STRUCTURE_TYPE_VIDEO_ENCODE_RATE_CONTROL_INFO_KHR) {
		auto *r = (const VkVideoEncodeRateControlInfoKHR *)b;
		o[0] = (uint32_t)r->rateControlMode; o[1] = (uint32_t)r->pLayers[0].maxBitrate; o[2] = (uint32_t)r->pLayers[0].averageBitrate; auto *y = (const VkVideoEncodeH265RateControlLayerInfoKHR *)r->pLayers[0].pNext; o[3] = y && y->useMaxFrameSize ? y->maxFrameSize.framePSize : 0; o[4] = (uint32_t)(r->pLayers[0].frameRateNumerator * 1000ull / r->pLayers[0].frameRateDenominator); o[5] = r->virtualBufferSizeInMs; return true;
	}
	return false;
}
void last() { fprintf(stderr, "FAKE: end: %u rate updates, %u Mbps, limit %u KB, %u fps, buffer %u ms, quality %u, %zu parameter sets left\n", n_rate, rc_now[2] / 1000000, rc_now[3] / 8000, rc_now[4] / 1000, rc_now[5], quality_now, pars.size()); }
static VKAPI_ATTR void VKAPI_CALL BeginV(VkCommandBuffer, const VkVideoBeginCodingInfoKHR *b) { std::lock_guard<std::recursive_mutex> l(mx); sps_now = pars[(uintptr_t)b->videoSessionParameters]; uint32_t x[6]; if (rc_said && rc_of(b->pNext, x) && memcmp(x, rc_now, 12)) { bad++; fprintf(stderr, "FAKE: the begin call repeats a different rate control\n"); }; for (uint32_t i = 0; i < b->referenceSlotCount; i++) slot(&b->pReferenceSlots[i], "begin"); }
static VKAPI_ATTR void VKAPI_CALL ControlV(VkCommandBuffer, const VkVideoCodingControlInfoKHR *i)
{
	std::lock_guard<std::recursive_mutex> l(mx);
	if (i->flags & VK_VIDEO_CODING_CONTROL_RESET_BIT_KHR) quality_now = 0;
	if (!i->flags) BAD("a control call that controls nothing");
	for (auto *b = (const VkBaseInStructure *)i->pNext; b; b = b->pNext) if (b->sType == VK_STRUCTURE_TYPE_VIDEO_ENCODE_QUALITY_LEVEL_INFO_KHR) { if (!(i->flags & 4)) BAD("quality level without its flag"); quality_now = ((const VkVideoEncodeQualityLevelInfoKHR *)b)->qualityLevel; }
	const bool has = rc_of(i->pNext, rc_now); if (has != !!(i->flags & 2)) BAD("rate control and its flag disagree");
	if (!has) return;
	n_rate++;
	if (rc_now[0] == VK_VIDEO_ENCODE_RATE_CONTROL_MODE_CBR_BIT_KHR && rc_now[1] != rc_now[2]) BAD("constant bitrate with maximum %u, average %u", rc_now[1], rc_now[2]);
	if (rc_said++ < 1) fprintf(stderr, "FAKE: %s bitrate\n", rc_now[0] == VK_VIDEO_ENCODE_RATE_CONTROL_MODE_CBR_BIT_KHR ? "constant" : "variable");
}
static VKAPI_ATTR void VKAPI_CALL EndV(VkCommandBuffer, const VkVideoEndCodingInfoKHR *) {}
static VKAPI_ATTR VkResult VKAPI_CALL Map(VkDevice d, VkDeviceMemory m, VkDeviceSize o, VkDeviceSize s, VkMemoryMapFlags f, void **p) { auto r = R(vkMapMemory)(d, m, o, s, f, p); if (m == bs_mem) bs = (uint8_t *)*p - o; return r; }
static VKAPI_ATTR VkResult VKAPI_CALL BindB(VkDevice d, VkBuffer b, VkDeviceMemory m, VkDeviceSize o) { std::lock_guard<std::recursive_mutex> l(mx); if (b == bs_buf) bs_mem = m; return R(vkBindBufferMemory)(d, b, m, o); }
static VKAPI_ATTR VkResult VKAPI_CALL CreateB(VkDevice d, const VkBufferCreateInfo *c, const VkAllocationCallbacks *a, VkBuffer *o) { VkBufferCreateInfo b = *c; bool v = b.usage & VK_BUFFER_USAGE_VIDEO_ENCODE_DST_BIT_KHR; if (v) { b.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT; b.pNext = nullptr; } auto r = R(vkCreateBuffer)(d, &b, a, o); if (v) bs_buf = *o; return r; }
static VKAPI_ATTR void VKAPI_CALL Encode(VkCommandBuffer c, const VkVideoEncodeInfoKHR *e)
{
	std::lock_guard<std::recursive_mutex> l(mx); auto h = (const VkVideoEncodeH265PictureInfoKHR *)e->pNext; Pic &p = pics[cur_q];
	const uint32_t w = e->srcPictureResource.codedExtent.width, hh = e->srcPictureResource.codedExtent.height; VkImage im = views[e->srcPictureResource.imageViewBinding]; auto &i = imgs[im];
	if (quality_now != sps_now.quality) BAD("quality level %u with parameters for %u", quality_now, sps_now.quality);
	if (w != sps_now.w || hh != sps_now.h) BAD("picture %ux%u, stream %ux%u", w, hh, sps_now.w, sps_now.h);
	if (i.e.width < w || i.e.height < hh) BAD("source %ux%u smaller than %ux%u", i.e.width, i.e.height, w, hh);
	if (e->dstBufferOffset % 256 || e->dstBufferRange % 8) BAD("offset %llu range %llu", (unsigned long long)e->dstBufferOffset, (unsigned long long)e->dstBufferRange);
	if (e->dstBufferOffset + e->dstBufferRange > (cur_q + 1) * 4194304ull || e->dstBufferOffset < cur_q * 4194304ull) BAD("writes outside its slot");
	slot(e->pSetupReferenceSlot, "setup"); for (uint32_t k = 0; k < e->referenceSlotCount; k++) slot(&e->pReferenceSlots[k], "ref");
	const uint32_t cw = (w + 63) / 64, ch = (hh + 63) / 64, per = (cw * ch + 3) / 4; if (h->naluSliceSegmentEntryCount != 4) BAD("slices %u", h->naluSliceSegmentEntryCount);
	for (uint32_t k = 0; k < h->naluSliceSegmentEntryCount; k++) if (h->pNaluSliceSegmentEntries[k].pStdSliceSegmentHeader->slice_segment_address != k * per) BAD("slice %u at %u, expected %u", k, h->pNaluSliceSegmentEntries[k].pStdSliceSegmentHeader->slice_segment_address, k * per);
	if (!p.b || p.w != w || p.h != hh) {
		VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, w * hh * 3ull, VK_BUFFER_USAGE_TRANSFER_DST_BIT}; R(vkCreateBuffer)(D, &b, nullptr, &p.b); VkMemoryRequirements mr; R(vkGetBufferMemoryRequirements)(D, p.b, &mr); VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, mr.size, 0}; R(vkAllocateMemory)(D, &a, nullptr, &p.m); R(vkBindBufferMemory)(D, p.b, p.m, 0); R(vkMapMemory)(D, p.m, 0, VK_WHOLE_SIZE, 0, (void **)&p.p);
	}
	p.w = w; p.h = hh; p.pw = sps_now.w; p.ph = sps_now.h; p.crop = sps_now.crop; p.off = e->dstBufferOffset; p.range = e->dstBufferRange; p.idr = h->pStdPictureInfo->flags.IrapPicFlag;
	VkBufferImageCopy rg[2] = {{0, 0, 0, {VK_IMAGE_ASPECT_PLANE_0_BIT, 0, 0, 1}, {}, {w, hh, 1}}, {w * hh * 2ull, 0, 0, {VK_IMAGE_ASPECT_PLANE_1_BIT, 0, 0, 1}, {}, {w / 2, hh / 2, 1}}}; R(vkCmdCopyImageToBuffer)(c, im, VK_IMAGE_LAYOUT_GENERAL, p.b, 2, rg);
	VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT}; R(vkCmdPipelineBarrier)(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
}
static VKAPI_ATTR VkResult VKAPI_CALL QPRes(VkDevice d_, VkQueryPool qp, uint32_t f, uint32_t cnt, size_t sz, void *o, VkDeviceSize st, VkQueryResultFlags fl)
{
	if (qp != (VkQueryPool)0x5150) return R(vkGetQueryPoolResults)(d_, qp, f, cnt, sz, o, st, fl);
	std::lock_guard<std::recursive_mutex> l(mx); Pic &p = pics[f]; const uint32_t off = env("FAKE_OFFSET"), text = 60000 + n_pic, n = text + (rc_now[0] == VK_VIDEO_ENCODE_RATE_CONTROL_MODE_CBR_BIT_KHR && !p.idr ? 90001 + n_pic : 0); uint32_t *v = (uint32_t *)o; v[0] = off; v[1] = n; v[2] = 1;
	if (bs) { uint8_t *q = bs + p.off + off; memset(q, 0x55, n); const uint8_t s[] = {0, 0, 0, 1, (uint8_t)(p.idr ? 38 : 2), 1}; for (int i = 0; i < 4; i++) memcpy(q + i * 15000, s, 6);
		if (n > text) { const uint8_t fd[] = {0, 0, 0, 1, 38 << 1, 1}; memcpy(q + text, fd, 6); memset(q + text + 6, 0xFF, n - text - 7); q[n - 1] = 0x80; } }   // filler, as constant bitrate brings
	const char *d = getenv("OUT"); if (d && n_pic < 40) { std::string b = std::string(d) + "/pic" + std::to_string(n_pic); FILE *y = fopen((b + ".yuv").c_str(), "wb"); fwrite(p.p, 1, p.w * p.h * 3ull, y); fclose(y); y = fopen((b + ".txt").c_str(), "w"); fprintf(y, "%u %u %u\n", p.w, p.h, p.crop); fclose(y); }
	n_pic++; return VK_SUCCESS;
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL gdpa(VkDevice d, const char *n);
static PFN_vkVoidFunction mine(const char *n)
{
#define M(a, b) {#a, (void *)b}
	static const std::map<std::string, void *> m = {M(vkCreateInstance, CreateInstance), M(vkCreateDevice, CreateDevice), M(vkGetPhysicalDeviceVideoCapabilitiesKHR, Caps), M(vkCreateImage, CreateImage), M(vkCreateImageView, CreateView), M(vkDestroyImageView, DestroyView), M(vkCmdPipelineBarrier2, Barrier2),
		M(vkCreateVideoSessionKHR, CreateSession), M(vkDestroyVideoSessionKHR, DestroySession), M(vkCreateVideoSessionParametersKHR, CreateParams), M(vkDestroyVideoSessionParametersKHR, DestroyParams), M(vkGetEncodedVideoSessionParametersKHR, GetParams), M(vkCreateQueryPool, CreateQP), M(vkDestroyQueryPool, DestroyQP),
		M(vkResetQueryPool, ResetQP), M(vkGetQueryPoolResults, QPRes), M(vkCmdBeginQuery, BeginQ), M(vkCmdEndQuery, EndQ), M(vkCmdBeginVideoCodingKHR, BeginV), M(vkCmdControlVideoCodingKHR, ControlV), M(vkCmdEndVideoCodingKHR, EndV), M(vkCmdEncodeVideoKHR, Encode), M(vkMapMemory, Map), M(vkBindBufferMemory, BindB), M(vkCreateBuffer, CreateB), M(vkGetDeviceProcAddr, gdpa)};
	auto i = m.find(n); return i == m.end() ? nullptr : (PFN_vkVoidFunction)i->second;
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL gdpa(VkDevice d, const char *n) { if (auto p = mine(n)) return p; return R(vkGetDeviceProcAddr)(d, n); }
extern "C" __attribute__((visibility("default"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance i, const char *n) { if (!strcmp(n, "vkGetInstanceProcAddr")) return (PFN_vkVoidFunction)vkGetInstanceProcAddr; if (auto p = mine(n)) return p; return gipa()(i, n); }
