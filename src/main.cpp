#include "core/config.hpp"
#include "core/types.hpp"
#include "game/game.hpp"
#include "platform/sdl_platform.hpp"
#include "render/framebuffer.hpp"
#include "sound/music_backend.hpp"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {

void PrintUsage(const char* prog) {
    std::cout << "Usage: " << prog << " [options]\n"
              << "  --wad <path>            Load an IWAD/PWAD file (e.g. DOOM1.WAD)\n"
              << "  --map <name>            Map name inside WAD (e.g. E1M1, MAP01)\n"
              << "  --width <px>            Window width (default: 1280)\n"
              << "  --height <px>           Window height (default: 800)\n"
              << "  --fullscreen            Launch fullscreen\n"
              << "  --mute                  Disable audio output\n"
              << "  --music-engine <name>   Music synth (opl2, wavetable, chiptune)\n"
              << "  --gamma <0.5-2.5>       Gamma correction (default: 1.0)\n"
              << "  --brightness <-50..50>  Brightness offset percent (default: 0)\n"
              << "  --skill <1-5>           Skill level (1=ITYTD, 2=HNTR, 3=HMP, 4=UV, 5=NM)\n"
              << "  --play                  Skip title screen and start immediately\n"
              << "  --smoke-test            Run headless engine/renderer verification\n"
              << "  --dump-frame <path.ppm> Render N tics headless and save screenshot\n"
              << "  --dump-map <path.ppm>   Save automap screenshot\n"
              << "  --dump-tics <n>         Number of tics before screenshot (default: 10)\n"
              << "  --help                  Show this help message\n";
}

bool ParseArgs(int argc, char** argv, doom::EngineConfig& cfg) {
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            PrintUsage(argv[0]);
            return false;
        } else if (arg == "--wad" && i + 1 < argc) {
            cfg.wad_path = argv[++i];
        } else if (arg == "--map" && i + 1 < argc) {
            cfg.map_name = argv[++i];
        } else if (arg == "--width" && i + 1 < argc) {
            cfg.window_width = std::max(320, std::atoi(argv[++i]));
        } else if (arg == "--height" && i + 1 < argc) {
            cfg.window_height = std::max(200, std::atoi(argv[++i]));
        } else if (arg == "--fullscreen") {
            cfg.fullscreen = true;
        } else if (arg == "--mute") {
            cfg.mute_audio = true;
        } else if (arg == "--music-engine" && i + 1 < argc) {
            std::string eng = argv[++i];
            if (auto kind = doom::ParseMusicEngineName(eng)) {
                cfg.music_engine = static_cast<int>(*kind);
            } else {
                std::cerr << "Unknown music engine: " << eng
                          << " (expected: opl2, wavetable, chiptune)\n";
                return false;
            }
        } else if (arg == "--gamma" && i + 1 < argc) {
            cfg.gamma = std::max(0.5f, std::min(2.5f, std::strtof(argv[++i], nullptr)));
        } else if (arg == "--brightness" && i + 1 < argc) {
            int pct = std::max(-50, std::min(50, std::atoi(argv[++i])));
            cfg.brightness = static_cast<float>(pct) / 100.0f;
        } else if (arg == "--skill" && i + 1 < argc) {
            cfg.skill = std::max(1, std::min(5, std::atoi(argv[++i])));
        } else if (arg == "--play") {
            cfg.start_in_game = true;
        } else if (arg == "--smoke-test") {
            cfg.smoke_test = true;
            cfg.start_in_game = true;
        } else if (arg == "--dump-frame" && i + 1 < argc) {
            cfg.dump_frame_path = argv[++i];
            cfg.start_in_game = true;
        } else if (arg == "--dump-map" && i + 1 < argc) {
            cfg.dump_automap_path = argv[++i];
            cfg.start_in_game = true;
        } else if (arg == "--dump-tics" && i + 1 < argc) {
            cfg.dump_tics = std::max(1, std::atoi(argv[++i]));
        } else {
            std::cerr << "Unknown option: " << arg << "\n";
            PrintUsage(argv[0]);
            return false;
        }
    }
    return true;
}

int RunHeadlessMode(const doom::EngineConfig& cfg, doom::GameEngine& engine) {
    doom::Framebuffer fb(doom::kScreenWidth, doom::kScreenHeight);
    doom::InputState input{};

    // Step simulation and verify basic player movement, shooting, and rendering
    for (int t = 0; t < cfg.dump_tics; ++t) {
        input = {};
        if (cfg.smoke_test) {
            input.forward = (t >= 2 && t < 18);
            input.use_pressed = (t == 28);
            input.fire = (t == 36);
        }
        engine.Tick(input);
    }

    engine.Render(fb, 35);
    std::cout << "Headless render OK: " << engine.LastSubsectorsVisited() << " subsectors, "
              << engine.LastSegsVisited() << " segs, "
              << engine.LastSpritesDrawn() << " sprites, "
              << "player=(" << engine.Player().x << ", " << engine.Player().y
              << ", sector " << engine.Player().sector << "), "
              << "enemies=" << engine.EnemiesRemaining() << "/" << engine.TotalEnemies() << "\n";

    if (!cfg.dump_frame_path.empty()) {
        if (!fb.SavePPM(cfg.dump_frame_path)) {
            std::cerr << "Failed to save frame to " << cfg.dump_frame_path << "\n";
            return 1;
        }
        std::cout << "Saved frame screenshot to " << cfg.dump_frame_path << "\n";
    }

    if (!cfg.dump_automap_path.empty()) {
        engine.SetAutomapOpen(true);
        engine.Render(fb, 35);
        engine.SetAutomapOpen(false);
        if (!fb.SavePPM(cfg.dump_automap_path)) {
            std::cerr << "Failed to save automap to " << cfg.dump_automap_path << "\n";
            return 1;
        }
        std::cout << "Saved automap screenshot to " << cfg.dump_automap_path << "\n";
    }

    // Also test audio mixer produces finite non-silent output when SFX triggered
    if (cfg.smoke_test) {
        engine.Audio().Play(doom::SfxId::Shotgun, 0.9f);
        float buf[512 * 2] = {};
        engine.Audio().Mix(buf, 512);
        double energy = 0.0;
        for (float s : buf) energy += s * s;
        std::cout << "Audio mixer smoke test energy=" << energy << "\n";
        if (energy <= 1e-6) {
            std::cerr << "Audio mixer returned silence!\n";
            return 1;
        }
    }

    return 0;
}

} // namespace

int main(int argc, char** argv) {
    doom::EngineConfig cfg;
    if (!ParseArgs(argc, argv, cfg)) {
        return (argc > 1 && (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) ? 0 : 1;
    }

    doom::GameEngine engine(cfg);
    std::string err;
    if (!engine.Initialize(&err)) {
        std::cerr << "Initialization error: " << err << "\n";
        return 1;
    }

    // Headless mode (no SDL window required)
    if (cfg.smoke_test || !cfg.dump_frame_path.empty() || !cfg.dump_automap_path.empty()) {
        return RunHeadlessMode(cfg, engine);
    }

    doom::SdlPlatform platform;
    if (!platform.Initialize(cfg, engine.Audio(), &err)) {
        std::cerr << "Platform error: " << err << "\n";
        return 1;
    }

    doom::Framebuffer fb(doom::kScreenWidth, doom::kScreenHeight);

    using Clock = std::chrono::steady_clock;
    auto prev_time = Clock::now();
    auto fps_timer = prev_time;
    double accumulator = 0.0;
    int frame_count = 0;
    int current_fps = doom::kTicRate;

    doom::InputState pending_input{};
    bool running = true;
    bool need_render = true;

    while (running && !engine.ShouldQuit()) {
        auto now = Clock::now();
        double dt = std::chrono::duration<double>(now - prev_time).count();
        prev_time = now;
        if (dt > 0.1) dt = 0.1; // prevent spiral of death after stalls/focus loss
        accumulator += dt;

        doom::InputState frame_input;
        bool quit_evt = false;
        platform.PollInput(frame_input, quit_evt, engine.Mode() == doom::GameMode::Playing,
                           engine.IsConsoleOpen(), engine.Audio());
        if (quit_evt) running = false;

        // Latch all edge-triggered events so nothing is dropped between 35 Hz tics
        pending_input.MergeEdgesFrom(frame_input);

        bool stepped = false;
        bool instant_ui = false;

        // Toggle / handle drop-down developer console (~ / `) instantaneously on any frame
        if (pending_input.console_pressed || engine.IsConsoleOpen()) {
            engine.HandleConsoleInput(pending_input);
            pending_input.ClearEdges();
            // Keep accumulator bounded so closing the console never triggers a catch-up burst
            if (accumulator > doom::kTicDuration * 2.0) accumulator = doom::kTicDuration * 2.0;
            instant_ui = true;
        } else if (engine.Mode() != doom::GameMode::Playing) {
            bool has_menu_evt = pending_input.up_pressed || pending_input.down_pressed ||
                                pending_input.left_pressed || pending_input.right_pressed ||
                                pending_input.confirm_pressed || pending_input.pause_pressed ||
                                pending_input.restart_pressed || pending_input.use_pressed ||
                                pending_input.mouse_clicked || pending_input.mouse_moved;
            if (has_menu_evt) {
                engine.HandleMenuInput(pending_input);
                pending_input.ClearEdges();
                instant_ui = true;
            }
            // Classic DOOM 35 tics/sec fixed loop for animated Title backdrop
            while (accumulator >= doom::kTicDuration) {
                engine.Tick(doom::InputState{});
                accumulator -= doom::kTicDuration;
                stepped = true;
            }
        } else {
            // Classic DOOM 35 tics/sec fixed-timestep simulation loop (TICRATE = 35)
            // Edge-triggered actions fire on the first tic; held keys persist across catch-up tics.
            while (accumulator >= doom::kTicDuration) {
                engine.Tick(pending_input);
                pending_input.ClearEdges();
                accumulator -= doom::kTicDuration;
                stepped = true;
            }
            if (!stepped && pending_input.pause_pressed) {
                engine.Tick(pending_input);
                pending_input.ClearEdges();
                instant_ui = true;
            }
        }

        // Apply live fullscreen toggle from Settings menu immediately
        bool want_fs = false;
        if (engine.ConsumeFullscreenRequest(want_fs)) {
            platform.SetFullscreen(want_fs);
            instant_ui = true;
        }

        // Render & present strictly on 35 Hz tics (or instantaneous menu/console updates)
        if (stepped || instant_ui || need_render) {
            engine.Render(fb, current_fps);
            platform.Present(fb);
            need_render = false;
            ++frame_count;
        }

        double fps_elapsed = std::chrono::duration<double>(now - fps_timer).count();
        if (fps_elapsed >= 0.5) {
            current_fps = static_cast<int>(std::llround(static_cast<double>(frame_count) / fps_elapsed));
            frame_count = 0;
            fps_timer = now;
        }

        // Pace loop accurately toward the next 35 Hz tic without burning CPU
        double remaining_ms = (doom::kTicDuration - accumulator) * 1000.0;
        if (remaining_ms > 2.0) {
            platform.DelayMs(static_cast<uint32_t>(remaining_ms - 1.0));
        } else {
            platform.DelayMs(1);
        }
    }

    return 0;
}
