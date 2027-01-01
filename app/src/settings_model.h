// RuBi app - settings.txt, the driver's log, and Steam Link's latency captures.
// Based on the Steam Link Pyrowave app (same author, MIT).
// SPDX-License-Identifier: MIT
#pragma once
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace rubi {

// %LOCALAPPDATA%\RuBi\ on Windows (created if missing); $RUBI_DATA_DIR or ./data/ elsewhere.
std::filesystem::path data_dir();

// settings.txt as numbers. Text values map to numbers: mode off=-1 422=1 444=3 444f=4.
class Settings {
public:
    explicit Settings(std::filesystem::path dir);

    bool poll();   // re-reads settings.txt if another program changed it; true if a value changed
    double get(const std::string &key) const;
    double def(const std::string &key) const;
    void set(const std::string &key, double v);   // written by flush() a moment later
    void reset(const std::vector<std::string> &keys);
    void reset_all();
    bool flush(double now_s, double delay_s = 0.15);
    const std::filesystem::path &path() const { return path_; }
    const std::string &last_error() const { return error_; }
    bool exists() const;

private:
    bool load();
    bool write();
    std::filesystem::path dir_, path_;
    std::map<std::string, double> vals_, defaults_;
    std::vector<std::string> order_;
    std::vector<std::pair<std::string, std::string>> unknown_;   // other key=value lines, kept as they were
    std::filesystem::file_time_type mtime_{};
    bool have_mtime_ = false, dirty_ = false;
    double dirty_since_ = 0;
    std::string error_;
};

// What the driver's log (logs\rubi.log) says about the current session.
struct Status {
    bool log_found = false;
    bool live = false;               // the encoder is open: a stream started and "encoder destroyed" hasn't followed
    std::string driver_version;      // from "driver X loaded"
    std::string mode;                // "4:4:4 in the gaze insets", "4:2:2", ... (last summary or reconfigure line)
    int width = 0, height = 0, packed_height = 0;
    double our_ms = -1, our_max_ms = -1; // RuBi's part of each encode
    bool pyrowave_conflict = false;  // "Steam Link Pyrowave is loaded in SteamVR: staying out"
    bool adaptive_ready = false;
    int pacing_on = 0;               // "[vrlink patch] ... on" lines since the last load
    bool av1 = false;                // this stream is sent as AV1
    std::string av1_problem;         // why it isn't although AV1 was chosen
    bool options_known = false;      // what this stream started with, for the settings that wait for the next one
    int o_av1 = 0, o_preset = 0, o_two_pass = 0, o_aq = 0, o_aq_strength = 0;
    // 1.1.2: what went wrong, by name (kAlerts in ui.cpp says it in words) -> the log line behind it
    std::map<std::string, std::string> problems;
    double multiplier = 1;           // the one in force, and how the link copes with it (pc/driver/link_health.h)
    int link_dips = 0, link_restarts = 0;   // 10 s stretches with a lowered target, and encoder restarts, at this multiplier
    bool headset_works = false;      // AV1 has been running for 30 s without a restart: it can't without the headset part
    bool link_struggling = false;    // too many of them close together
};
Status read_status(const std::filesystem::path &dir);
Status parse_log(const std::string &text);

// The colour mode a stream of this size gets when `mode` is chosen (the same rules as mode_for in the driver); -1 = 4:2:0.
int mode_at(int mode, int w, int h);
// The widest stream a colour mode works with.
int mode_max_width(int mode);

// headset.txt, written by Install-Frame.ps1 after it installs or removes the headset part.
struct HeadsetState {
    std::string version;   // headset package version installed from this PC ("" = none / not known)
    std::string when;      // date and time of that install or removal
    bool removed = false;
    bool needs_restart = false;   // installed, but the Frame wasn't restarted at the end
};
HeadsetState read_headset_state(const std::filesystem::path &dir);

// The headset package shipped with this install: <install dir>\frame\SteamLinkPyrowave-Frame-<version>.tar.gz
std::string bundled_headset_version(const std::filesystem::path &install_dir);

// vrlink's per-frame timing capture (Steam\logs\vrlink_aftm_<date>-<time>.csv, ~28 s of frames, microseconds),
// written now and then during a session. Medians over the second half of the newest capture.
struct LatencyCapture {
    bool valid = false;
    std::string when, file;
    int frames = 0;
    double total_ms = 0;    // WGP Release -> Submit Illumination (render to photon, incl. the Frame's wait to show it)
    double decoded_ms = 0;  // WGP Release -> Decode End: what Steam Link's debug graph adds up as its total
    double pc_ms = 0;       // WGP Release -> Send End
    double net_ms = 0;      // Send End -> Receive
    double decode_ms = 0;   // Decode Start -> Decode End (incl. the headset's full colour rebuild)
    double display_ms = 0;  // Decode End -> Submit Illumination
};
std::filesystem::path steam_logs_dir();   // $RUBI_STEAM_LOGS overrides
const LatencyCapture &read_latest_capture(const std::filesystem::path &logs_dir, LatencyCapture &cache);

double now_seconds();

} // namespace rubi
