// RuBi app - the UI. See ui.h.
// Based on the Steam Link Pyrowave app (same author, MIT).
// SPDX-License-Identifier: MIT
#include "ui.h"

#include <RmlUi/Core.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

#include "settings_model.h"

namespace rubi {

namespace {

enum class Fmt { F2, Int, Signed, Auto0, Preset, Tuning, Prio };

struct RowDef {
    const char *key;
    const char *label;
    const char *hint;
    bool toggle;
    float min, max, step;
    Fmt fmt;
};

const RowDef kRows[] = {
    {"luma_adjust", "Luma adjustment",
     "Corrects each pixel's brightness for how the headset rebuilds colour, so saturated edges and thin coloured lines "
     "don't turn dark. Used with 4:2:2; costs no bitrate.", true, 0, 1, 1, Fmt::Int},
    {"colour_qp", "Colour quality offset",
     "Shifts bits between colour and brightness in the packed picture. Positive gives colour fewer bits and brightness "
     "more; negative the other way. 0 is a good start.", false, -10, 20, 1, Fmt::Signed},
    {"adaptive", "Adaptive quality",
     "Measures detail across the picture on the GPU: flat areas (sky, walls, gradients) get more bits, busy detail "
     "fewer, where artefacts are harder to see. Live, with a full colour mode on (not with Off). Use this or NVENC's "
     "AQ below, not both.", true, 0, 1, 1, Fmt::Int},
    {"adaptive_strength", "Adaptive strength", "How far adaptive quality moves bits around. 1.0 is the default; try 0.5 to 1.5.",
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
    {"tuning", "Encoder tuning",
     "Steam Link already uses ultra-low-latency. Other tunings are slower. Next stream start.", false, 0, 3, 1, Fmt::Tuning},
    {"two_pass", "Two-pass encoding",
     "A quick quarter-size first look at each frame before encoding it: better bit allocation, but more encode "
     "time (measured with colour Off; likely more with the taller full colour picture). Next stream start.", true, 0, 1, 1, Fmt::Int},
    {"aq", "NVENC adaptive quantisation",
     "NVENC's own adaptive quality: much slower than Adaptive quality above (measured in a detailed Half-Life: Alyx "
     "scene). Use one or the other. Next stream start.", true, 0, 1, 1, Fmt::Int},
    {"aq_strength", "NVENC AQ strength", "1 to 15; Auto lets NVENC choose.", false, 0, 15, 1, Fmt::Auto0},
};

// Latency cost shown next to each setting (README "What each setting costs"): level none / low / mild / high / unknown
struct CostDef { const char *key, *level, *text; };
const CostDef kCosts[] = {
    {"luma_adjust", "none", "Latency: none on its own"},
    {"colour_qp", "none", "Latency: none"},
    {"adaptive", "low", "Latency: low, about +0.1 ms"},
    {"adaptive_strength", "none", "Latency: none on its own"},
    {"faster_recovery", "none", "Latency: none"},
    {"no_slow_reset", "none", "Latency: none"},
    {"two_pass", "mild", "Latency: mild, +0.7 ms encode or more"},
    {"aq", "high", "Latency: high, about +5.5 ms"},
    {"aq_strength", "", ""},
    {"gpu_priority", "unknown", "Latency: not measured yet"},
    {"preset", "unknown", "Latency: not measured yet"},
    {"tuning", "unknown", "Latency: not measured yet"},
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
    const char *section, *title, *sub;
    std::vector<const char *> keys;
};
const std::vector<CardDef> kCards = {
    {"picture", "Quality", "Optional, all off by default. Adaptive quality is the one to try first: it costs almost no time.",
     {"adaptive", "two_pass", "aq", "aq_strength"}},
    {"picture", "Smoothness",
     "Optional changes to Steam Link's own pacing, the same ones Steam Link Pyrowave offers, made in memory "
     "while Steam Link runs. If another tool already changes Steam Link's pacing, set these in one place only.",
     {"faster_recovery", "no_slow_reset"}},
    {"advanced", "Colour fine tuning", "Live. The defaults are a good place to stay.",
     {"luma_adjust", "colour_qp", "adaptive_strength"}},
    {"advanced", "Encoder",
     "Experimental. Steam Link's own encoder settings are already tuned for low latency; most of these trade "
     "latency for quality. Options marked \"next stream start\" need the stream restarted (reconnect the Frame or "
     "restart SteamVR) before they do anything.",
     {"gpu_priority", "preset", "tuning"}},
};

struct ModeDef { int value; const char *id, *label, *desc; bool rec; const char *cost_level, *cost; };
const ModeDef kModes[] = {
    {-1, "off", "Off",
     "Steam Link's normal 4:2:0 picture. The driver stays loaded and passes every frame through untouched, so "
     "adaptive quality and GPU priority do nothing either. The pacing switches and encoder options still apply.", false,
     "none", "Latency: none (stock Steam Link)"},
    {1, "422", "4:2:2",
     "Twice the colour detail of a normal stream, everywhere.", false, "mild", "Latency: mild, about +2.7 ms over Off"},
    {4, "444f", "4:4:4 Foveated",
     "Recommended, and the default. Full colour detail in the sharp area where you look, Steam Link's normal colour "
     "around it. The same colour where it counts as 4:4:4, for less bitrate and headset work. Streams up to 1344 wide; "
     "wider ones use 4:2:2.", true, "mild", "Latency: mild, about +2 ms over Off \xC2\xB7 headset battery about +1.4 W"},
    {3, "444", "4:4:4",
     "Full colour detail everywhere, for the most bitrate and headset work. Streams up to 1024 wide; wider ones use "
     "4:2:2.", false, "mild", "Latency: mild, about +2 ms over Off"},
};

// the driver's log names ("4:4:4 in the gaze insets") in the app's terms
std::string mode_label(const std::string &m)
{
    return m.find("gaze insets") != std::string::npos ? "4:4:4 Foveated" : m;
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
    case Fmt::Auto0: return v <= 0 ? std::string("Auto") : fmt("%.0f", v);
    case Fmt::Preset: return v <= 0 ? std::string("Steam Link's") : fmt("P%.0f", v);
    case Fmt::Tuning: return v >= 2.5 ? "Ultra low latency" : v >= 1.5 ? "Low latency" : v >= 0.5 ? "High quality" : "Steam Link's";
    case Fmt::Prio: return v == 0 ? std::string("Leave") : fmt("%+.0f", v);
    }
    return fmt("%g", v);
}

struct Row {
    Rml::String key, label, hint, display, btn, cost, costc;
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
        r.label = d->label;
        r.hint = d->hint;
        r.slider = !d->toggle;
        if (const CostDef *c = cost_def(d->key)) { r.cost = c->text; r.costc = c->level; }
        double v = settings.get(d->key);
        if (d->toggle) {
            r.on = v > 0.5;
            r.display = r.on ? "On" : "Off";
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
        if (!is_def(d->key)) r.btn = "Default";
        else if (it != mine.end() && std::fabs(it->second - settings.def(d->key)) > 1e-6) r.btn = "Mine";
        return r;
    }

    void rebuild()
    {
        nav.clear();
        for (const SectionDef &s : kSections) {
            nav.push_back({s.id, s.nav, section == s.id});
            if (section == s.id) title = s.title;
        }
        double mode = settings.get("mode");
        modes.clear();
        for (const ModeDef &m : kModes) {
            bool on = std::fabs(mode - m.value) < 0.5;
            modes.push_back({m.id, m.label, on, m.rec});
            if (on) { mode_desc = m.desc; mode_cost = m.cost; mode_costc = m.cost_level; }
        }
        cards.clear();
        for (const CardDef &c : kCards) {
            if (section != c.section) continue;
            Card card{c.title, c.sub, {}};
            for (const char *k : c.keys) card.rows.push_back(make_row(k));
            cards.push_back(std::move(card));
        }

        const char *dash = "\xE2\x80\x94";
        streaming = status.live && vr_up;
        if (!streaming) status.live = false;   // the stats below follow
        stats.clear();
        stats.push_back({"Stream latency", capture.valid ? fmt("%.1f", capture.decoded_ms) : dash, capture.valid ? "ms" : "",
                         capture.valid ? "game to decoded, as in the debug graph \xC2\xB7 " + capture.when
                                       : "after Steam Link's next timing capture", true});
        stats.push_back({"Full colour on the PC", status.live && status.our_ms >= 0 ? fmt("%.2f", status.our_ms) : dash,
                         status.live && status.our_ms >= 0 ? "ms" : "",
                         status.live && status.our_max_ms >= 0 ? fmt("of each encode \xC2\xB7 max %.1f ms", status.our_max_ms)
                                                               : "added to each encode", false});
        stats.push_back({"Headset decode", capture.valid ? fmt("%.1f", capture.decode_ms) : dash, capture.valid ? "ms" : "",
                         "incl. the colour rebuild", false});
        stats.push_back({"Stream", status.width ? fmt("%.0f", status.width) + "\xC3\x97" + fmt("%.0f", status.height) : dash,
                         "", status.live && !status.mode.empty() ? mode_label(status.mode) : "Steam Link's picture size", false});
        latency_line = capture.valid ? std::string("Steam Link timing capture, ") + capture.when +
                                           fmt(" (medians): PC %.1f ms", capture.pc_ms) + fmt(" \xC2\xB7 network %.1f", capture.net_ms) +
                                           fmt(" \xC2\xB7 headset decode %.1f", capture.decode_ms) +
                                           fmt(" \xC2\xB7 %.1f ms game to decoded. ", capture.decoded_ms) +
                                           fmt("Steam Link expects the Frame to show it %.1f ms after that", capture.display_ms) +
                                           fmt(" (%.1f ms game to photon). Compare modes in the same spot.", capture.total_ms)
                                     : std::string();

        // driver state
        warning.clear();
        if (!status.log_found)
            warning = "The driver hasn't run yet. Start SteamVR with Steam Link: the driver loads with it.";
        else if (status.pyrowave_conflict)
            warning = "Steam Link Pyrowave is also installed and loaded, so RuBi is staying out of the way. "
                      "Use one or the other: disable one of them in SteamVR's Startup / Shutdown > Manage Add-ons.";
        notice = status.notice;
        footer_title = streaming ? "Streaming" : status.log_found ? "Not streaming" : "Driver not started yet";
        footer_sub = streaming ? (status.mode.empty() ? std::string("Settings apply within a second.")
                                                        : mode_label(status.mode) + ". Settings apply within a second.")
                                 : "Settings are saved and apply when a stream starts.";

        // headset part
        can_install = !bundled.empty();
        if (headset.removed)
            headset_line = "Removed from the headset" + (headset.when.empty() ? std::string() : " on " + headset.when) + ".";
        else if (!headset.version.empty())
            headset_line = "Version " + headset.version + " installed from this PC" +
                           (headset.when.empty() ? std::string() : " on " + headset.when) + ".";
        else
            headset_line = "Not installed from this PC yet.";
        if (!can_install)
            headset_sub = "The headset package is missing from this install. Reinstall RuBi.";
        else if (!headset.version.empty() && !headset.removed && headset.version != bundled)
            headset_sub = "This PC has version " + bundled + ": install it to update the headset.";
        else
            headset_sub = "This PC has version " + bundled + ".";
        about = "App and driver " + hooks.version +
                (status.driver_version.empty() || status.driver_version == hooks.version
                     ? std::string()
                     : " (the driver that last ran was " + status.driver_version + ": restart SteamVR)") +
                ". Headset part: Steam Link Pyrowave's Frame package" + (bundled.empty() ? "" : " " + bundled) + ".";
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
    d->status = read_status(d->dir);
    d->vr_up = d->hooks.steamvr_running ? d->hooks.steamvr_running() : true;
    d->refresh_files();
    read_latest_capture(d->steam_logs, d->capture);
    d->rebuild();
    if (!d->build_model()) return;
    d->doc = ctx->LoadDocument(assets_dir + "/main.rml");
    if (d->doc) d->doc->Show();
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

void App::show(const std::string &id)
{
    d->section = id;
    d->rebuild();
}

} // namespace rubi
