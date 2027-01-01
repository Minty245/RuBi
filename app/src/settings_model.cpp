// RuBi app - settings.txt, the driver's log, Steam Link's latency captures. See settings_model.h.
// SPDX-License-Identifier: MIT
#include "settings_model.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <numeric>
#include <set>
#include <sstream>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#endif

namespace fs = std::filesystem;

namespace rubi {

namespace {

// The driver's settings (pc/driver/rubi.cpp) with its defaults, in the order the file is written.
struct Def { const char *key; double value; const char *comment; };
const Def kDefaults[] = {
    {"mode", 4, "off | 422 | 444f (4:4:4 Foveated, the default) | 444"},
    {"codec", 0, "hevc | av1 (AV1 needs an RTX 40 series card or newer; next stream start)"},
    {"luma_adjust", 1, "4:2:2 only: corrects brightness for the headset's colour reconstruction"},
    {"colour_qp", 0, "quality offset for the packed colour (-10..20; positive = fewer bits for colour)"},
    {"multiplier", 1, "Steam Link's bitrate x this, 0.5..2.0 (live; above 1.0 can cause retransmits)"},
    {"rate_control", 0, "vbr (Steam Link's own) | cbr (constant bitrate; live)"},
    {"adaptive", 0, "RuBi's own adaptive quantisation (live)"},
    {"adaptive_strength", 1, "0.2..3"},
    {"two_pass", 0, "NVENC two-pass (next stream start; adds encode time)"},
    {"aq", 0, "NVENC spatial AQ (next stream start; adds encode time)"},
    {"aq_strength", 0, "1..15, 0 = NVENC's default"},
    {"faster_recovery", 0, "Steam Link's pacing recovers 4x faster after a hitch (live, in memory)"},
    {"no_slow_reset", 0, "no encoder reset when a frame takes over 10 ms to hand over (live, in memory)"},
    {"preset", 0, "NVENC preset 1..7 instead of Steam Link's own (P2); 0 = Steam Link's (next stream start)"},
    {"gpu_priority", 0, "GPU priority of Steam Link's video work, -7..7; 0 = leave it (live)"},
};

bool read_text(const fs::path &p, std::string *out, size_t tail = 0)
{
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    if (tail) {
        f.seekg(0, std::ios::end);
        std::streamoff n = f.tellg();
        if (n > (std::streamoff)tail) f.seekg(n - (std::streamoff)tail);
        else f.seekg(0);
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    *out = ss.str();
    return true;
}

bool replace_file(const fs::path &tmp, const fs::path &dst)
{
#ifdef _WIN32
    return MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    std::error_code ec;
    fs::rename(tmp, dst, ec);
    return !ec;
#endif
}

std::string trim(std::string s)
{
    while (!s.empty() && (s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t')) a++;
    return s.substr(a);
}

// the driver's own parsing of text values (rubi.cpp, load_settings)
double parse_value(const std::string &k, const std::string &v)
{
    if (k == "mode") {
        if (!strncmp(v.c_str(), "444f", 4) || !strncmp(v.c_str(), "444F", 4)) return 4;
        if (!strncmp(v.c_str(), "444", 3)) return 3;
        if (!strncmp(v.c_str(), "off", 3)) return -1;
        return 1;
    }
    if (k == "codec") return !strncmp(v.c_str(), "av1", 3) || !strncmp(v.c_str(), "AV1", 3) ? 1 : 0;
    if (k == "rate_control") return !strncmp(v.c_str(), "cbr", 3) || !strncmp(v.c_str(), "CBR", 3) ? 1 : 0;
    if (k == "preset") {
        int n = atoi(v.c_str() + (v[0] == 'p' || v[0] == 'P'));
        return n >= 1 && n <= 7 ? n : 0;
    }
    return atof(v.c_str());
}

std::string value_text(const std::string &k, double v)
{
    if (k == "mode") return v >= 3.5 ? "444f" : v >= 2.5 ? "444" : v < 0 ? "off" : "422";
    if (k == "codec") return v > 0.5 ? "av1" : "hevc";
    if (k == "rate_control") return v > 0.5 ? "cbr" : "vbr";
    char b[32];
    if (std::fabs(v - std::round(v)) < 1e-6) snprintf(b, sizeof(b), "%.0f", v);
    else snprintf(b, sizeof(b), "%.2f", v);
    return b;
}

} // namespace

double now_seconds()
{
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

fs::path data_dir()
{
    fs::path d;
#ifdef _WIN32
    wchar_t base[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE, nullptr, 0, base)))
        d = fs::path(base) / L"RuBi";
    else
        d = fs::temp_directory_path() / L"RuBi";
#else
    const char *env = getenv("RUBI_DATA_DIR");
    d = env ? fs::path(env) : fs::current_path() / "data";
#endif
    std::error_code ec;
    fs::create_directories(d / "logs", ec);
    return d;
}

// ---- settings.txt ----

Settings::Settings(fs::path dir) : dir_(std::move(dir)), path_(dir_ / "settings.txt")
{
    for (const Def &d : kDefaults) {
        defaults_[d.key] = d.value;
        order_.push_back(d.key);
    }
    vals_ = defaults_;
    load();   // a missing file = the driver's defaults; it is only written once something changes
}

bool Settings::exists() const
{
    std::error_code ec;
    return fs::exists(path_, ec);
}

bool Settings::load()
{
    std::error_code ec;
    auto mt = fs::last_write_time(path_, ec);
    if (ec) return false;
    std::string txt;
    if (!read_text(path_, &txt)) return false;
    std::map<std::string, double> v = defaults_;
    std::vector<std::pair<std::string, std::string>> unk;
    std::istringstream in(txt);
    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trim(line.substr(0, eq)), val = trim(line.substr(eq + 1));
        size_t hash = val.find('#');
        if (hash != std::string::npos) val = trim(val.substr(0, hash));
        if (k == "color_qp") k = "colour_qp";   // the driver accepts both spellings
        if (defaults_.count(k)) v[k] = parse_value(k, val);
        else unk.emplace_back(k, val);
    }
    vals_ = v;
    unknown_ = unk;
    mtime_ = mt;
    have_mtime_ = true;
    error_.clear();
    return true;
}

bool Settings::poll()
{
    if (dirty_) return false;
    std::error_code ec;
    auto mt = fs::last_write_time(path_, ec);
    if (ec) {
        if (have_mtime_) { have_mtime_ = false; auto before = vals_; vals_ = defaults_; return before != vals_; }
        return false;
    }
    if (have_mtime_ && mt == mtime_) return false;
    auto before = vals_;
    load();
    return before != vals_;
}

double Settings::get(const std::string &key) const
{
    auto it = vals_.find(key);
    return it != vals_.end() ? it->second : def(key);
}

double Settings::def(const std::string &key) const
{
    auto it = defaults_.find(key);
    return it != defaults_.end() ? it->second : 0.0;
}

void Settings::set(const std::string &key, double v)
{
    auto it = vals_.find(key);
    if (it != vals_.end() && std::fabs(it->second - v) < 1e-9) return;
    vals_[key] = v;
    if (!dirty_) dirty_since_ = now_seconds();
    dirty_ = true;
}

void Settings::reset(const std::vector<std::string> &keys)
{
    for (auto &k : keys) set(k, def(k));
}

void Settings::reset_all()
{
    for (auto &k : order_) set(k, def(k));
}

bool Settings::flush(double now_s, double delay_s)
{
    if (!dirty_ || now_s - dirty_since_ < delay_s) return true;
    return write();
}

bool Settings::write()
{
    std::string out = "# RuBi settings, read by the driver about once a second.\n"
                      "# Written by the RuBi app; editing by hand works too.\n";
    for (const Def &d : kDefaults) {
        out += std::string("\n# ") + d.comment + "\n";
        out += std::string(d.key) + "=" + value_text(d.key, get(d.key)) + "\n";
    }
    if (!unknown_.empty()) {
        out += "\n# other settings (kept as they were)\n";
        for (auto &kv : unknown_) out += kv.first + "=" + kv.second + "\n";
    }
    std::error_code ec;
    fs::create_directories(dir_, ec);
    fs::path tmp = path_;
    tmp += ".app.tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) { error_ = "cannot write " + tmp.u8string(); return false; }
        f << out;
        if (!f) { error_ = "cannot write " + tmp.u8string(); return false; }
    }
    if (!replace_file(tmp, path_)) { error_ = "cannot replace " + path_.u8string(); return false; }
    dirty_ = false;
    error_.clear();
    mtime_ = fs::last_write_time(path_, ec);
    have_mtime_ = !ec;
    return true;
}

// ---- the driver's log ----

Status read_status(const fs::path &dir)
{
    std::string txt;
    if (!read_text(dir / "logs" / "rubi.log", &txt, 256 * 1024)) return Status{};
    return parse_log(txt);
}

// Log lines that mean something went wrong. until: 'd' the driver loads again (SteamVR restarted), 's' the next stream,
// 'c' the next stream or a picture size that works.
namespace {
struct Sign { const char *text, *id; char until; };
const Sign kSigns[] = {
    {"Steam Link Pyrowave is loaded", "pyrowave", 'd'},
    {"rubi_off (or slfc_off) present", "switched_off", 'd'},
    {"NVENC function list version", "unknown_version", 'd'},
    {"INCOMPLETE, inactive", "unknown_version", 'd'},
    {"patched imports CreateInstance=0 GetProcAddress=0", "unknown_version", 'd'},
    {"] back to Steam Link's own", "stream_lost", 's'},      // only with "FAILED", see below
    {"Steam Link's own encode", "stream_lost", 's'},
    {"was REMOVED", "stream_lost", 's'},
    {"AV1 stopped while streaming", "av1_stopped", 's'},
    {"AV1 not used for this stream", "av1_off", 's'},
    {"8-bit NV12 input", "needs_10bit", 's'},
    {"full colour is HEVC only", "needs_hevc", 's'},
    {"late: no full colour until", "late", 's'},
    {"the headset can't decode this picture size", "headset_decode", 'c'},
    {"the headset couldn't decode it packed", "headset_decode", 'c'},
    {"stock picture at this size", "encoder_refused", 'c'},
    {"plain 4:2:0 at this size", "encoder_refused", 'c'},
    {"could not build the packed picture", "colour_failed", 's'},
    {"EncodePicture (packed", "colour_failed", 's'},
    {"NOT aligned", "colour_failed", 'c'},
    {"NVENC refused the bitrate", "multiplier_refused", 's'},
    {"NVENC refused constant bitrate", "cbr_refused", 's'},
    {"NVENC refused our preset", "options_refused", 's'},
    {"two-pass / AQ: Steam Link gave no encoder config", "options_refused", 's'},
    {"adaptive quantisation:", "aq_off", 'd'},               // only with " - off"
    {"refused by Windows", "priority_refused", 'd'},
    {"] packed reconfigure", "", 0},                         // it tries again; the lines after it say how that went
    {"] reconfigure refused: ", "", 0}, {"] encode failed: ", "", 0},   // the GPU device's state, when it's fine
};
const Sign *find_sign(const char *l)
{
    for (const Sign &k : kSigns) {
        if (!strstr(l, k.text)) continue;
        if (!strcmp(k.text, "] back to Steam Link's own") && !strstr(l, "FAILED")) return nullptr;
        if (!strcmp(k.id, "aq_off") && !strstr(l, " - off")) continue;
        return *k.id ? &k : nullptr;
    }
    static const Sign pacing{"", "pacing_failed", 'd'}, other{"", "other", 's'};
    if (strstr(l, "[vrlink patch] ")) return strstr(l, " - left ") ? &pacing : nullptr;
    for (const char *w : {"failed", "refused", "staying out", "not hooking"})
        if (strstr(l, w)) return &other;
    return nullptr;
}

// The Frame's decoder (kFrameMaxHeight, kFrameMaxPixels and packed_height in the driver)
int packed_h(int h, int mode) { return mode == 3 ? 2 * h : mode == 4 ? h + h / 2 : (h + h / 3 + 15) / 16 * 16; }
} // namespace

int mode_at(int m, int w, int h)
{
    if (m < 0) return -1;
    auto fits = [&](int mode) { return packed_h(h, mode) <= 8192 && (long long)w * packed_h(h, mode) <= 1536ll * 6144; };
    if (m == 4 && (h != 4 * w || w % 64 || !fits(4))) m = 3;
    if (m == 3 && (!fits(3) || w % 64 || h % 64)) m = 1;
    return fits(m) ? m : -1;
}

int mode_max_width(int mode)
{
    int best = 0;
    for (int w = 64; w <= 2048; w += 64)
        if (mode_at(mode, w, 4 * w) == mode) best = w;
    return best;
}

Status parse_log(const std::string &txt)
{
    Status s;
    s.log_found = true;
    // Only the newest SteamVR session: from the last "driver ... loaded" line on.
    size_t start = txt.rfind("[RuBi] RuBi driver ");
    if (start != std::string::npos) start = txt.rfind('\n', start), start = start == std::string::npos ? 0 : start + 1;
    else start = 0;
    std::istringstream in(txt.substr(start));
    std::string line;
    bool open = false;
    std::map<std::string, bool> pacing;
    std::map<std::string, char> until;
    std::deque<int> recent;      // the last two minutes, one number per 10 s: 1 = lowered target, 2 = each restart
    int restarts_seen = -1, av1_good = 0;
    bool skip_window = true;
    auto clear = [&](const char *which) {
        for (auto it = until.begin(); it != until.end();)
            if (strchr(which, it->second)) { s.problems.erase(it->first); it = until.erase(it); } else ++it;
    };
    auto new_link = [&] { s.link_dips = s.link_restarts = 0; s.link_struggling = false; recent.clear(); skip_window = true; };
    double pending_mult = 1;
    bool in_settings = false;
    while (std::getline(in, line)) {
        line = trim(line);
        const char *l = line.c_str();
        const char *m;
        unsigned a, b, c, d;
        if ((m = strstr(l, "RuBi driver "))) {
            char v[32] = {0};
            if (sscanf(m, "RuBi driver %31s", v) == 1) s.driver_version = v;
            s = Status{true, false, s.driver_version};
            pacing.clear();
            until.clear();
            new_link();
            restarts_seen = -1;
            open = false;
        } else if ((m = strstr(l, " packed (")) && strstr(l, "frames,")) {
            const char *e = strchr(m + 9, ')');
            if (e) s.mode = std::string(m + 9, e);
            const char *q = strstr(l, "avg ");
            double avg = -1, mx = -1;
            if (q && sscanf(q, "avg %lf ms max %lf", &avg, &mx) >= 1) { s.our_ms = avg; s.our_max_ms = mx; }
            open = true;
        } else if ((m = strstr(l, "[RuBi] reconfigure ")) && sscanf(m, "[RuBi] reconfigure %ux%u -> %ux%u", &a, &b, &c, &d) == 4) {
            s.width = (int)a; s.height = (int)b; s.packed_height = (int)d;
            open = true;
            const char *e = strstr(m, ", ");
            if (e) s.mode = e + 2;
            if (!strstr(l, "off (no full colour mode")) clear("c");
        } else if (strstr(l, "[RuBi] Steam Link's encoder: ")) {
            open = true;
            s.av1 = false;      // a new stream; "AV1 is live" follows if it is one
            s.av1_problem.clear();
            clear("cs");
            restarts_seen = -1;
            av1_good = 0;
            s.headset_works = false;
            skip_window = true;
        } else if (strstr(l, "[RuBi] this stream will be AV1")) {
            s.av1_problem.clear();
        } else if ((m = strstr(l, "[RuBi] this stream's options: "))) {
            char codec[16] = {0};
            if (sscanf(m, "[RuBi] this stream's options: codec=%15s preset=%d two_pass=%d aq=%d aq_strength=%d", codec, &s.o_preset,
                       &s.o_two_pass, &s.o_aq, &s.o_aq_strength) == 5) {
                s.o_av1 = !strcmp(codec, "av1");
                s.options_known = true;
            }
        } else if (strstr(l, "[RuBi] HEVC: ")) {   // the summaries every 10 s: also right when the start has scrolled away
            s.av1 = false;
        } else if (strstr(l, "[RuBi] AV1 is live") || strstr(l, "[RuBi] AV1: ")) {
            s.av1 = true;
        } else if ((m = strstr(l, "[RuBi] AV1 not used for this stream: "))) {
            s.av1 = false;
            s.av1_problem = m + strlen("[RuBi] AV1 not used for this stream: ");
        } else if (strstr(l, "[RuBi] encoder destroyed")) {
            open = false;
        } else if (strstr(l, "Steam Link Pyrowave is loaded in SteamVR")) {
            s.pyrowave_conflict = true;
        } else if (strstr(l, "adaptive quantisation ready")) {
            s.adaptive_ready = true;
        } else if ((m = strstr(l, "[vrlink patch] "))) {
            const char *e = strchr(m + 15, ':');
            if (e) pacing[std::string(m + 15, e)] = !strcmp(e, ": on");
        }
        // the multiplier in force: settings are logged as a block, and without a line for it when it's 1.0x
        if (strstr(l, "[RuBi] settings")) { in_settings = true; pending_mult = 1; }
        else if (in_settings && (m = strstr(l, "  bitrate multiplier "))) sscanf(m, "  bitrate multiplier %lfx", &pending_mult);
        else if (in_settings && !strstr(l, "[RuBi]   ")) in_settings = false;
        if (strstr(l, "[RuBi] bitrate ") && (m = strstr(l, "(set "))) sscanf(m, "(set %lfx)", &pending_mult);   // the block has scrolled away
        if (!in_settings && std::fabs(pending_mult - s.multiplier) > 1e-3) { s.multiplier = pending_mult; new_link(); }
        if ((m = strstr(l, ", Steam Link's target "))) {
            double lo, hi;
            int n;
            if (sscanf(m, ", Steam Link's target %lf-%lf Mbps, %d restarts", &lo, &hi, &n) == 3) {
                const int more = restarts_seen < 0 ? n : std::max(0, n - restarts_seen);
                restarts_seen = n;
                av1_good = strstr(l, "[RuBi] AV1: ") && !more ? av1_good + 1 : 0;
                s.headset_works = av1_good >= 3;
                if (!skip_window) {     // the first one after a change is a mix of before and after
                    const bool dip = lo < 0.9 * hi;
                    s.link_dips += dip;
                    s.link_restarts += more;
                    recent.push_back(dip + 2 * more);
                    if (recent.size() > 12) recent.pop_front();
                    if (std::accumulate(recent.begin(), recent.end(), 0) >= 4) s.link_struggling = true;
                }
                skip_window = false;
            }
        }
        if (const Sign *k = find_sign(l)) {
            const char *t = strstr(l, "] ");  // the line is "hh:mm:ss.mmm [RuBi] ..."
            s.problems[k->id] = trim(t ? t + 2 : l);
            until[k->id] = k->until;
        }
    }
    for (auto &kv : pacing) s.pacing_on += kv.second;
    // the app also checks that SteamVR is running: a crash leaves no "encoder destroyed" line
    s.live = open;
    return s;
}

// ---- the headset part ----

HeadsetState read_headset_state(const fs::path &dir)
{
    HeadsetState s;
    std::string txt;
    if (!read_text(dir / "headset.txt", &txt)) return s;
    std::istringstream in(txt);
    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "version") s.version = v;
        else if (k == "when") s.when = v;
        else if (k == "removed") s.removed = v == "1";
        else if (k == "restart") s.needs_restart = v == "1";
    }
    return s;
}

std::string bundled_headset_version(const fs::path &install_dir)
{
    std::error_code ec;
    std::string best;
    for (auto it = fs::directory_iterator(install_dir / "frame", ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::string n = it->path().filename().u8string();
        const std::string pre = "SteamLinkPyrowave-Frame-", suf = ".tar.gz";
        if (n.size() > pre.size() + suf.size() && n.compare(0, pre.size(), pre) == 0 &&
            n.compare(n.size() - suf.size(), suf.size(), suf) == 0) {
            std::string v = n.substr(pre.size(), n.size() - pre.size() - suf.size());
            if (v > best) best = v;
        }
    }
    return best;
}

// ---- Steam Link's latency captures (from the Steam Link Pyrowave app) ----

fs::path steam_logs_dir()
{
    if (const char *env = getenv("RUBI_STEAM_LOGS")) return fs::path(env);
#ifdef _WIN32
    wchar_t buf[MAX_PATH];
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS)
        return fs::path(buf) / L"logs";
    return fs::path(L"C:\\Program Files (x86)\\Steam\\logs");
#else
    return fs::path();
#endif
}

namespace {
double median(std::vector<double> v)
{
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
}

bool parse_capture(const fs::path &p, LatencyCapture *out)
{
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::string line;
    if (!std::getline(f, line)) return false;
    auto split = [](const std::string &l) {
        std::vector<std::string> c;
        size_t a = 0;
        for (;;) {
            size_t b = l.find(',', a);
            std::string x = l.substr(a, b == std::string::npos ? std::string::npos : b - a);
            while (!x.empty() && (x.back() == '\r' || x.back() == ' ')) x.pop_back();
            c.push_back(x);
            if (b == std::string::npos) break;
            a = b + 1;
        }
        return c;
    };
    std::vector<std::string> head = split(line);
    auto col = [&](const char *name) {
        for (size_t i = 0; i < head.size(); ++i)
            if (head[i] == name) return (int)i;
        return -1;
    };
    const int c_wgp = col("WGP Release"), c_send_end = col("Send End"), c_recv = col("Receive"),
              c_dec0 = col("Decode Start"), c_dec1 = col("Decode End"), c_ill = col("Submit Illumination");
    if (c_wgp < 0 || c_send_end < 0 || c_recv < 0 || c_dec0 < 0 || c_dec1 < 0 || c_ill < 0) return false;
    const int need = std::max({c_wgp, c_send_end, c_recv, c_dec0, c_dec1, c_ill});
    struct R { double wgp, send_end, recv, dec0, dec1, ill; };
    std::vector<R> rows;
    while (std::getline(f, line) && rows.size() < 200000) {
        std::vector<std::string> c = split(line);
        if ((int)c.size() <= need) continue;
        R r{atof(c[c_wgp].c_str()), atof(c[c_send_end].c_str()), atof(c[c_recv].c_str()), atof(c[c_dec0].c_str()),
            atof(c[c_dec1].c_str()), atof(c[c_ill].c_str())};
        if (r.wgp <= 0 || r.recv <= 0 || r.dec1 <= 0 || r.ill <= 0) continue;
        if (!(r.wgp <= r.send_end && r.send_end <= r.recv && r.dec0 <= r.dec1 && r.dec1 <= r.ill)) continue;
        if (r.ill - r.wgp > 500000) continue;
        rows.push_back(r);
    }
    if (rows.size() < 60) return false;
    std::vector<double> tot, pc, net, dec, disp, done;
    for (size_t i = rows.size() / 2; i < rows.size(); ++i) {
        const R &r = rows[i];
        tot.push_back((r.ill - r.wgp) / 1000.0);
        pc.push_back((r.send_end - r.wgp) / 1000.0);
        net.push_back((r.recv - r.send_end) / 1000.0);
        dec.push_back((r.dec1 - r.dec0) / 1000.0);
        disp.push_back((r.ill - r.dec1) / 1000.0);
        done.push_back((r.dec1 - r.wgp) / 1000.0);
    }
    out->frames = (int)tot.size();
    out->total_ms = median(tot);
    out->pc_ms = median(pc);
    out->net_ms = median(net);
    out->decode_ms = median(dec);
    out->display_ms = median(disp);
    out->decoded_ms = median(done);
    out->valid = true;
    return true;
}
} // namespace

const LatencyCapture &read_latest_capture(const fs::path &logs_dir, LatencyCapture &cache)
{
    std::error_code ec;
    if (logs_dir.empty() || !fs::is_directory(logs_dir, ec)) return cache;
    std::string newest;
    for (auto it = fs::directory_iterator(logs_dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::string n = it->path().filename().u8string();
        if (n.size() == 35 && n.compare(0, 12, "vrlink_aftm_") == 0 && n.compare(31, 4, ".csv") == 0 && n > newest) newest = n;
    }
    if (newest.empty() || newest == cache.file) return cache;
    LatencyCapture c;
    c.file = newest;
    c.when = newest.substr(23, 2) + ":" + newest.substr(26, 2);
    if (!parse_capture(logs_dir / newest, &c)) c.valid = false;
    if (c.valid || !cache.valid) cache = c;
    else cache.file = newest;
    return cache;
}

} // namespace rubi
