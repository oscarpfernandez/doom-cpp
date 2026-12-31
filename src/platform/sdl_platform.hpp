#pragma once

#include "core/config.hpp"
#include "game/game.hpp"
#include "render/framebuffer.hpp"
#include "sound/mixer.hpp"

#include <SDL.h>

namespace doom {

class SdlPlatform {
public:
    SdlPlatform();
    ~SdlPlatform();

    SdlPlatform(const SdlPlatform&) = delete;
    SdlPlatform& operator=(const SdlPlatform&) = delete;

    bool Initialize(const EngineConfig& config, SoundMixer& mixer, std::string* error_out = nullptr);
    void Shutdown();

    bool PollInput(InputState& out_input, bool& out_quit, bool is_playing,
                   bool console_open, SoundMixer& mixer);
    void SetFullscreen(bool fullscreen);
    void ReleaseMouseCapture();
    void Present(const Framebuffer& fb);
    uint64_t GetTicksMs() const;
    void DelayMs(uint32_t ms) const;

private:
    static void AudioCallback(void* userdata, Uint8* stream, int len);

    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* texture_ = nullptr;
    SDL_AudioDeviceID audio_dev_ = 0;
    bool initialized_ = false;
    bool mouse_captured_ = false;
    bool prev_fire_ = false;
};

} // namespace doom
