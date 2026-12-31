#include "platform/sdl_platform.hpp"

#include "core/types.hpp"

#include <cstring>
#include <iostream>

namespace doom {

SdlPlatform::SdlPlatform() = default;

SdlPlatform::~SdlPlatform() {
    Shutdown();
}

void SdlPlatform::AudioCallback(void* userdata, Uint8* stream, int len) {
    auto* mixer = static_cast<SoundMixer*>(userdata);
    if (!mixer) {
        std::memset(stream, 0, static_cast<size_t>(len));
        return;
    }
    int frames = len / static_cast<int>(sizeof(float) * 2);
    mixer->Mix(reinterpret_cast<float*>(stream), frames);
}

bool SdlPlatform::Initialize(const EngineConfig& config, SoundMixer& mixer,
                             std::string* error_out) {
    Uint32 flags = SDL_INIT_VIDEO | SDL_INIT_AUDIO;
    if (SDL_Init(flags) != 0) {
        if (error_out) *error_out = std::string("SDL_Init failed: ") + SDL_GetError();
        return false;
    }
    initialized_ = true;

    Uint32 win_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    if (config.fullscreen) win_flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;

    window_ = SDL_CreateWindow("MOOD DOOM (C++17 + SDL2)",
                               SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               config.window_width, config.window_height, win_flags);
    if (!window_) {
        if (error_out) *error_out = std::string("SDL_CreateWindow failed: ") + SDL_GetError();
        return false;
    }

    renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer_) {
        renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!renderer_) {
        if (error_out) *error_out = std::string("SDL_CreateRenderer failed: ") + SDL_GetError();
        return false;
    }

    // Crisp pixel-art scaling
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    SDL_RenderSetLogicalSize(renderer_, kScreenWidth, kScreenHeight);
    SDL_StartTextInput();

    texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888,
                                 SDL_TEXTUREACCESS_STREAMING,
                                 kScreenWidth, kScreenHeight);
    if (!texture_) {
        if (error_out) *error_out = std::string("SDL_CreateTexture failed: ") + SDL_GetError();
        return false;
    }

    // Audio setup (non-fatal if audio device unavailable)
    if (!config.mute_audio) {
        SDL_AudioSpec want{};
        want.freq = kAudioSampleRate;
        want.format = AUDIO_F32SYS;
        want.channels = kAudioChannels;
        want.samples = 1024;
        want.callback = &SdlPlatform::AudioCallback;
        want.userdata = &mixer;

        SDL_AudioSpec have{};
        audio_dev_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
        if (audio_dev_ == 0) {
            std::cerr << "Warning: SDL_OpenAudioDevice failed (" << SDL_GetError()
                      << "); continuing muted.\n";
        } else {
            SDL_PauseAudioDevice(audio_dev_, 0);
        }
    }

    return true;
}

void SdlPlatform::Shutdown() {
    if (mouse_captured_) {
        SDL_SetRelativeMouseMode(SDL_FALSE);
        mouse_captured_ = false;
    }
    if (audio_dev_ != 0) {
        SDL_CloseAudioDevice(audio_dev_);
        audio_dev_ = 0;
    }
    if (texture_) {
        SDL_DestroyTexture(texture_);
        texture_ = nullptr;
    }
    if (renderer_) {
        SDL_DestroyRenderer(renderer_);
        renderer_ = nullptr;
    }
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
    if (initialized_) {
        SDL_Quit();
        initialized_ = false;
    }
}

void SdlPlatform::SetFullscreen(bool fullscreen) {
    if (!window_) return;
    SDL_SetWindowFullscreen(window_, fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
}

void SdlPlatform::ReleaseMouseCapture() {
    if (mouse_captured_) {
        SDL_SetRelativeMouseMode(SDL_FALSE);
        mouse_captured_ = false;
    }
}

bool SdlPlatform::PollInput(InputState& out, bool& out_quit, bool is_playing,
                            bool console_open, SoundMixer& mixer) {
    out = InputState{};
    out_quit = false;

    if ((!is_playing || console_open) && mouse_captured_) {
        ReleaseMouseCapture();
    }

    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
            case SDL_QUIT:
                out_quit = true;
                break;

            case SDL_TEXTINPUT:
                if (console_open) {
                    for (const char* p = ev.text.text; *p != '\0'; ++p) {
                        if (*p == '`' || *p == '~') continue;
                        if (static_cast<unsigned char>(*p) >= 32 &&
                            static_cast<unsigned char>(*p) <= 126) {
                            out.console_text.push_back(*p);
                        }
                    }
                }
                break;

            case SDL_MOUSEBUTTONDOWN:
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    if (is_playing && !console_open && !mouse_captured_) {
                        SDL_SetRelativeMouseMode(SDL_TRUE);
                        mouse_captured_ = true;
                    } else if (!is_playing && !console_open && renderer_) {
                        float lx = 0.0f, ly = 0.0f;
                        SDL_RenderWindowToLogical(renderer_, ev.button.x, ev.button.y, &lx, &ly);
                        out.mouse_x = static_cast<int>(lx);
                        out.mouse_y = static_cast<int>(ly);
                        out.mouse_clicked = true;
                    }
                }
                break;

            case SDL_MOUSEMOTION:
                if (is_playing && !console_open && mouse_captured_) {
                    out.mouse_dx += static_cast<double>(ev.motion.xrel);
                } else if (!is_playing && !console_open && renderer_) {
                    float lx = 0.0f, ly = 0.0f;
                    SDL_RenderWindowToLogical(renderer_, ev.motion.x, ev.motion.y, &lx, &ly);
                    out.mouse_x = static_cast<int>(lx);
                    out.mouse_y = static_cast<int>(ly);
                    out.mouse_moved = true;
                }
                break;

            case SDL_KEYDOWN:
                if (ev.key.keysym.sym == SDLK_BACKQUOTE) {
                    if (!ev.key.repeat) out.console_pressed = true;
                    break;
                }
                if (console_open) {
                    switch (ev.key.keysym.sym) {
                        case SDLK_ESCAPE:
                            if (!ev.key.repeat) out.console_pressed = true;
                            break;
                        case SDLK_RETURN:
                        case SDLK_KP_ENTER:
                            if (!ev.key.repeat) out.confirm_pressed = true;
                            break;
                        case SDLK_BACKSPACE:
                            out.backspace_pressed = true;
                            break;
                        case SDLK_UP:
                            out.up_pressed = true;
                            break;
                        case SDLK_DOWN:
                            out.down_pressed = true;
                            break;
                        default: break;
                    }
                    break;
                }
                if (ev.key.repeat && is_playing) break;
                switch (ev.key.keysym.sym) {
                    case SDLK_ESCAPE:
                        if (mouse_captured_) {
                            ReleaseMouseCapture();
                        }
                        out.pause_pressed = true;
                        break;
                    case SDLK_RETURN:
                    case SDLK_KP_ENTER:
                        out.confirm_pressed = true;
                        break;
                    case SDLK_UP:
                    case SDLK_w:
                        out.up_pressed = true;
                        break;
                    case SDLK_DOWN:
                    case SDLK_s:
                        out.down_pressed = true;
                        break;
                    case SDLK_LEFT:
                    case SDLK_a:
                        out.left_pressed = true;
                        break;
                    case SDLK_RIGHT:
                    case SDLK_d:
                        out.right_pressed = true;
                        break;
                    case SDLK_SPACE:
                    case SDLK_e:
                    case SDLK_f:
                        out.use_pressed = true;
                        if (!is_playing) out.confirm_pressed = true;
                        break;
                    case SDLK_TAB:
                        out.automap_pressed = true;
                        break;
                    case SDLK_r:
                        out.restart_pressed = true;
                        break;
                    case SDLK_F5:
                        out.save_pressed = true;
                        break;
                    case SDLK_F9:
                        out.load_pressed = true;
                        break;
                    case SDLK_m:
                        mixer.SetMuted(!mixer.IsMuted());
                        break;
                    case SDLK_1: out.weapon_select = 0; break;
                    case SDLK_2: out.weapon_select = 1; break;
                    case SDLK_3: out.weapon_select = 2; break;
                    case SDLK_4: out.weapon_select = 3; break;
                    case SDLK_5: out.weapon_select = 4; break;
                    case SDLK_6: out.weapon_select = 5; break;
                    case SDLK_7: out.weapon_select = 6; break;
                    default: break;
                }
                if (is_playing && ev.key.keysym.sym >= SDLK_a && ev.key.keysym.sym <= SDLK_z) {
                    out.typed_chars.push_back(static_cast<char>('A' + (ev.key.keysym.sym - SDLK_a)));
                }
                break;

            default:
                break;
        }
    }

    // Continuous keyboard & mouse state (suppressed while console is open)
    if (console_open) {
        return true;
    }
    const Uint8* keys = SDL_GetKeyboardState(nullptr);
    out.forward      = keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP];
    out.backward     = keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN];
    out.strafe_left  = keys[SDL_SCANCODE_A];
    out.strafe_right = keys[SDL_SCANCODE_D];
    out.turn_left    = keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_Q];
    out.turn_right   = keys[SDL_SCANCODE_RIGHT];
    out.run          = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];

    Uint32 mouse_buttons = SDL_GetMouseState(nullptr, nullptr);
    bool mouse_fire = (mouse_buttons & SDL_BUTTON(SDL_BUTTON_LEFT)) != 0;
    bool key_fire = keys[SDL_SCANCODE_LCTRL] || keys[SDL_SCANCODE_RCTRL] || keys[SDL_SCANCODE_Z];
    out.fire = key_fire || (is_playing && mouse_captured_ && mouse_fire);
    prev_fire_ = out.fire;

    return true;
}

void SdlPlatform::Present(const Framebuffer& fb) {
    if (!renderer_ || !texture_) return;
    SDL_UpdateTexture(texture_, nullptr, fb.Data(), fb.Width() * static_cast<int>(sizeof(uint32_t)));
    SDL_RenderClear(renderer_);
    SDL_RenderCopy(renderer_, texture_, nullptr, nullptr);
    SDL_RenderPresent(renderer_);
}

uint64_t SdlPlatform::GetTicksMs() const {
    return SDL_GetTicks64();
}

void SdlPlatform::DelayMs(uint32_t ms) const {
    SDL_Delay(ms);
}

} // namespace doom
