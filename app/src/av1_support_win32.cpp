// RuBi app - see av1_support.h.
// SPDX-License-Identifier: MIT
#include "av1_support.h"

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include "../../pc/third_party/nvenc12/nvEncodeAPI.h"

#include <cstring>
#include <vector>

namespace rubi {
namespace {
// One graphics card. Only a complete list of codecs without AV1 counts as "no"; every error is "unknown", so a card is
// never ruled out because something else went wrong (no free encoder session, for example).
Av1 ask(const NV_ENCODE_API_FUNCTION_LIST &api, ID3D11Device *dev)
{
    NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS op = {};
    op.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
    op.deviceType = NV_ENC_DEVICE_TYPE_DIRECTX;
    op.device = dev;
    op.apiVersion = NVENCAPI_VERSION;
    void *enc = nullptr;
    Av1 r = Av1::Unknown;
    if (api.nvEncOpenEncodeSessionEx(&op, &enc) == NV_ENC_SUCCESS && enc) {
        uint32_t n = 0, got = 0;
        if (api.nvEncGetEncodeGUIDCount(enc, &n) == NV_ENC_SUCCESS && n) {
            std::vector<GUID> g(n);
            if (api.nvEncGetEncodeGUIDs(enc, g.data(), n, &got) == NV_ENC_SUCCESS && got) {
                r = Av1::No;
                for (uint32_t i = 0; i < got && i < n; ++i)
                    if (!memcmp(&g[i], &NV_ENC_CODEC_AV1_GUID, sizeof(GUID))) r = Av1::Yes;
            }
        }
    }
    if (enc) api.nvEncDestroyEncoder(enc);
    return r;
}
}   // namespace

Av1 av1_support()
{
    IDXGIFactory1 *f = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&f)))) return Av1::Unknown;
    std::vector<IDXGIAdapter1 *> cards;
    IDXGIAdapter1 *a = nullptr;
    bool any = false;
    for (UINT i = 0; f->EnumAdapters1(i, &a) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 d = {};
        const bool ok = SUCCEEDED(a->GetDesc1(&d));
        any |= ok;
        if (ok && d.VendorId == 0x10de) cards.push_back(a);
        else a->Release();
    }
    Av1 r = any && cards.empty() ? Av1::No : Av1::Unknown;     // no NVIDIA card at all
    if (!cards.empty()) {
        HMODULE m = LoadLibraryExW(L"nvEncodeAPI64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        typedef NVENCSTATUS(NVENCAPI * Max)(uint32_t *);
        typedef NVENCSTATUS(NVENCAPI * Create)(NV_ENCODE_API_FUNCTION_LIST *);
        auto get = [&](const char *n) { return m ? reinterpret_cast<void *>(GetProcAddress(m, n)) : nullptr; };
        const Max max = reinterpret_cast<Max>(get("NvEncodeAPIGetMaxSupportedVersion"));
        const Create create = reinterpret_cast<Create>(get("NvEncodeAPICreateInstance"));
        uint32_t v = 0;
        NV_ENCODE_API_FUNCTION_LIST api = {};
        api.version = NV_ENCODE_API_FUNCTION_LIST_VER;
        if (max && max(&v) == NV_ENC_SUCCESS && v < (12u << 4)) r = Av1::OldDriver;     // AV1 came with NVENC 12.0
        else if (create && create(&api) == NV_ENC_SUCCESS) {
            bool all_no = true;
            for (IDXGIAdapter1 *c : cards) {
                ID3D11Device *dev = nullptr;
                Av1 one = Av1::Unknown;
                if (SUCCEEDED(D3D11CreateDevice(c, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, nullptr))) {
                    one = ask(api, dev);
                    dev->Release();
                }
                if (one == Av1::Yes) { r = Av1::Yes; break; }
                all_no &= one == Av1::No;
            }
            if (r != Av1::Yes && all_no) r = Av1::No;
        }
    }
    for (IDXGIAdapter1 *c : cards) c->Release();
    f->Release();
    return r;
}
}   // namespace rubi
