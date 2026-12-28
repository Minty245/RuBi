// RuBi app - the UI. See ui.h.
// Based on the Steam Link Pyrowave app (same author, MIT).
// SPDX-License-Identifier: MIT
#include "ui.h"

#include <RmlUi/Core.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "settings_model.h"

namespace rubi {

namespace {

// ---- the app's text: assets/text.txt ("key = text" lines, # comments) --------------------------------------------
// Every visible sentence has a key. The built-in English below is the fallback for keys the file doesn't have; the
// file is re-read when it changes, so wording can be edited while the app runs. `rubi_preview --dump-text <file>`
// writes the current text out as a fresh text.txt.
struct Texts {
    std::map<std::string, std::string> m;
    std::filesystem::path path;
    std::filesystem::file_time_type mtime{};
    bool have = false;

    bool load()
    {
        std::error_code ec;
        auto mt = std::filesystem::last_write_time(path, ec);
        if (ec) { bool had = have; m.clear(); have = false; return had; }
        if (have && mt == mtime) return false;
        std::ifstream f(path, std::ios::binary);
        std::map<std::string, std::string> n;
        std::string line;
        bool first = true;
        while (std::getline(f, line)) {
            if (first && line.size() >= 3 && line.compare(0, 3, "\xEF\xBB\xBF") == 0) line.erase(0, 3);   // UTF-8 BOM (Notepad)
            first = false;
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
            size_t a = line.find_first_not_of(" \t");
            if (a == std::string::npos || line[a] == '#') continue;
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = line.substr(a, eq - a), v = line.substr(eq + 1);
            while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
            size_t b = v.find_first_not_of(" \t");
            v = b == std::string::npos ? std::string() : v.substr(b);
            n[k] = v;
        }
        m = std::move(n);
        mtime = mt;
        have = true;
        return true;
    }
};
Texts g_tx;
std::vector<std::pair<std::string, std::string>> g_tx_used;   // key, built-in text, in first-use order: for --dump-text

std::string T(const std::string &key, const std::string &def)
{
    bool seen = false;
    for (auto &kv : g_tx_used) if (kv.first == key) { seen = true; break; }
    if (!seen) g_tx_used.emplace_back(key, def);
    auto it = g_tx.m.find(key);
    return it != g_tx.m.end() ? it->second : def;
}

// Built-in English for the app's other texts (keys of assets/text.txt; settings, modes, cards and pages have their own
// tables below and use the keys setting.<key>.name / .description / .latency, mode.<id>.*, card.<id>.*, page.<id>.*).
const std::pair<const char *, const char *> kText[] = {
    {"mode.444f.label", "4:4:4 Foveated"},
    {"value.auto", "Auto"},
    {"value.steam_links", "Steam Link's"},
    {"value.leave", "Leave"},
    {"value.on", "On"},
    {"value.off", "Off"},
    {"button.default", "Default"},
    {"button.mine", "Mine"},
    {"unit.ms", "ms"},
    {"stat.latency.name", "Stream latency"},
    {"stat.latency.note", "game to decoded, as in the debug graph \xC2\xB7 {time}"},
    {"stat.latency.waiting", "after Steam Link's next timing capture"},
    {"stat.pc.name", "Full colour on the PC"},
    {"stat.pc.note", "of each encode \xC2\xB7 max {max} ms"},
    {"stat.pc.idle", "added to each encode"},
    {"stat.decode.name", "Headset decode"},
    {"stat.decode.note", "incl. the colour rebuild"},
    {"stat.stream.name", "Stream"},
    {"stat.stream.idle", "Steam Link's picture size"},
    {"latency.line", "Steam Link timing capture, {time} (medians): PC {pc} ms \xC2\xB7 network {network} \xC2\xB7 headset " "decode {decode} \xC2\xB7 {decoded} ms game to decoded. Steam Link expects the Frame to show it " "{display} ms after that ({photon} ms game to photon). Compare modes in the same spot."},
    {"warning.no_driver", "The driver hasn't run yet. Start SteamVR with Steam Link: the driver loads with it."},
    {"warning.pyrowave", "Steam Link Pyrowave is also installed and loaded, so RuBi is staying out of the way. " "Use one or the other: disable one of them in SteamVR's Startup / Shutdown > Manage Add-ons."},
    {"notice.driver", "Driver: {message}"},
    {"notice.fallback", "{chosen} doesn't fit this {size} stream, so it's using {live} instead. Lower Steam Link's stream width to get {chosen} back."},
    {"notice.av1", "AV1 isn't in use for this stream, it's HEVC: {reason}"},
    {"value.stock", "Steam Link's normal 4:2:0"},
    {"status.streaming", "Streaming"},
    {"status.not_streaming", "Not streaming"},
    {"status.no_driver", "Driver not started yet"},
    {"status.streaming.note", "Settings apply within a second."},
    {"status.streaming.note_mode", "{mode}. Settings apply within a second."},
    {"status.idle.note", "Settings are saved and apply when a stream starts."},
    {"headset.removed", "Removed from the headset on {when}."},
    {"headset.installed", "Version {version} installed from this PC on {when}."},
    {"headset.not_installed", "Not installed from this PC yet."},
    {"headset.package_missing", "The headset package is missing from this install. Reinstall RuBi."},
    {"headset.update", "This PC has version {bundled}: install it to update the headset."},
    {"headset.current", "This PC has version {bundled}."},
    {"about", "App and driver {version}{driver_note}. Headset part: Steam Link Pyrowave's Frame package {bundled}."},
    {"about.driver_note", " (the driver that last ran was {driver}: restart SteamVR)"}
};
std::string TK(const char *key)
{
    for (auto &kv : kText)
        if (!strcmp(kv.first, key)) return T(key, kv.second);
    return T(key, key);
}

// "{name}" placeholders
std::string fill(std::string s, std::initializer_list<std::pair<const char *, std::string>> vars)
{
    for (auto &v : vars) {
        std::string tag = std::string("{") + v.first + "}";
        for (size_t p = s.find(tag); p != std::string::npos; p = s.find(tag, p + v.second.size())) s.replace(p, tag.size(), v.second);
    }
    return s;
}

enum class Fmt { F2, Int, Signed, Auto0, Preset, Prio, Mul };

struct RowDef {
    const char *key;
    const char *label;
    const char *hint;
    bool toggle;
    float min, max, step;
    Fmt fmt;
};

const RowDef kRows[] = {
    {"codec", "AV1 (experimental)",
     "Sends the stream as AV1 instead of HEVC: a cleaner picture at the same bitrate. Works with every colour mode and RuBi AQ. "
     "Needs an RTX 40 series card or newer, and the headset part from this version (Headset page). Next stream start.", true, 0, 1, 1, Fmt::Int},
    {"luma_adjust", "Luma adjustment",
     "Corrects each pixel's brightness for how the headset rebuilds colour, so saturated edges and thin coloured lines "
     "don't turn dark. Used with 4:2:2; costs no bitrate.", true, 0, 1, 1, Fmt::Int},
    {"colour_qp", "Colour quality offset",
     "Shifts bits between colour and brightness in the packed picture. Positive gives colour fewer bits and brightness "
     "more; negative the other way. 0 is a good start.", false, -10, 20, 1, Fmt::Signed},
    {"multiplier", "Bitrate multiplier",
     "Multiplies Steam Link's own bitrate, with no file patches (the dongle's limit included). It follows Steam Link's target up and down, and after a lost frame it trims back towards 1.0x for a moment. Above 1.0 leaves less room for Steam Link's error correction, so it can cause retransmits, mostly on Wi-Fi: raise it in small steps. Above about 1.5, Steam Link sends more than its own estimate of what the link can carry. Live.", false, 0.5f, 2.0f, 0.05f, Fmt::Mul},
    {"adaptive", "RuBi AQ",
     "Measures detail across the picture on the GPU: flat areas (sky, walls, gradients) get more bits, busy detail "
     "fewer, where artefacts are harder to see. Live, with a full colour mode on (not with Off). Use this or NVENC's "
     "AQ below, not both.", true, 0, 1, 1, Fmt::Int},
    {"adaptive_strength", "Adaptive strength", "How far adaptive quantization moves bits around. 1.0 is the default; try 0.5 to 1.5.",
     false, 0.2f, 3, 0.1f, Fmt::F2},
    {"faster_recovery", "Faster stall recovery",
     "After a hitch, Steam Link's pacing climbs back to full rate about 4x faster. Live; changed in memory, never in "
     "Steam Link's files.", true, 0, 1, 1, Fmt::Int},
    {"no_slow_reset", "No reset on a slow frame",
     "Steam Link restarts its encoder (with a keyframe) when a frame takes over 10 ms to hand to NVENC. This "
     "skips that restart. Live; in memory only.", true, 0, 1, 1, Fmt::Int},
    {"gpu_priority", "GPU priority",
     "The priority of Steam Link's video work on the GPU, so it waits less behind the game. 0 leaves it alone. "
     "Live, with a full colour mode on (not with Off). Windows may refuse values above 0 (the log says so).", false, -7, 7, 1, Fmt::Prio},
    {"preset", "Encoder preset",
     "NVENC speed/quality preset. Steam Link uses P2; P1 is a little faster, higher numbers are slower and sharper. "
     "Next stream start.", false, 0, 7, 1, Fmt::Preset},
    {"two_pass", "Two-pass encoding",
     "A quick quarter-size first look at each frame before encoding it: better bit allocation, but more encode "
     "time (measured with colour Off; likely more with the taller full colour picture). Next stream start.", true, 0, 1, 1, Fmt::Int},
    {"aq", "NVENC AQ",
     "NVENC's own adaptive quantization: much slower than RuBi AQ above (measured in a detailed Half-Life: Alyx "
     "scene). Use one or the other. Next stream start.", true, 0, 1, 1, Fmt::Int},
    {"aq_strength", "NVENC AQ strength", "1 to 15; Auto lets NVENC choose.", false, 0, 15, 1, Fmt::Auto0},
};

// Latency cost shown next to each setting (README "What each setting costs"): level none / low / mild / high / unknown
struct CostDef { const char *key, *level, *text; };
const CostDef kCosts[] = {
    {"codec", "unknown", "Latency: not measured yet"},
    {"luma_adjust", "none", "Latency: none on its own"},
    {"colour_qp", "none", "Latency: none"},
    {"multiplier", "unknown", "Latency: not measured yet; above 1.0 can cause retransmits"},
    {"adaptive", "low", "Latency: low, about +0.1 ms"},
    {"adaptive_strength", "none", "Latency: none on its own"},
    {"faster_recovery", "none", "Latency: none"},
    {"no_slow_reset", "none", "Latency: none"},
    {"two_pass", "mild", "Latency: mild, +0.7 ms encode or more"},
    {"aq", "high", "Latency: high, about +5.5 ms"},
    {"aq_strength", "", ""},
    {"gpu_priority", "unknown", "Latency: not measured yet"},
    {"preset", "unknown", "Latency: not measured yet"},
};
const CostDef *cost_def(const std::string &key)
{
    for (const CostDef &c : kCosts)
        if (key == c.key) return &c;
    return nullptr;
}

const RowDef *row_def(const std::string &key)
{
    for (const RowDef &r : kRows)
        if (key == r.key) return &r;
    return nullptr;
}

struct SectionDef { const char *id, *nav, *title; };
const SectionDef kSections[] = {
    {"picture", "Stream", "Stream"},
    {"headset", "Headset", "Headset part"},
    {"advanced", "Advanced", "Advanced"},
};

struct CardDef {
    const char *id, *section, *title, *sub;
    std::vector<const char *> keys;
};
const std::vector<CardDef> kCards = {
    {"quality", "picture", "Quality", "Optional, all off by default. RuBi AQ is the one to try first: it costs almost no time.",
     {"codec", "multiplier", "adaptive", "two_pass", "aq", "aq_strength"}},
    {"smoothness", "picture", "Smoothness",
     "Optional changes to Steam Link's own pacing, the same ones Steam Link Pyrowave offers, made in memory "
     "while Steam Link runs. If another tool already changes Steam Link's pacing, set these in one place only.",
     {"faster_recovery", "no_slow_reset"}},
    {"colour_tuning", "advanced", "Colour fine tuning", "Live. The defaults are a good place to stay.",
     {"luma_adjust", "colour_qp", "adaptive_strength"}},
    {"encoder", "advanced", "Encoder",
     "Experimental. Steam Link's own encoder settings are already tuned for low latency; most of these trade "
     "latency for quality. Options marked \"next stream start\" need the stream restarted (reconnect the Frame or "
     "restart SteamVR) before they do anything.",
     {"gpu_priority", "preset"}},
};

struct ModeDef { int value; const char *id, *label, *desc; bool rec; const char *cost_level, *cost; };
const ModeDef kModes[] = {
    {-1, "off", "Off",
     "Steam Link's normal 4:2:0 picture. The driver stays loaded and passes every frame through untouched, so "
     "RuBi AQ and GPU priority do nothing either. The pacing switches and encoder options still apply.", false,
     "none", "Latency: none (stock Steam Link)"},
    {1, "422", "4:2:2",
     "Twice the colour detail of a normal stream, everywhere. Streams up to 1280 wide; wider ones stay stock.", false, "mild", "Latency: mild, about +2 ms over Off"},
    {4, "444f", "4:4:4 Foveated",
     "Recommended, and the default. Full colour detail in the sharp area where you look, Steam Link's normal colour "
     "around it. The same colour where it counts as 4:4:4, for less bitrate and headset work. Streams up to 1216 wide; "
     "wider ones use 4:2:2.", true, "mild", "Latency: mild, about +2 ms over Off \xC2\xB7 headset battery about +1.4 W"},
    {3, "444", "4:4:4",
     "Full colour detail everywhere, for the most bitrate and headset work. Streams up to 1024 wide; wider ones use "
     "4:2:2.", false, "mild", "Latency: mild, about +2 ms over Off"},
};

// the driver's log names ("4:4:4 in the gaze insets") in the app's terms
std::string mode_label(const std::string &m)
{
    return m.find("gaze insets") != std::string::npos ? TK("mode.444f.label") : m;
}

std::string fmt(const char *f, double v)
{
    char b[64];
    snprintf(b, sizeof(b), f, v);
    return b;
}

std::string format_value(Fmt f, double v)
{
    switch (f) {
    case Fmt::F2: return fmt("%.2f", v);
    case Fmt::Int: return fmt("%.0f", v);
    case Fmt::Signed: return v == 0 ? std::string("0") : fmt("%+.0f", v);
    case Fmt::Auto0: return v <= 0 ? TK("value.auto") : fmt("%.0f", v);
    case Fmt::Preset: return v <= 0 ? TK("value.steam_links") : fmt("P%.0f", v);
    case Fmt::Prio: return v == 0 ? TK("value.leave") : fmt("%+.0f", v);
    case Fmt::Mul: return fmt("%.2fx", v);
    }
    return fmt("%g", v);
}

struct Row {
    Rml::String key, label, hint, display, btn, btnl, cost, costc;
    bool slider = true, on = false;
    float min = 0, max = 1, step = 0.1f, value = 0, pct = 0, pos = 0;
};
struct Card {
    Rml::String title, sub;
    std::vector<Row> rows;
};
struct Item {
    Rml::String id, label;
    bool on = false, rec = false;
};
struct Stat {
    Rml::String label, value, unit, note;
    bool accent = false;
};

} // namespace

struct App::Impl {
    Rml::Context *ctx;
    PlatformHooks hooks;
    std::filesystem::path dir;
    Settings settings;
    Status status;
    HeadsetState headset;
    LatencyCapture capture;
    std::filesystem::path steam_logs = steam_logs_dir();
    std::string bundled;
    double next_status = 0, next_poll = 0;
    bool in_update = false, visible_change = true, vr_up = true;
    Rml::ElementDocument *doc = nullptr;
    Rml::DataModelHandle model;
    std::map<std::string, double> mine;
    struct RmlText { Rml::Element *el; std::string key, def; };
    std::vector<RmlText> rml_texts;   // page text in main.rml marked t="key"

    // bound variables
    Rml::String section = "picture", title, footer_title, footer_sub, error, warning, notice, latency_line;
    Rml::String mode_desc, mode_cost, mode_costc, headset_line, headset_sub, about;
    bool streaming = false, can_install = false;
    std::vector<Item> nav, modes;
    std::vector<Card> cards;
    std::vector<Stat> stats;

    Impl(Rml::Context *c, PlatformHooks h) : ctx(c), hooks(std::move(h)), dir(data_dir()), settings(dir) {}

    bool is_def(const std::string &key) const { return std::fabs(settings.get(key) - settings.def(key)) < 1e-4; }

    Row make_row(const char *key)
    {
        Row r;
        const RowDef *d = row_def(key);
        if (!d) return r;
        r.key = d->key;
        const std::string rk = std::string("setting.") + d->key;
        r.label = T(rk + ".name", d->label);
        r.hint = T(rk + ".description", d->hint);
        r.slider = !d->toggle;
        if (const CostDef *c = cost_def(d->key)) { r.cost = c->text[0] ? T(rk + ".latency", c->text) : std::string(); r.costc = c->level; }
        double v = settings.get(d->key);
        if (d->toggle) {
            r.on = v > 0.5;
            r.display = r.on ? TK("value.on") : TK("value.off");
        } else {
            r.min = d->min;
            r.max = d->max;
            r.step = d->step;
            r.value = (float)std::min<double>(std::max<double>(v, d->min), d->max);
            r.pct = 100.f * (r.value - r.min) / (r.max - r.min);
            r.pos = std::round(r.pct * 10.f);
            r.display = format_value(d->fmt, r.value);
        }
        auto it = mine.find(d->key);
        if (!is_def(d->key)) r.btn = "Default", r.btnl = TK("button.default");
        else if (it != mine.end() && std::fabs(it->second - settings.def(d->key)) > 1e-6) r.btn = "Mine", r.btnl = TK("button.mine");
        return r;
    }

    void rebuild()
    {
        nav.clear();
        for (const SectionDef &s : kSections) {
            std::string sk = std::string("page.") + s.id;
            nav.push_back({s.id, T(sk + ".nav", s.nav), section == s.id});
            if (section == s.id) title = T(sk + ".title", s.title);
        }
        double mode = settings.get("mode");
        modes.clear();
        for (const ModeDef &m : kModes) {
            bool on = std::fabs(mode - m.value) < 0.5;
            std::string mk = std::string("mode.") + m.id;
            modes.push_back({m.id, T(mk + ".label", m.label), on, m.rec});
            std::string desc = T(mk + ".description", m.desc), cost = T(mk + ".latency", m.cost);
            if (on) { mode_desc = desc; mode_cost = cost; mode_costc = m.cost_level; }
        }
        cards.clear();
        for (const CardDef &c : kCards) {
            std::string ck = std::string("card.") + c.id;
            std::string ctitle = T(ck + ".title", c.title), csub = T(ck + ".description", c.sub);
            if (section != c.section) continue;
            Card card{ctitle, csub, {}};
            for (const char *k : c.keys) card.rows.push_back(make_row(k));
            cards.push_back(std::move(card));
        }

        const char *dash = "\xE2\x80\x94";
        streaming = status.live && vr_up;
        if (!streaming) status.live = false;   // the stats below follow
        stats.clear();
        const std::string ms = TK("unit.ms");
        stats.push_back({TK("stat.latency.name"), capture.valid ? fmt("%.1f", capture.decoded_ms) : dash,
                         capture.valid ? ms : "",
                         capture.valid ? fill(TK("stat.latency.note"),
                                              {{"time", capture.when}})
                                       : TK("stat.latency.waiting"), true});
        stats.push_back({TK("stat.pc.name"), status.live && status.our_ms >= 0 ? fmt("%.2f", status.our_ms) : dash,
                         status.live && status.our_ms >= 0 ? ms : "",
                         status.live && status.our_max_ms >= 0
                             ? fill(TK("stat.pc.note"), {{"max", fmt("%.1f", status.our_max_ms)}})
                             : TK("stat.pc.idle"), false});
        stats.push_back({TK("stat.decode.name"), capture.valid ? fmt("%.1f", capture.decode_ms) : dash,
                         capture.valid ? ms : "", TK("stat.decode.note"), false});
        stats.push_back({TK("stat.stream.name"),
                         status.width ? fmt("%.0f", status.width) + "\xC3\x97" + fmt("%.0f", status.height) : dash, "",
                         status.live && !status.mode.empty() ? (status.av1 ? "AV1 \xC2\xB7 " : "") + mode_label(status.mode) : TK("stat.stream.idle"),
                         false});
        latency_line = capture.valid
                           ? fill(TK("latency.line"),
                                  {{"time", capture.when}, {"pc", fmt("%.1f", capture.pc_ms)}, {"network", fmt("%.1f", capture.net_ms)},
                                   {"decode", fmt("%.1f", capture.decode_ms)}, {"decoded", fmt("%.1f", capture.decoded_ms)},
                                   {"display", fmt("%.1f", capture.display_ms)}, {"photon", fmt("%.1f", capture.total_ms)}})
                           : std::string();

        // driver state
        warning.clear();
        if (!status.log_found)
            warning = TK("warning.no_driver");
        else if (status.pyrowave_conflict)
            warning = TK("warning.pyrowave");
        notice = status.notice.empty() ? std::string() : fill(TK("notice.driver"), {{"message", status.notice}});
        // 1.0.2: the live mode isn't the chosen one (the stream is too big for it): say so, even when it was handled
        if (notice.empty() && streaming && status.width > 0 && !status.mode.empty()) {
            const std::string &lm = status.mode;
            const int live = lm.find("gaze insets") != std::string::npos ? 4 : lm.rfind("4:4:4", 0) == 0 ? 3
                           : lm.rfind("4:2:2", 0) == 0 ? 1 : lm.rfind("copy", 0) == 0 ? 0 : -1;
            const int chosen = (int)std::lround(settings.get("mode"));
            if (chosen >= 0 && live != chosen) {
                auto label = [](int v) {
                    for (const ModeDef &m : kModes)
                        if (m.value == v) return T(std::string("mode.") + m.id + ".label", m.label);
                    return TK("value.stock");
                };
                notice = fill(TK("notice.fallback"),
                              {{"chosen", label(chosen)}, {"live", live <= 0 ? TK("value.stock") : label(live)},
                               {"size", fmt("%.0f", status.width) + "\xC3\x97" + fmt("%.0f", status.height)}});
            }
        }
        if (notice.empty() && streaming && !status.av1_problem.empty())
            notice = fill(TK("notice.av1"), {{"reason", status.av1_problem}});
        footer_title = streaming ? TK("status.streaming")
                     : status.log_found ? TK("status.not_streaming") : TK("status.no_driver");
        footer_sub = streaming ? (status.mode.empty() ? TK("status.streaming.note")
                                                        : fill(TK("status.streaming.note_mode"),
                                                               {{"mode", mode_label(status.mode)}}))
                                 : TK("status.idle.note");

        // headset part
        can_install = !bundled.empty();
        if (headset.removed)
            headset_line = fill(TK("headset.removed"), {{"when", headset.when}});
        else if (!headset.version.empty())
            headset_line = fill(TK("headset.installed"),
                                {{"version", headset.version}, {"when", headset.when}});
        else
            headset_line = TK("headset.not_installed");
        if (!can_install)
            headset_sub = TK("headset.package_missing");
        else if (!headset.version.empty() && !headset.removed && headset.version != bundled)
            headset_sub = fill(TK("headset.update"), {{"bundled", bundled}});
        else
            headset_sub = fill(TK("headset.current"), {{"bundled", bundled}});
        about = fill(TK("about"),
                     {{"version", hooks.version}, {"bundled", bundled},
                      {"driver_note", status.driver_version.empty() || status.driver_version == hooks.version
                                          ? std::string()
                                          : fill(TK("about.driver_note"),
                                                 {{"driver", status.driver_version}})}});
        error = settings.last_error();
        if (model) model.DirtyAllVariables();
        visible_change = true;
    }

    void on_slide(const std::string &key, double pos)
    {
        if (in_update) return;
        const RowDef *d = row_def(key);
        if (!d) return;
        double raw = d->min + std::min(std::max(pos, 0.0), 1000.0) / 1000.0 * (d->max - d->min);
        double v = d->min + std::round((raw - d->min) / d->step) * d->step;
        v = std::round(v * 1e4) / 1e4;
        if (std::fabs(v - settings.get(key)) < 1e-6) return;
        settings.set(key, v);
        rebuild();
    }

    void on_toggle(const std::string &key)
    {
        settings.set(key, settings.get(key) > 0.5 ? 0.0 : 1.0);
        rebuild();
    }

    void on_rowreset(const std::string &key)
    {
        if (!row_def(key)) return;
        if (!is_def(key)) {
            mine[key] = settings.get(key);
            settings.set(key, settings.def(key));
        } else {
            auto it = mine.find(key);
            if (it != mine.end()) settings.set(key, it->second);
        }
        rebuild();
    }

    void on_mode(const std::string &id)
    {
        for (const ModeDef &m : kModes)
            if (id == m.id) settings.set("mode", m.value);
        rebuild();
    }

    void on_action(const std::string &a)
    {
        std::filesystem::path inst = std::filesystem::u8path(hooks.install_dir);
        if (a == "log" && hooks.open_path) hooks.open_path((dir / "logs" / "rubi.log").u8string());
        else if (a == "logs" && hooks.open_path) hooks.open_path((dir / "logs").u8string());
        else if (a == "file" && hooks.open_path) { settings.flush(now_seconds(), 0); hooks.open_path(settings.path().u8string()); }
        else if (a == "folder" && hooks.open_path) hooks.open_path(dir.u8string());
        else if (a == "frame_folder" && hooks.open_path) hooks.open_path((inst / "frame").u8string());
        else if (a == "steam_logs" && hooks.open_path) hooks.open_path(steam_logs.u8string());
        else if (a == "reset_all") { settings.reset_all(); rebuild(); }
        else if ((a == "install" || a == "uninstall") && hooks.run_headset) hooks.run_headset(a);
    }

    bool build_model()
    {
        Rml::DataModelConstructor c = ctx->CreateDataModel("app");
        if (!c) return false;
        if (auto h = c.RegisterStruct<Row>()) {
            h.RegisterMember("key", &Row::key);
            h.RegisterMember("label", &Row::label);
            h.RegisterMember("hint", &Row::hint);
            h.RegisterMember("display", &Row::display);
            h.RegisterMember("btn", &Row::btn);
            h.RegisterMember("btnl", &Row::btnl);
            h.RegisterMember("cost", &Row::cost);
            h.RegisterMember("costc", &Row::costc);
            h.RegisterMember("slider", &Row::slider);
            h.RegisterMember("on", &Row::on);
            h.RegisterMember("pct", &Row::pct);
            h.RegisterMember("pos", &Row::pos);
        }
        c.RegisterArray<std::vector<Row>>();
        if (auto h = c.RegisterStruct<Card>()) {
            h.RegisterMember("title", &Card::title);
            h.RegisterMember("sub", &Card::sub);
            h.RegisterMember("rows", &Card::rows);
        }
        c.RegisterArray<std::vector<Card>>();
        if (auto h = c.RegisterStruct<Item>()) {
            h.RegisterMember("id", &Item::id);
            h.RegisterMember("label", &Item::label);
            h.RegisterMember("on", &Item::on);
            h.RegisterMember("rec", &Item::rec);
        }
        c.RegisterArray<std::vector<Item>>();
        if (auto h = c.RegisterStruct<Stat>()) {
            h.RegisterMember("label", &Stat::label);
            h.RegisterMember("value", &Stat::value);
            h.RegisterMember("unit", &Stat::unit);
            h.RegisterMember("note", &Stat::note);
            h.RegisterMember("accent", &Stat::accent);
        }
        c.RegisterArray<std::vector<Stat>>();

        c.Bind("section", &section);
        c.Bind("title", &title);
        c.Bind("nav", &nav);
        c.Bind("modes", &modes);
        c.Bind("mode_desc", &mode_desc);
        c.Bind("mode_cost", &mode_cost);
        c.Bind("mode_costc", &mode_costc);
        c.Bind("cards", &cards);
        c.Bind("stats", &stats);
        c.Bind("streaming", &streaming);
        c.Bind("footer_title", &footer_title);
        c.Bind("footer_sub", &footer_sub);
        c.Bind("error", &error);
        c.Bind("warning", &warning);
        c.Bind("notice", &notice);
        c.Bind("latency_line", &latency_line);
        c.Bind("headset_line", &headset_line);
        c.Bind("headset_sub", &headset_sub);
        c.Bind("can_install", &can_install);
        c.Bind("about", &about);

        c.BindEventCallback("slide", [this](Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args) {
            if (args.size() < 1) return;
            // only the slider the user is working (focused): RmlUi also sends "change" when a slider re-clamps itself
            bool user = false;
            for (Rml::Element *f = ctx->GetFocusElement(); f; f = f->GetParentNode())
                if (f == ev.GetTargetElement()) { user = true; break; }
            if (!user) return;
            double v = ev.GetParameter<float>("value", NAN);
            if (args.size() >= 2) v = args[1].Get<float>(v);
            if (std::isfinite(v)) on_slide(args[0].Get<Rml::String>(), v);
        });
        c.BindEventCallback("toggle", [this](Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args) {
            if (!args.empty()) on_toggle(args[0].Get<Rml::String>());
        });
        c.BindEventCallback("rowreset", [this](Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args) {
            if (!args.empty()) on_rowreset(args[0].Get<Rml::String>());
        });
        c.BindEventCallback("mode", [this](Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args) {
            if (!args.empty()) on_mode(args[0].Get<Rml::String>());
        });
        c.BindEventCallback("section", [this](Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args) {
            if (!args.empty()) { section = args[0].Get<Rml::String>(); rebuild(); }
        });
        c.BindEventCallback("action", [this](Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args) {
            if (!args.empty()) on_action(args[0].Get<Rml::String>());
        });
        model = c.GetModelHandle();
        return true;
    }

    void collect_rml(Rml::Element *e)
    {
        if (!e) return;
        Rml::String key = e->GetAttribute<Rml::String>("t", "");
        if (!key.empty()) {
            std::string def = e->GetInnerRML(), out;   // one line: collapse the file's line breaks and indentation
            for (char c : def) {
                if (c == '\n' || c == '\r' || c == '\t') c = ' ';
                if (c == ' ' && (out.empty() || out.back() == ' ')) continue;
                out += c;
            }
            while (!out.empty() && out.back() == ' ') out.pop_back();
            rml_texts.push_back({e, key, out});
        }
        for (int i = 0; i < e->GetNumChildren(); ++i) collect_rml(e->GetChild(i));
    }
    void apply_rml()
    {
        for (auto &t : rml_texts) t.el->SetInnerRML(T(t.key, t.def));
    }

    void refresh_files()
    {
        bundled = bundled_headset_version(std::filesystem::u8path(hooks.install_dir));
        headset = read_headset_state(dir);
    }
};

bool App::load_fonts(const std::string &assets_dir)
{
    const char *faces[] = {"Inter-Regular.ttf", "Inter-Medium.ttf", "Inter-SemiBold.ttf", "JetBrainsMono-Medium.ttf"};
    bool ok = true;
    for (const char *f : faces) ok &= Rml::LoadFontFace(assets_dir + "/fonts/" + f, f[0] == 'I' && f[6] == 'R');
    return ok;
}

App::App(Rml::Context *ctx, const std::string &assets_dir, PlatformHooks hooks) : d(new Impl(ctx, std::move(hooks)))
{
    g_tx.path = std::filesystem::u8path(assets_dir) / "text.txt";
    g_tx.load();
    d->status = read_status(d->dir);
    d->vr_up = d->hooks.steamvr_running ? d->hooks.steamvr_running() : true;
    d->refresh_files();
    read_latest_capture(d->steam_logs, d->capture);
    d->rebuild();
    if (!d->build_model()) return;
    d->doc = ctx->LoadDocument(assets_dir + "/main.rml");
    if (d->doc) {
        d->collect_rml(d->doc);
        d->apply_rml();
        d->doc->Show();
    }
}

App::~App() = default;

bool App::ok() const { return d->doc != nullptr; }

void App::update_context()
{
    d->in_update = true;
    d->ctx->Update();
    d->in_update = false;
}

bool App::tick()
{
    double now = now_seconds();
    if (!d->settings.flush(now)) d->rebuild();   // shows the write error
    if (now >= d->next_poll) {
        d->next_poll = now + 0.25;
        if (d->settings.poll()) d->rebuild();
    }
    if (now >= d->next_status) {
        d->next_status = now + 1.0;
        if (g_tx.load()) {   // text.txt changed: show the new wording
            d->rebuild();
            d->apply_rml();
        }
        std::string before = d->capture.file;
        read_latest_capture(d->steam_logs, d->capture);
        Status s = read_status(d->dir);
        HeadsetState hs = d->headset;
        std::string b = d->bundled;
        d->refresh_files();
        bool vr = d->hooks.steamvr_running ? d->hooks.steamvr_running() : true;
        bool changed = vr != d->vr_up || d->capture.file != before || s.live != d->status.live || s.mode != d->status.mode ||
                       std::fabs(s.our_ms - d->status.our_ms) > 0.005 || s.width != d->status.width ||
                       s.notice != d->status.notice || s.pyrowave_conflict != d->status.pyrowave_conflict ||
                       s.log_found != d->status.log_found || s.driver_version != d->status.driver_version ||
                       hs.version != d->headset.version || hs.when != d->headset.when || b != d->bundled;
        d->status = s;
        d->vr_up = vr;
        if (changed) d->rebuild();
    }
    bool v = d->visible_change;
    d->visible_change = false;
    return v;
}

bool App::dump_texts(const std::string &path) const
{
    std::string o;
    auto line = [&](const std::string &k, const std::string &def) {
        std::string v = T(k, def);
        for (char &c : v) if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        o += k + " = " + v + "\n";
    };
    o += "# RuBi app text. One line per text: key = text. Lines starting with # are comments.\n"
         "# Edit the text after \"=\" and save: the app picks it up within a second (no restart). A key that is missing\n"
         "# or misspelled falls back to the built-in English. {name} parts are filled in by the app, keep them as they are.\n"
         "# Page text (rml.*) may use RmlUi markup, e.g. <span class=\"mono\">passwd</span>; write &lt; for a plain <.\n"
         "# Save as UTF-8 (Notepad's default).\n";
    o += "\n# ---- Pages (left-hand menu and page titles)\n";
    for (const SectionDef &s : kSections) {
        line(std::string("page.") + s.id + ".nav", s.nav);
        line(std::string("page.") + s.id + ".title", s.title);
    }
    o += "\n# ---- Colour modes (Stream page): button label, description, latency tag\n";
    for (const ModeDef &m : kModes) {
        std::string k = std::string("mode.") + m.id;
        line(k + ".label", m.label);
        line(k + ".description", m.desc);
        line(k + ".latency", m.cost);
    }
    o += "\n# ---- Cards (titles and the line under them)\n";
    for (const CardDef &c : kCards) {
        line(std::string("card.") + c.id + ".title", c.title);
        line(std::string("card.") + c.id + ".description", c.sub);
    }
    o += "\n# ---- Settings: name, description, latency tag (in the order they appear)\n";
    for (const CardDef &c : kCards)
        for (const char *key : c.keys) {
            const RowDef *r = row_def(key);
            if (!r) continue;
            std::string k = std::string("setting.") + key;
            line(k + ".name", r->label);
            line(k + ".description", r->hint);
            const CostDef *cd = cost_def(key);
            if (cd && cd->text[0]) line(k + ".latency", cd->text);
        }
    o += "\n# ---- Page text from main.rml (Colour card, Headset page, buttons)\n";
    for (auto &t : d->rml_texts) line(t.key, t.def);
    o += "\n# ---- Figures, status and messages\n";
    for (auto &kv : kText) line(kv.first, kv.second);
    std::ofstream f(std::filesystem::u8path(path), std::ios::binary | std::ios::trunc);
    f << o;
    return bool(f);
}

void App::show(const std::string &id)
{
    d->section = id;
    d->rebuild();
}

} // namespace rubi
