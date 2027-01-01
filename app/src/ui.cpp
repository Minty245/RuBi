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
#include <chrono>
#include <set>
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
    {"quick.name", "Quick setup"},
    {"quick.stock.label", "Steam Link default"},
    {"quick.stock.description", "Everything in RuBi off, as if it weren't installed."},
    {"quick.recommended.label", "Recommended"},
    {"quick.recommended.description", "4:4:4 Foveated, RuBi AQ and two-pass encoding, on HEVC."},
    {"quick.best.label", "Best picture"},
    {"quick.best.description", "Recommended, plus AV1 (experimental)."},
    {"quick.note", "Recommended and Best picture only change the Picture settings; your bitrate, smoothness and Advanced settings stay."},
    {"setting.aqsel.name", "Adaptive quantization"},
    {"setting.aqsel.off", "Off"},
    {"setting.codec.hevc", "HEVC"},
    {"setting.codec.av1", "AV1"},
    {"setting.codec.no_card", "AV1 needs an RTX 40 series card or newer"},
    {"setting.codec.old_driver", "AV1 needs a newer NVIDIA driver"},
    {"setting.rate_control.vbr", "Variable"},
    {"setting.rate_control.cbr", "Constant"},
    {"why.colour_mode", "Needs a colour mode"},
    {"why.rubi_aq", "RuBi AQ needs a colour mode"},
    {"restart.notice", "Restart the stream to apply: {settings}"},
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
    {"value.stock", "Steam Link's normal 4:2:0"},
    {"status.streaming", "Streaming"},
    {"status.not_streaming", "Not streaming"},
    {"status.no_driver", "Driver not started yet"},
    {"status.streaming.note", "Settings apply within a second."},
    {"status.streaming.note_mode", "{mode}. Settings apply within a second."},
    {"alert.last_stream", "Last stream: {title}"},
    {"headset.seen", "The headset part is on the Frame and working."},
    {"stream.is", "your stream is {width}"},
    {"stream.was", "your last stream was {width}"},
    {"status.problem.note", "Problem: {problem}"},
    {"colour.not_live", "You're getting {live}"},
    {"colour.not_live_idle", "Too wide last time: {live}"},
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
    {"codec", "Codec",
     "AV1 gives a cleaner picture than HEVC at the same bitrate. Works with every colour mode and RuBi AQ. Experimental. "
     "Needs an RTX 40 series card or newer, and the headset part from this version (Headset page). Next stream start.", true, 0, 1, 1, Fmt::Int},
    {"luma_adjust", "Luma adjustment",
     "Corrects each pixel's brightness for how the headset rebuilds colour, so saturated edges and thin coloured lines "
     "don't turn dark. Used with 4:2:2; costs no bitrate.", true, 0, 1, 1, Fmt::Int},
    {"colour_qp", "Colour quality offset",
     "Shifts bits between colour and brightness in the packed picture. Positive gives colour fewer bits and brightness "
     "more; negative the other way. 0 is a good start.", false, -10, 20, 1, Fmt::Signed},
    {"multiplier", "Bitrate multiplier",
     "Multiplies Steam Link's own bitrate, with no file patches (the dongle's limit included). It follows Steam Link's target up and down, and after a lost frame it trims back towards 1.0x for a moment. Above 1.0 leaves less room for Steam Link's error correction, so it can cause retransmits, mostly on Wi-Fi: raise it in small steps. Above about 1.5, Steam Link sends more than its own estimate of what the link can carry. Live.", false, 0.5f, 2.0f, 0.05f, Fmt::Mul},
    {"rate_control", "Rate control",
     "Variable is Steam Link's own way: the bitrate can drop when a picture is easy to encode and peak about 15% above the target. Constant keeps aiming for the target, so it stays steadier. Very calm pictures can still use less; nothing is padded. Works with HEVC and AV1, in every colour mode. Live.", true, 0, 1, 1, Fmt::Int},
    {"adaptive", "RuBi AQ",
     "Measures detail across the picture on the GPU: flat areas (sky, walls, gradients) get more bits, busy detail "
     "fewer, where artefacts are harder to see. Live, with a full colour mode on (not with Off)."
     "", true, 0, 1, 1, Fmt::Int},
    {"adaptive_strength", "RuBi AQ strength", "How far RuBi AQ moves bits around. 1.0 is the default; try 0.5 to 1.5.",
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
     "NVENC's own adaptive quantization: much slower than RuBi AQ (measured in a detailed Half-Life: Alyx "
     "scene). Next stream start.", true, 0, 1, 1, Fmt::Int},
    {"aq_strength", "NVENC AQ strength", "1 to 15; Auto lets NVENC choose.", false, 0, 15, 1, Fmt::Auto0},
};

// Latency cost shown next to each setting (README "What each setting costs"): level none / low / mild / high / unknown
struct CostDef { const char *key, *level, *text; };
const CostDef kCosts[] = {
    {"codec", "unknown", "Latency: not measured yet"},
    {"luma_adjust", "none", "Latency: none on its own"},
    {"colour_qp", "none", "Latency: none"},
    {"multiplier", "unknown", "Latency: not measured yet; above 1.0 can cause retransmits"},
    {"rate_control", "unknown", "Latency: not measured yet"},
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

// the short tag next to a setting while it costs something (text key setting.<key>.tag; modes: mode.<id>.tag)
struct TagDef { const char *key, *level, *text; };
const TagDef kTags[] = {
    {"codec", "mild", "Experimental"},
    {"adaptive", "low", "+0.1 ms"},
    {"aq", "high", "+5.5 ms"},
    {"two_pass", "mild", "+0.7 ms"},
};

struct SectionDef { const char *id, *nav, *title; };
const SectionDef kSections[] = {
    {"picture", "Stream", "Stream"},
    {"headset", "Headset", "Headset part"},
    {"advanced", "Advanced", "Advanced"},
};

// Rows named here that aren't in kRows are choices made of several settings: "colour" (mode), "codec", "aqsel" (adaptive / aq).
struct CardDef {
    const char *id, *section, *title, *sub;
    std::vector<const char *> keys;
};
const std::vector<CardDef> kCards = {
    {"picture", "picture", "Picture", "", {"colour", "codec", "aqsel", "adaptive_strength", "aq_strength", "two_pass"}},
    {"link", "picture", "Bitrate and smoothness",
     "Faster stall recovery and No reset on a slow frame change Steam Link's own pacing, in memory while Steam Link runs. "
     "If another tool already changes Steam Link's pacing, set these in one place only.",
     {"multiplier", "rate_control", "faster_recovery", "no_slow_reset"}},
    {"tuning", "advanced", "Fine tuning",
     "Experimental. Steam Link's own encoder settings are already tuned for low latency; most of these trade latency for "
     "quality. The defaults are a good place to stay.",
     {"gpu_priority", "preset", "colour_qp", "luma_adjust"}},
};

struct ModeDef { int value; const char *id, *label, *desc; bool rec; const char *cost_level, *cost, *tag; };
const ModeDef kModes[] = {
    {-1, "off", "Off",
     "Steam Link's normal 4:2:0 picture. The driver stays loaded and passes every frame through untouched, so "
     "RuBi AQ and GPU priority do nothing either. The pacing switches and encoder options still apply.", false,
     "none", "Latency: none (stock Steam Link)", ""},
    {1, "422", "4:2:2",
     "Twice the colour detail of a normal stream, everywhere. Streams up to 1280 wide; wider ones stay stock.", false, "mild", "Latency: mild, about +2 ms over Off", "+2 ms"},
    {4, "444f", "4:4:4 Foveated",
     "Recommended, and the default. Full colour detail in the sharp area where you look, Steam Link's normal colour "
     "around it. The same colour where it counts as 4:4:4, for less bitrate and headset work. Streams up to 1216 wide; "
     "wider ones use 4:2:2.", true, "mild", "Latency: mild, about +2 ms over Off \xC2\xB7 headset battery about +1.4 W", "+2 ms"},
    {3, "444", "4:4:4",
     "Full colour detail everywhere, for the most bitrate and headset work. Streams up to 1024 wide; wider ones use "
     "4:2:2.", false, "mild", "Latency: mild, about +2 ms over Off", "+2 ms"},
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

// Everything that can go wrong, and how the app says it. "bad" (red): RuBi isn't working, or isn't giving the picture that
// was chosen. "mild" (amber): it works, but not fully. needs: only shown while that setting is in use. Most ids come from
// the driver's log (kSigns in settings_model.cpp); the others are found in find_alerts().
struct AlertDef { const char *id, *level, *needs, *title, *text, *button, *action, *button2 = ""; };   // button2: "don't tell me again"
const AlertDef kAlerts[] = {
    {"switched_off", "bad", "", "RuBi is switched off",
     "The file rubi_off in your %TEMP% folder keeps it from starting. Delete that file, then restart SteamVR.", "", ""},
    {"pyrowave", "bad", "", "RuBi is off because Steam Link Pyrowave is running too",
     "They can't be used together. Turn one of them off in SteamVR's Startup / Shutdown > Manage Add-ons, then restart SteamVR.", "", ""},
    {"unknown_version", "bad", "", "RuBi doesn't recognise this version of Steam Link",
     "An update changed something RuBi relies on, so it's leaving your stream alone. Look for a newer version of RuBi.", "Open the log", "log"},
    {"not_loaded", "bad", "", "SteamVR started without RuBi",
     "Turn RuBi on in SteamVR's Startup / Shutdown > Manage Add-ons, then restart SteamVR. SteamVR can switch add-ons off "
     "after a crash.", "", ""},
    {"stream_lost", "bad", "", "The video encoder ran into an error",
     "Restart SteamVR. If it keeps happening, update your NVIDIA driver and send the log.", "Open the log", "log"},
    {"av1_stopped", "bad", "", "AV1 stopped working: restart the stream",
     "The headset is still waiting for AV1. Reconnect the Frame or restart SteamVR.", "Open the log", "log"},
    {"too_wide", "bad", "colour", "{chosen} doesn't fit: your stream is too wide",
     "It works up to {max} wide and {stream}, so it falls back to {live}. Lower the encoded video size in Steam Link's "
     "settings to {max} or less.", "", ""},
    {"odd_size", "bad", "colour", "{chosen} doesn't fit this stream size",
     "It can't use every width and {stream}, so it falls back to {live}. Set the encoded video size in Steam Link's settings to "
     "{lower} or {upper}.", "", ""},
    {"needs_10bit", "bad", "colour", "Full colour needs 10-bit video",
     "Steam Link is sending 8-bit, so you're getting its normal 4:2:0. Set Steam Link to 10-bit, then restart the stream.", "", ""},
    {"needs_hevc", "bad", "colour", "Full colour needs HEVC",
     "Steam Link is sending a different codec, so you're getting its normal 4:2:0. Set Steam Link to HEVC, then restart the stream.", "", ""},
    {"headset_decode", "bad", "colour", "The headset couldn't show {chosen}",
     "You're getting Steam Link's normal 4:2:0 instead. Lower the encoded video size in Steam Link's settings, or pick another "
     "colour mode. To try again, set Colour to Off and back. If it keeps happening, send the log.", "Open the log", "log"},
    {"encoder_refused", "bad", "colour", "Your graphics card refused {chosen}",
     "You're getting Steam Link's normal 4:2:0 instead. Lower the encoded video size in Steam Link's settings, or pick another "
     "colour mode.", "Open the log", "log"},
    {"colour_failed", "bad", "colour", "{chosen} couldn't start",
     "You're getting Steam Link's normal 4:2:0 instead. Restart SteamVR. If it happens again, send the log.", "Open the log", "log"},
    {"late", "mild", "colour", "{chosen} starts with the next stream", "Reconnect the Frame or restart SteamVR.", "", ""},
    {"not_live", "bad", "colour", "{chosen} is not on",
     "You're getting {live} instead. Restart the stream. If that doesn't help, send the log.", "Open the log", "log"},
    {"av1_off", "bad", "av1", "AV1 is not on: this stream is HEVC", "The reason: {reason}.", "Open the log", "log"},
    {"headset_restart", "bad", "headset", "Restart the Frame to finish installing the headset part",
     "Full colour won't look right until you do.", "", "", "I've restarted it"},
    {"headset_removed", "bad", "headset", "The headset part was removed from the Frame",
     "Without it the picture has wrong colours. Install it again, or set Colour to Off.", "Go to the Headset page", "headset", "It's installed"},
    {"headset_missing", "mild", "headset", "Have you installed the headset part?",
     "Without it the picture has wrong colours. It hasn't been installed from this PC yet.", "Go to the Headset page", "headset", "It's installed"},
    {"headset_old", "mild", "headset", "The headset part needs an update",
     "The Frame has version {version}, and this RuBi comes with {bundled}.", "Go to the Headset page", "headset"},
    {"link", "mild", "multiplier", "Steam Link is struggling at {multiplier}",
     "It has had to lower its own bitrate ({dips}) or restart the video ({restarts}). Both can cause stutter, and usually "
     "mean the connection can't carry this much. A lower bitrate multiplier applies right away.", "Set it to {lower}", "mul_down"},
    {"multiplier_refused", "mild", "multiplier", "The bitrate multiplier is not on",
     "Your graphics card refused {multiplier}, so this stream uses Steam Link's own bitrate. Try a lower one.", "", ""},
    {"cbr_refused", "mild", "cbr", "Constant bitrate is not on", "Your graphics card refused it, so this stream uses a variable bitrate.", "", ""},
    {"options_refused", "mild", "options", "Your encoder settings are not on",
     "Your graphics card refused two-pass, NVENC AQ or the encoder preset, so this stream uses Steam Link's own settings.", "Open the log", "log"},
    {"aq_off", "mild", "aq", "RuBi AQ is not on", "It couldn't start for this stream.", "Open the log", "log"},
    {"pacing_failed", "mild", "pacing", "A smoothness setting is not on",
     "Faster stall recovery or No reset on a slow frame doesn't work with this version of Steam Link.", "Open the log", "log"},
    {"priority_refused", "mild", "priority", "GPU priority is not on", "Windows refused it. Try 0 or lower.", "", ""},
    {"other", "mild", "", "Something in RuBi didn't work", "{line}", "Open the log", "log"},
    {"no_driver", "mild", "", "RuBi hasn't run yet", "Start SteamVR with Steam Link: RuBi starts with it.", "", ""},
};

struct Opt {
    Rml::String id, label;
    bool on = false, off = false, rec = false;   // off: can't be chosen right now
    bool bad = false;                            // chosen, but the stream isn't getting it
};
struct Alert {
    Rml::String id, level, title, text, button, action, button2;
    bool operator==(const Alert &o) const { return id == o.id && title == o.title && text == o.text && button == o.button; }
};
struct Row {
    Rml::String key, label, display, tag, tagc, why;
    bool bad = false;    // why: say it in red
    bool seg = false, slider = false, toggle = false, on = false, sub = false, changed = false, hide = false;
    float min = 0, max = 1, step = 0.1f, value = 0, pct = 0;
    std::vector<Opt> opts;
};
struct Card {
    Rml::String title, help;   // help: key of its tooltip, "" = none
    std::vector<Row> rows;
};
struct Tip {
    Rml::String head, text, cost, costc;
};
struct Item {
    Rml::String id, label;
    bool on = false, off = false;
};
struct Stat {
    Rml::String id, label, value, unit;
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
    Av1 av1_card = Av1::Unknown;
    bool in_update = false, visible_change = true, vr_up = true;
    bool not_loaded = false;           // SteamVR has been up for a while without RuBi's driver
    double mode_picked = -100;         // when Colour last changed: the driver and its log need a moment to follow
    double shown_mode = -99;
    std::string colour_live;           // what the stream gets instead of the chosen colour mode ("" = it's fine)
    std::set<std::string> seen_bad, dismissed;
    std::string headset_seen;
    Rml::ElementDocument *doc = nullptr;
    Rml::DataModelHandle model;
    Status started;                    // the newest log state that says what the stream started with
    struct TipAt { std::string key; float x = 0, y = 0, h = 0; } tip_hover, tip_pin;   // the ? under the mouse / the clicked one
    struct RmlText { Rml::Element *el; std::string key, def; };
    std::vector<RmlText> rml_texts;   // page text in main.rml marked t="key"

    // bound variables
    Rml::String section = "picture", title, footer_title, footer_sub, error, pending;
    Rml::String headset_line, headset_sub, about, quick_name, fold;
    bool streaming = false, can_install = false;
    bool tip_open = false;
    std::vector<Item> nav, quick;
    std::vector<Tip> tips;
    std::string note_latency, note_pc, note_decode, note_stream;
    std::vector<Card> cards;
    std::vector<Stat> stats;
    std::vector<Alert> alerts;
    bool has_bad = false;

    Impl(Rml::Context *c, PlatformHooks h) : ctx(c), hooks(std::move(h)), dir(data_dir()), settings(dir) {}

    bool is_def(const std::string &key) const { return std::fabs(settings.get(key) - settings.def(key)) < 1e-4; }

    // false: AV1 can't work on this PC, so it can't be chosen. Not known counts as fine; the driver falls back to HEVC and says why.
    bool av1_ok() const { return status.av1 || (av1_card != Av1::No && av1_card != Av1::OldDriver); }
    const Rml::String av1_why() const { return TK(av1_card == Av1::OldDriver ? "setting.codec.old_driver" : "setting.codec.no_card"); }

    bool colour_off() const { return settings.get("mode") < 0; }

    static void set_tag(Row &r, const char *key)
    {
        for (const TagDef &t : kTags)
            if (!strcmp(t.key, key)) { r.tag = T(std::string("setting.") + key + ".tag", t.text); r.tagc = t.level; }
    }

    // false: this row doesn't apply right now
    bool make_row(const std::string &key, Row &r)
    {
        r.key = key;
        if (key == "colour") {
            r.label = T("rml.colour.title", "Colour");
            r.seg = true;
            r.changed = !is_def("mode");
            for (const ModeDef &m : kModes) {
                const std::string mk = std::string("mode.") + m.id;
                const bool on = std::fabs(settings.get("mode") - m.value) < 0.5;
                r.opts.push_back({m.id, T(mk + ".label", m.label), on, false, m.rec});
                if (on) { r.tag = T(mk + ".tag", m.tag); r.tagc = m.cost_level; }
                if (on && !colour_live.empty()) {
                    r.opts.back().bad = r.bad = true;
                    r.tag.clear();       // its cost isn't what this stream pays
                    r.why = fill(TK(streaming ? "colour.not_live" : "colour.not_live_idle"), {{"live", colour_live}});
                }
            }
            return true;
        }
        if (key == "codec") {
            const bool av1 = settings.get("codec") > 0.5;
            r.label = T("setting.codec.name", row_def("codec")->label);
            r.seg = true;
            r.changed = !is_def("codec");
            r.opts = {{"hevc", TK("setting.codec.hevc"), !av1}, {"av1", TK("setting.codec.av1"), av1, !av1_ok()}};
            if (!av1_ok()) { r.tag = av1_why(); r.tagc = av1 ? "mild" : "none"; }
            else if (av1) set_tag(r, "codec");
            return true;
        }
        if (key == "rate_control") {
            const bool cbr = settings.get("rate_control") > 0.5;
            r.label = T("setting.rate_control.name", row_def("rate_control")->label);
            r.seg = true;
            r.changed = cbr;
            r.opts = {{"vbr", TK("setting.rate_control.vbr"), !cbr}, {"cbr", TK("setting.rate_control.cbr"), cbr}};
            return true;
        }
        if (key == "aqsel") {
            const bool rubi = settings.get("adaptive") > 0.5, nvenc = settings.get("aq") > 0.5, off = colour_off();
            r.label = TK("setting.aqsel.name");
            r.seg = true;
            r.changed = rubi || nvenc;
            r.opts = {{"off", TK("setting.aqsel.off"), !rubi && !nvenc},
                      {"rubi", T("setting.adaptive.name", row_def("adaptive")->label), rubi, off},
                      {"nvenc", T("setting.aq.name", row_def("aq")->label), nvenc}};   // both on (set by hand): both show
            if (nvenc) set_tag(r, "aq");
            else if (rubi && !off) set_tag(r, "adaptive");
            if (off) r.why = TK("why.rubi_aq");
            return true;
        }
        const RowDef *d = row_def(key);
        if (!d) return false;
        if (key == "adaptive_strength") { if (settings.get("adaptive") < 0.5 || colour_off()) return false; r.sub = true; }
        if (key == "aq_strength") { if (settings.get("aq") < 0.5) return false; r.sub = true; }
        if (key == "luma_adjust" && std::fabs(settings.get("mode") - 1) > 0.5) return false;   // 4:2:2 only
        if (key == "gpu_priority" && colour_off()) r.why = TK("why.colour_mode");
        r.label = T("setting." + key + ".name", d->label);
        r.toggle = d->toggle;
        r.slider = !d->toggle;
        r.changed = !is_def(key);
        const double v = settings.get(key);
        if (d->toggle) {
            r.on = v > 0.5;
            if (r.on) set_tag(r, d->key);
        } else {
            r.min = d->min;
            r.max = d->max;
            r.step = d->step;
            r.value = (float)std::min<double>(std::max<double>(v, d->min), d->max);
            r.pct = 100.f * (r.value - r.min) / (r.max - r.min);
            r.display = format_value(d->fmt, r.value);
        }
        return true;
    }

    // ---- quick setup
    struct QuickDef { const char *id; double mode, codec, adaptive, two_pass; };
    static const std::vector<QuickDef> &quick_defs()
    {
        static const std::vector<QuickDef> q = {{"stock", -1, 0, 0, 0}, {"recommended", 4, 0, 1, 1}, {"best", 4, 1, 1, 1}};
        return q;
    }
    bool quick_on(const QuickDef &q) const
    {
        if (std::fabs(settings.get("mode") - q.mode) > 0.5 || (settings.get("codec") > 0.5) != (q.codec > 0.5) ||
            (settings.get("adaptive") > 0.5) != (q.adaptive > 0.5) || (settings.get("two_pass") > 0.5) != (q.two_pass > 0.5) ||
            settings.get("aq") > 0.5) return false;
        if (q.mode >= 0) return is_def("adaptive_strength");
        for (const char *k : {"multiplier", "rate_control", "faster_recovery", "no_slow_reset", "preset", "gpu_priority"})
            if (!is_def(k)) return false;
        return true;
    }
    void on_quick(const std::string &id)
    {
        for (const QuickDef &q : quick_defs()) {
            if (id != q.id || (q.codec > 0.5 && !av1_ok())) continue;
            if (q.mode < 0) settings.reset_all();
            settings.set("mode", q.mode);
            settings.set("codec", q.codec);
            settings.set("adaptive", q.adaptive);
            settings.set("adaptive_strength", settings.def("adaptive_strength"));
            settings.set("two_pass", q.two_pass);
            settings.set("aq", 0);
        }
        rebuild();
    }

    // ---- the ? tooltips
    Tip setting_tip(const std::string &key, bool head) const
    {
        const RowDef *d = row_def(key);
        const CostDef *c = cost_def(key);
        const std::string k = "setting." + key;
        Tip t;
        if (!d) return t;
        if (head) t.head = T(k + ".name", d->label);
        t.text = T(k + ".description", d->hint);
        if (c && c->text[0]) { t.cost = T(k + ".latency", c->text); t.costc = c->level; }
        return t;
    }
    void fill_tips(const std::string &key)
    {
        tips.clear();
        if (key == "colour") {
            tips.push_back({"", T("rml.colour.description", "Switches within a second, while streaming. Needs the headset part (Headset page)."), "", ""});
            for (const ModeDef &m : kModes) {
                const std::string mk = std::string("mode.") + m.id;
                const bool on = std::fabs(settings.get("mode") - m.value) < 0.5;
                tips.push_back({T(mk + ".label", m.label), T(mk + ".description", m.desc), on ? T(mk + ".latency", m.cost) : std::string(), m.cost_level});
            }
        } else if (key == "aqsel") {
            tips = {setting_tip("adaptive", true), setting_tip("aq", true)};
        } else if (key == "quick") {
            for (const QuickDef &q : quick_defs()) {
                const std::string k = std::string("quick.") + q.id;
                tips.push_back({TK((k + ".label").c_str()), TK((k + ".description").c_str()), q.codec > 0.5 && !av1_ok() ? av1_why() : Rml::String(), "mild"});
            }
            tips.push_back({"", TK("quick.note"), "", ""});
        } else if (key.rfind("card.", 0) == 0) {
            for (const CardDef &c : kCards)
                if (key == std::string("card.") + c.id) tips.push_back({"", T(key + ".description", c.sub), "", ""});
        } else if (key.rfind("stat.", 0) == 0) {
            tips.push_back({"", key == "stat.latency" ? note_latency : key == "stat.pc" ? note_pc : key == "stat.decode" ? note_decode : note_stream, "", ""});
        } else {
            tips.push_back(setting_tip(key, false));
        }
    }
    void show_tip()
    {
        const std::string &k = !tip_hover.key.empty() ? tip_hover.key : tip_pin.key;
        tip_open = !k.empty();
        if (tip_open) fill_tips(k);
        if (model) { model.DirtyVariable("tip_open"); model.DirtyVariable("tips"); }
        visible_change = true;
    }
    void close_tips() { tip_hover = tip_pin = {}; show_tip(); }
    // Below its ?, or above it where there's no room. After a layout pass: its height depends on the text.
    bool place_tip()
    {
        if (!tip_open || !doc) return false;
        Rml::Element *e = doc->GetElementById("tip");
        if (!e) return false;
        const TipAt &a = !tip_hover.key.empty() ? tip_hover : tip_pin;
        const float dp = ctx->GetDensityIndependentPixelRatio(), gap = 6 * dp, edge = 10 * dp;
        const Rml::Vector2f box = e->GetBox().GetSize(Rml::BoxArea::Border);
        const Rml::Vector2i win = ctx->GetDimensions();
        const float x = std::max(edge, std::min(a.x - 20 * dp, win.x - box.x - edge));
        float y = a.y + a.h + gap;
        if (y + box.y > win.y - edge) y = a.y - box.y - gap >= edge ? a.y - box.y - gap : std::max(edge, win.y - box.y - edge);
        const Rml::Vector2f now = e->GetAbsoluteOffset(Rml::BoxArea::Border);
        if (std::fabs(now.x - x) < 0.6f && std::fabs(now.y - y) < 0.6f) return false;
        e->SetProperty(Rml::PropertyId::Left, Rml::Property(x, Rml::Unit::PX));
        e->SetProperty(Rml::PropertyId::Top, Rml::Property(y, Rml::Unit::PX));
        return true;
    }

    // ---- problems
    static std::string mode_name(int v)
    {
        for (const ModeDef &m : kModes)
            if (v >= 0 && m.value == v) return T(std::string("mode.") + m.id + ".label", m.label);
        return TK("value.stock");
    }
    double lower_multiplier() const    // halfway back to 1.0x, on a slider step
    {
        const double m = settings.get("multiplier");
        return std::max(1.0, std::floor((1 + (m - 1) / 2) * 20 + 1e-6) / 20);
    }
    // what a dismissed alert is remembered by: this install of the headset part, not every later one
    std::string dismiss_key(const std::string &id) const { return id + "@" + headset.when; }

    bool needed(const std::string &n) const
    {
        auto on = [&](const char *k) { return settings.get(k) > 0.5; };
        if (n == "colour") return !colour_off();
        if (n == "headset") return !colour_off() || on("codec");
        if (n == "av1") return on("codec");
        if (n == "multiplier") return settings.get("multiplier") > 1.001;
        if (n == "cbr") return on("rate_control");
        if (n == "options") return on("two_pass") || on("aq") || settings.get("preset") > 0.5;
        if (n == "aq") return on("adaptive") && !colour_off();
        if (n == "pacing") return on("faster_recovery") || on("no_slow_reset");
        if (n == "priority") return std::fabs(settings.get("gpu_priority")) > 0.5 && !colour_off();
        return true;
    }

    std::vector<Alert> find_alerts()
    {
        std::map<std::string, std::string> found;      // id -> log line
        const int chosen = (int)std::lround(settings.get("mode"));
        const int w = status.width, h = status.height;
        const int expect = mode_at(chosen, w, h);
        colour_live.clear();

        // RuBi itself. SteamVR loads its add-ons in the first seconds; the driver's first log line is from then.
        if (not_loaded) found["not_loaded"];
        else if (!status.log_found) found["no_driver"];

        if (!found.count("not_loaded"))
            for (auto &kv : status.problems) {
                bool only_streaming = false;           // over and done with once the stream has ended
                for (const char *k : {"av1_stopped", "late", "aq_off", "priority_refused"}) only_streaming |= kv.first == k;
                if (streaming || !only_streaming) found.insert(kv);
            }

        // the colour mode isn't what was chosen. A size that doesn't fit is known at once, also from the last stream;
        // for anything else the driver and its log get a few seconds to follow a change.
        bool told = false;
        for (const char *k : {"needs_10bit", "needs_hevc", "headset_decode", "encoder_refused", "colour_failed", "late", "pyrowave",
                              "switched_off", "unknown_version", "not_loaded"}) told |= found.count(k) > 0;
        const int max_w = mode_max_width(chosen);
        if (chosen >= 0 && w > 0 && expect != chosen && !told) {
            found[w > max_w ? "too_wide" : "odd_size"];
            colour_live = mode_name(expect);
        } else if (chosen >= 0 && streaming && told) {
            colour_live = mode_name(-1);
        } else if (chosen >= 0 && streaming && w > 0 && !status.mode.empty() && now_seconds() - mode_picked > 6) {
            const std::string &lm = status.mode;
            const int live = lm.find("gaze insets") != std::string::npos ? 4 : lm.rfind("4:4:4", 0) == 0 ? 3 : lm.rfind("4:2:2", 0) == 0 ? 1 : -1;
            if (live != chosen) { found["not_live"]; colour_live = mode_name(live); }
        }

        // the headset part, as far as this PC knows; the Headset page says the same in its own words
        if (headset_proven()) {}
        else if (headset.removed) found["headset_removed"];
        else if (headset.version.empty()) found["headset_missing"];
        else if (headset.needs_restart) found["headset_restart"];
        else if (!bundled.empty() && headset.version != bundled) found["headset_old"];
        for (auto it = found.begin(); it != found.end();) it = dismissed.count(dismiss_key(it->first)) ? found.erase(it) : std::next(it);
        if (section == "headset") for (const char *k : {"headset_removed", "headset_missing", "headset_old"}) found.erase(k);

        // the link, at the multiplier that is still chosen
        if (status.link_struggling && std::fabs(settings.get("multiplier") - status.multiplier) < 0.005) found["link"];

        auto times = [](int n) { return fmt("%.0f", n) + "\xC3\x97"; };
        std::string reason = status.av1_problem;
        // what went wrong in a stream that has ended is good to know, but nothing is wrong right now
        auto over = [&](const AlertDef &a) {
            static const std::set<std::string> in_stream = {"stream_lost", "needs_10bit", "needs_hevc", "headset_decode", "encoder_refused",
                                                            "colour_failed", "av1_off", "too_wide", "odd_size"};
            return !streaming && in_stream.count(a.id) > 0;
        };
        auto level = [&](const AlertDef &a) { return over(a) ? std::string("mild") : std::string(a.level); };
        std::vector<Alert> out;
        for (int pass = 0; pass < 2; ++pass)           // red ones first
            for (const AlertDef &a : kAlerts) {
                auto it = found.find(a.id);
                if (it == found.end() || (level(a) == "bad") != !pass || !needed(a.needs)) continue;
                const std::string k = std::string("alert.") + a.id;
                auto words = [&](const std::string &t) {
                    return fill(t, {{"chosen", mode_name(chosen)}, {"live", colour_live}, {"max", fmt("%.0f", max_w)},
                                    {"stream", fill(TK(streaming ? "stream.is" : "stream.was"), {{"width", fmt("%.0f", w)}})},
                                    {"width", fmt("%.0f", w)}, {"lower", a.id == std::string("link") ? format_value(Fmt::Mul, lower_multiplier())
                                                                                 : fmt("%.0f", w / 64 * 64)},
                                    {"upper", fmt("%.0f", w / 64 * 64 + 64)}, {"reason", reason}, {"version", headset.version},
                                    {"bundled", bundled}, {"multiplier", format_value(Fmt::Mul, settings.get("multiplier"))},
                                    {"dips", times(status.link_dips)}, {"restarts", times(status.link_restarts)}, {"line", it->second}});
                };
                std::string title = words(T(k + ".title", a.title));
                if (over(a) && strcmp(a.id, "too_wide") && strcmp(a.id, "odd_size")) title = fill(TK("alert.last_stream"), {{"title", title}});
                out.push_back({a.id, level(a), title, words(T(k + ".text", a.text)),
                               *a.button ? words(T(k + ".button", a.button)) : std::string(), a.action,
                               *a.button2 ? T(k + ".button2", a.button2) : std::string()});
            }
        return out;
    }
    void update_alerts()
    {
        alerts = find_alerts();
        has_bad = !alerts.empty() && alerts[0].level == "bad";
        std::set<std::string> now;
        bool fresh = false;
        for (const Alert &a : alerts)
            if (a.level == "bad") { now.insert(a.id); fresh |= !seen_bad.count(a.id); }
        seen_bad = now;
        if (fresh && doc && hooks.attention) hooks.attention();
    }
    // AV1 that keeps running proves the headset part is there, whatever the last install or removal from this PC wrote; a
    // headset that shows no AV1 picture ends that. Remembered for this entry in headset.txt only.
    bool headset_proven() const { return (headset.removed || headset.version.empty()) && headset_seen == "@" + headset.when; }
    void note_headset()
    {
        std::string now = headset_seen;
        if (status.problems.count("av1_off") && status.av1_problem.find("headset") != std::string::npos) now.clear();
        else if (status.live && status.headset_works && (headset.removed || headset.version.empty())) now = "@" + headset.when;
        if (now != headset_seen) { headset_seen = now; save_app_state(); }
    }
    void dismiss(const std::string &id)
    {
        dismissed.insert(dismiss_key(id));
        save_app_state();
    }
    void save_app_state()
    {
        std::ofstream f(dir / "app.txt", std::ios::binary | std::ios::trunc);
        for (auto &k : dismissed) f << "dismissed=" << k << "\n";
        if (!headset_seen.empty()) f << "headset_seen=" << headset_seen << "\n";
    }
    void read_dismissed()
    {
        std::ifstream f(dir / "app.txt", std::ios::binary);
        for (std::string l; std::getline(f, l);) {
            while (!l.empty() && l.back() == '\r') l.pop_back();
            if (l.rfind("dismissed=", 0) == 0) dismissed.insert(l.substr(10));
            if (l.rfind("headset_seen=", 0) == 0) headset_seen = l.substr(13);
        }
    }

    void rebuild()
    {
        streaming = status.live && vr_up && !not_loaded;
        if (!streaming) status.live = false;   // the figures below follow
        if (settings.get("mode") != shown_mode) { if (shown_mode > -99) mode_picked = now_seconds(); shown_mode = settings.get("mode"); }
        update_alerts();
        nav.clear();
        for (const SectionDef &s : kSections) {
            std::string sk = std::string("page.") + s.id;
            nav.push_back({s.id, T(sk + ".nav", s.nav), section == s.id});
            if (section == s.id) title = T(sk + ".title", s.title);
        }
        quick_name = TK("quick.name");
        quick.clear();
        for (const QuickDef &q : quick_defs())
            quick.push_back({q.id, TK((std::string("quick.") + q.id + ".label").c_str()), quick_on(q), q.codec > 0.5 && !av1_ok()});
        cards.clear();
        for (const CardDef &c : kCards) {
            if (section != c.section) continue;
            const std::string ck = std::string("card.") + c.id;
            Card card{T(ck + ".title", c.title), T(ck + ".description", c.sub).empty() ? std::string() : ck, {}};
            for (const char *k : c.keys) {
                Row r;
                r.hide = !make_row(k, r);   // hidden, not left out: the page's rows stay the same ones
                card.rows.push_back(std::move(r));
            }
            cards.push_back(std::move(card));
        }

        const char *dash = "\xE2\x80\x94";
        stats.clear();
        const std::string ms = TK("unit.ms");
        stats.push_back({"stat.latency", TK("stat.latency.name"), capture.valid ? fmt("%.1f", capture.decoded_ms) : dash,
                         capture.valid ? ms : "", true});
        stats.push_back({"stat.pc", TK("stat.pc.name"), status.live && status.our_ms >= 0 ? fmt("%.2f", status.our_ms) : dash,
                         status.live && status.our_ms >= 0 ? ms : "", false});
        stats.push_back({"stat.decode", TK("stat.decode.name"), capture.valid ? fmt("%.1f", capture.decode_ms) : dash,
                         capture.valid ? ms : "", false});
        stats.push_back({"stat.stream", TK("stat.stream.name"),
                         status.width ? fmt("%.0f", status.width) + "\xC3\x97" + fmt("%.0f", status.height) : dash, "", false});
        note_latency = capture.valid
                           ? fill(TK("stat.latency.note"), {{"time", capture.when}}) + ". " +
                             fill(TK("latency.line"),
                                  {{"time", capture.when}, {"pc", fmt("%.1f", capture.pc_ms)}, {"network", fmt("%.1f", capture.net_ms)},
                                   {"decode", fmt("%.1f", capture.decode_ms)}, {"decoded", fmt("%.1f", capture.decoded_ms)},
                                   {"display", fmt("%.1f", capture.display_ms)}, {"photon", fmt("%.1f", capture.total_ms)}})
                           : TK("stat.latency.waiting");
        note_pc = status.live && status.our_max_ms >= 0 ? fill(TK("stat.pc.note"), {{"max", fmt("%.1f", status.our_max_ms)}})
                                                        : TK("stat.pc.idle");
        note_decode = TK("stat.decode.note");
        note_stream = TK("stat.stream.idle");

        // settings that wait for the next stream start
        if (status.options_known) started = status;
        else if (!streaming) started = Status{};
        pending.clear();
        if (streaming && started.options_known) {
            auto on = [&](const char *k) { return settings.get(k) > 0.5; };
            auto add = [&](const std::string &t) { pending += (pending.empty() ? "" : ", ") + t; };
            if (on("codec") != (started.o_av1 != 0)) add(on("codec") ? TK("setting.codec.av1") : TK("setting.codec.hevc"));
            if (on("aq") != (started.o_aq != 0) || (on("aq") && std::lround(settings.get("aq_strength")) != started.o_aq_strength))
                add(T("setting.aq.name", row_def("aq")->label));
            if (on("two_pass") != (started.o_two_pass != 0)) add(T("setting.two_pass.name", row_def("two_pass")->label));
            if (std::lround(settings.get("preset")) != started.o_preset) add(T("setting.preset.name", row_def("preset")->label));
            if (!pending.empty()) pending = fill(TK("restart.notice"), {{"settings", pending}});
        }

        footer_title = streaming ? TK("status.streaming")
                     : status.log_found ? TK("status.not_streaming") : TK("status.no_driver");
        footer_sub = streaming ? (status.mode.empty() ? TK("status.streaming.note")
                                                        : fill(TK("status.streaming.note_mode"),
                                                               {{"mode", (status.av1 ? TK("setting.codec.av1") : TK("setting.codec.hevc")) + ", " + mode_label(status.mode)}}))
                                 : TK("status.idle.note");
        if (has_bad) footer_sub = fill(TK("status.problem.note"), {{"problem", alerts[0].title}});

        // headset part
        can_install = !bundled.empty();
        if (headset_proven())
            headset_line = TK("headset.seen");
        else if (headset.removed)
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
        if (tip_open) show_tip();
        if (model) model.DirtyAllVariables();
        visible_change = true;
    }

    // A slider has one position per step (value 0..number of steps), so its knob jumps from notch to notch. Set from here
    // rather than bound in main.rml: rows are reused between pages, and the number of steps has to be there before the value.
    bool sync_sliders()
    {
        if (!doc) return false;
        Rml::ElementList l;
        doc->QuerySelectorAll(l, "input.range");
        bool any = false;
        for (Rml::Element *e : l) {
            const RowDef *d = row_def(e->GetAttribute<Rml::String>("key", ""));
            if (!d || d->toggle) continue;
            const float steps = std::round((d->max - d->min) / d->step);
            const float at = std::min(std::max(std::round(((float)settings.get(d->key) - d->min) / d->step), 0.f), steps);
            if (std::fabs(e->GetAttribute<float>("max", 0) - steps) > 0.01f) { e->SetAttribute("max", steps); any = true; }
            if (std::fabs(e->GetAttribute<float>("value", -1) - at) > 0.01f) { e->SetAttribute("value", at); any = true; }
        }
        return any;
    }

    void on_slide(const std::string &key, double notch)
    {
        if (in_update) return;
        const RowDef *d = row_def(key);
        if (!d) return;
        double v = std::min<double>(d->min + std::round(notch) * d->step, d->max);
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
        if (key == "colour") settings.set("mode", settings.def("mode"));
        else if (key == "aqsel") { settings.set("adaptive", 0); settings.set("aq", 0); }
        else if (row_def(key)) settings.set(key, settings.def(key));
        rebuild();
    }

    void on_pick(const std::string &key, const std::string &id)
    {
        if (key == "colour") {
            for (const ModeDef &m : kModes)
                if (id == m.id) settings.set("mode", m.value);
        } else if (key == "codec") {
            if (id == "av1" && !av1_ok()) return;
            settings.set("codec", id == "av1");
        } else if (key == "rate_control") {
            settings.set("rate_control", id == "cbr");
        } else if (key == "aqsel") {
            if (id == "rubi" && colour_off()) return;
            settings.set("adaptive", id == "rubi");
            settings.set("aq", id == "nvenc");
        }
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
        else if (a == "headset") { section = "headset"; close_tips(); rebuild(); }
        else if (a == "mul_down") { settings.set("multiplier", lower_multiplier()); rebuild(); }
        else if (a.rfind("dismiss:", 0) == 0) { dismiss(a.substr(8)); rebuild(); }
        else if (a == "reset_all") { settings.reset_all(); rebuild(); }
        else if ((a == "install" || a == "uninstall") && hooks.run_headset) hooks.run_headset(a);
    }

    bool build_model()
    {
        Rml::DataModelConstructor c = ctx->CreateDataModel("app");
        if (!c) return false;
        if (auto h = c.RegisterStruct<Opt>()) {
            h.RegisterMember("id", &Opt::id);
            h.RegisterMember("label", &Opt::label);
            h.RegisterMember("on", &Opt::on);
            h.RegisterMember("off", &Opt::off);
            h.RegisterMember("rec", &Opt::rec);
            h.RegisterMember("bad", &Opt::bad);
        }
        c.RegisterArray<std::vector<Opt>>();
        if (auto h = c.RegisterStruct<Tip>()) {
            h.RegisterMember("head", &Tip::head);
            h.RegisterMember("text", &Tip::text);
            h.RegisterMember("cost", &Tip::cost);
            h.RegisterMember("costc", &Tip::costc);
        }
        c.RegisterArray<std::vector<Tip>>();
        if (auto h = c.RegisterStruct<Row>()) {
            h.RegisterMember("key", &Row::key);
            h.RegisterMember("label", &Row::label);
            h.RegisterMember("display", &Row::display);
            h.RegisterMember("tag", &Row::tag);
            h.RegisterMember("tagc", &Row::tagc);
            h.RegisterMember("why", &Row::why);
            h.RegisterMember("bad", &Row::bad);
            h.RegisterMember("seg", &Row::seg);
            h.RegisterMember("slider", &Row::slider);
            h.RegisterMember("toggle", &Row::toggle);
            h.RegisterMember("sub", &Row::sub);
            h.RegisterMember("hide", &Row::hide);
            h.RegisterMember("changed", &Row::changed);
            h.RegisterMember("opts", &Row::opts);
            h.RegisterMember("on", &Row::on);
            h.RegisterMember("pct", &Row::pct);
        }
        c.RegisterArray<std::vector<Row>>();
        if (auto h = c.RegisterStruct<Card>()) {
            h.RegisterMember("title", &Card::title);
            h.RegisterMember("help", &Card::help);
            h.RegisterMember("rows", &Card::rows);
        }
        c.RegisterArray<std::vector<Card>>();
        if (auto h = c.RegisterStruct<Item>()) {
            h.RegisterMember("id", &Item::id);
            h.RegisterMember("label", &Item::label);
            h.RegisterMember("on", &Item::on);
            h.RegisterMember("off", &Item::off);
        }
        c.RegisterArray<std::vector<Item>>();
        if (auto h = c.RegisterStruct<Stat>()) {
            h.RegisterMember("id", &Stat::id);
            h.RegisterMember("label", &Stat::label);
            h.RegisterMember("value", &Stat::value);
            h.RegisterMember("unit", &Stat::unit);
            h.RegisterMember("accent", &Stat::accent);
        }
        c.RegisterArray<std::vector<Stat>>();

        if (auto h = c.RegisterStruct<Alert>()) {
            h.RegisterMember("level", &Alert::level);
            h.RegisterMember("title", &Alert::title);
            h.RegisterMember("text", &Alert::text);
            h.RegisterMember("button", &Alert::button);
            h.RegisterMember("action", &Alert::action);
            h.RegisterMember("button2", &Alert::button2);
            h.RegisterMember("id", &Alert::id);
        }
        c.RegisterArray<std::vector<Alert>>();

        c.Bind("section", &section);
        c.Bind("alerts", &alerts);
        c.Bind("has_bad", &has_bad);
        c.Bind("title", &title);
        c.Bind("nav", &nav);
        c.Bind("quick", &quick);
        c.Bind("quick_name", &quick_name);
        c.Bind("tips", &tips);
        c.Bind("tip_open", &tip_open);
        c.Bind("pending", &pending);
        c.Bind("fold", &fold);
        c.Bind("cards", &cards);
        c.Bind("stats", &stats);
        c.Bind("streaming", &streaming);
        c.Bind("footer_title", &footer_title);
        c.Bind("footer_sub", &footer_sub);
        c.Bind("error", &error);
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
        c.BindEventCallback("pick", [this](Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args) {
            if (args.size() >= 2) on_pick(args[0].Get<Rml::String>(), args[1].Get<Rml::String>());
        });
        c.BindEventCallback("quickset", [this](Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args) {
            if (!args.empty()) on_quick(args[0].Get<Rml::String>());
        });
        c.BindEventCallback("foldtoggle", [this](Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args) {
            if (args.empty()) return;
            const Rml::String id = args[0].Get<Rml::String>();
            fold = fold == id ? Rml::String() : id;
            rebuild();
        });
        auto at = [](const Rml::VariantList &args, Rml::Event &ev) {
            TipAt t;
            Rml::Element *e = ev.GetCurrentElement();
            if (args.empty() || !e) return t;
            const Rml::Vector2f p = e->GetAbsoluteOffset(Rml::BoxArea::Border);
            t.key = args[0].Get<Rml::String>(); t.x = p.x; t.y = p.y; t.h = e->GetBox().GetSize(Rml::BoxArea::Border).y;
            return t;
        };
        c.BindEventCallback("tiphover", [this, at](Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args) {
            tip_hover = at(args, ev);
            show_tip();
        });
        c.BindEventCallback("tipleave", [this](Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &) {
            tip_hover = {};
            show_tip();
        });
        c.BindEventCallback("tippin", [this, at](Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &args) {
            const TipAt t = at(args, ev);
            const bool same = tip_pin.key == t.key;
            tip_pin = same ? TipAt{} : t;
            if (same) tip_hover = {};      // a second click closes it, also with the mouse still on it
            show_tip();
            ev.StopPropagation();
        });
        c.BindEventCallback("tipclose", [this](Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &) {
            if (tip_open) close_tips();
        });
        c.BindEventCallback("section", [this](Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args) {
            if (!args.empty()) { section = args[0].Get<Rml::String>(); close_tips(); rebuild(); }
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

    bool ask_steamvr()       // true: it's running
    {
        const double up = hooks.steamvr_uptime ? hooks.steamvr_uptime() : 0;
        not_loaded = up > 30 && hooks.driver_loaded && hooks.driver_loaded() == 0;   // add-ons load in the first seconds
        return up >= 0;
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
    d->vr_up = d->ask_steamvr();
    d->read_dismissed();
    if (d->hooks.av1) d->av1_card = d->hooks.av1();
    d->refresh_files();
    if (d->headset.version.empty() || d->headset.removed) d->fold = "ssh";   // not installed yet: the first steps are open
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
    const bool sliders = d->sync_sliders(), tip = d->place_tip();
    if (sliders || tip) d->ctx->Update();
    d->in_update = false;
}

bool App::tick()
{
    double now = now_seconds();
    if (!d->settings.flush(now)) d->rebuild();   // shows the write error
    if (now >= d->next_poll) {
        d->next_poll = now + 0.25;
        const Av1 card = d->hooks.av1 ? d->hooks.av1() : Av1::Unknown;
        if (card != d->av1_card) { d->av1_card = card; d->rebuild(); }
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
        bool vr = d->ask_steamvr();
        bool changed = vr != d->vr_up || d->capture.file != before || s.live != d->status.live || s.mode != d->status.mode ||
                       std::fabs(s.our_ms - d->status.our_ms) > 0.005 || s.width != d->status.width ||
                       s.av1 != d->status.av1 || s.problems != d->status.problems ||
                       s.options_known != d->status.options_known || s.o_av1 != d->status.o_av1 || s.o_two_pass != d->status.o_two_pass ||
                       s.o_aq != d->status.o_aq || s.o_preset != d->status.o_preset || s.o_aq_strength != d->status.o_aq_strength || s.pyrowave_conflict != d->status.pyrowave_conflict ||
                       s.log_found != d->status.log_found || s.driver_version != d->status.driver_version ||
                       hs.version != d->headset.version || hs.when != d->headset.when || b != d->bundled;
        d->status = s;
        d->vr_up = vr;
        if (!vr || d->not_loaded) d->status.live = false;
        const std::string seen = d->headset_seen;
        d->note_headset();
        changed |= seen != d->headset_seen;
        if (changed || d->find_alerts() != d->alerts) d->rebuild();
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
    o += "\n# ---- Colour modes (Stream page): button label, description, latency line, short tag (what the ? shows, and the tag next to Colour)\n";
    for (const ModeDef &m : kModes) {
        std::string k = std::string("mode.") + m.id;
        line(k + ".label", m.label);
        line(k + ".description", m.desc);
        line(k + ".latency", m.cost);
        line(k + ".tag", m.tag);
    }
    o += "\n# ---- Cards (titles and what their ? shows; empty = no ?)\n";
    for (const CardDef &c : kCards) {
        line(std::string("card.") + c.id + ".title", c.title);
        line(std::string("card.") + c.id + ".description", c.sub);
    }
    o += "\n# ---- Settings: name, description and latency line (what the ? shows), short tag shown while it is on\n";
    std::vector<std::string> keys;
    for (const CardDef &c : kCards)
        for (const char *key : c.keys)
            if (!strcmp(key, "aqsel")) { keys.push_back("adaptive"); keys.push_back("aq"); }
            else keys.push_back(key);
    for (const std::string &key : keys) {
            const RowDef *r = row_def(key);
            if (!r) continue;
            std::string k = std::string("setting.") + key;
            line(k + ".name", r->label);
            line(k + ".description", r->hint);
            const CostDef *cd = cost_def(key);
            if (cd && cd->text[0]) line(k + ".latency", cd->text);
            for (const TagDef &t : kTags) if (key == t.key) line(k + ".tag", t.text);
        }
    o += "\n# ---- Page text from main.rml (Headset page, buttons) and the Colour row\n";
    line("rml.colour.title", "Colour");
    line("rml.colour.description", "Switches within a second, while streaming. Needs the headset part (Headset page).");
    for (auto &t : d->rml_texts) line(t.key, t.def);
    o += "\n# ---- Figures, status and messages\n";
    for (auto &kv : kText) line(kv.first, kv.second);
    o += "\n# ---- Problems: the red and amber boxes at the top (title, text, button)\n";
    for (const AlertDef &a : kAlerts) {
        const std::string k = std::string("alert.") + a.id;
        line(k + ".title", a.title);
        line(k + ".text", a.text);
        if (*a.button) line(k + ".button", a.button);
        if (*a.button2) line(k + ".button2", a.button2);
    }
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
