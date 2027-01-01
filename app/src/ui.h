// RuBi app - the UI (RmlUi). Desktop window only.
// Based on the Steam Link Pyrowave app (same author, MIT).
// SPDX-License-Identifier: MIT
#pragma once
#include <functional>
#include <memory>
#include <string>
#include "av1_support.h"

namespace Rml { class Context; }

namespace rubi {

struct PlatformHooks {
    std::function<void(const std::string &)> open_path;        // open a file or folder in Explorer
    std::function<void(const std::string &)> run_headset;      // "install" / "uninstall": opens the headset installer
    std::function<double()> steamvr_uptime;                   // seconds vrserver.exe has been running; 0 = running, not known how
                                                                // long; below 0 = not running (nullptr: assume it is)
    std::function<int()> driver_loaded;                       // SteamVR has RuBi's driver loaded: 1 yes, 0 no, -1 not known
    std::function<void()> attention;                            // a new problem came up: flash the window if it's in the background
    std::function<Av1()> av1;                                  // what this PC's card can do; called often, so keep it cheap
    std::string install_dir;                                    // where the app is installed (frame\ sits next to app\)
    std::string version;
};

class App {
public:
    App(Rml::Context *ctx, const std::string &assets_dir, PlatformHooks hooks);
    ~App();
    bool ok() const;
    static bool load_fonts(const std::string &assets_dir);
    bool tick();             // polls files; true if the page needs a redraw
    void update_context();   // Context::Update without treating layout changes as user input
    void show(const std::string &section);
    bool dump_texts(const std::string &path) const;   // writes every text as a text.txt (built-in or current wording)

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace rubi
