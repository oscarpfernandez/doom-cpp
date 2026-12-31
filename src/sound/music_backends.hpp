#pragma once

#include "sound/music_backend.hpp"

#include <array>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace doom {

// Built-in 48 kHz additive/wavetable General MIDI synthesizer with stereo chorus
// and room reverb. Zero external SoundFont required.
class WavetableMusicBackend final : public IMusicBackend {
public:
    WavetableMusicBackend();

    MusicEngineKind Kind() const override { return MusicEngineKind::Wavetable; }
    const char* Name() const override { return "WAVETABLE"; }
    bool LoadMus(const uint8_t* data, size_t size, const std::string& track_name = "") override;
    void Stop() override;
    bool IsPlaying() const override { return playing_.load(); }
    const std::string& CurrentTrack() const override { return current_track_; }
    void SetVolume(float volume) override;
    float Volume() const override { return volume_.load(); }
    void SetMuted(bool muted) override { muted_.store(muted); }
    void MixInto(float* out_stereo, int frames) override;

private:
    struct Channel {
        uint8_t instrument = 0;
        float volume = 1.0f;
        float pan = 0.0f;
        float pitch_bend = 0.0f;
    };

    struct Voice {
        bool active = false;
        bool releasing = false;
        bool percussion = false;
        int channel = 0;
        int note = 0;
        int instrument = 0;
        float velocity = 0.8f;
        float env = 0.0f;
        float age = 0.0f;
        double phase_a = 0.0;
        double phase_b = 0.0; // subtle stereo chorus detuned oscillator
        double freq = 440.0;
        uint32_t rng = 0xCAFEBABEu;
    };

    struct CombDelay {
        std::vector<float> buf;
        size_t pos = 0;
        float feedback = 0.36f;
        float damp = 0.0f;
        float Process(float in);
    };

    void HandleEvent(const MusEvent& ev);
    void TriggerNote(int ch, int note, int vol7);
    void ReleaseNote(int ch, int note);
    void UpdateChannelPitch(int ch);
    static float RenderInstrumentSample(const Voice& v, double dt);

    MusParser parser_;
    std::string current_track_;
    std::array<Channel, 16> channels_{};
    std::array<Voice, 28> voices_{};
    std::array<CombDelay, 2> combs_l_{};
    std::array<CombDelay, 2> combs_r_{};
    float lp_l_ = 0.0f;
    float lp_r_ = 0.0f;

    std::mutex mutex_;
    std::atomic<bool> playing_{false};
    std::atomic<bool> muted_{false};
    std::atomic<float> volume_{0.5f};
};

// Built-in 48 kHz retro pulse/triangle/saw/noise chiptune synthesizer.
class ChiptuneMusicBackend final : public IMusicBackend {
public:
    ChiptuneMusicBackend() = default;

    MusicEngineKind Kind() const override { return MusicEngineKind::Chiptune; }
    const char* Name() const override { return "CHIPTUNE"; }
    bool LoadMus(const uint8_t* data, size_t size, const std::string& track_name = "") override;
    void Stop() override;
    bool IsPlaying() const override { return playing_.load(); }
    const std::string& CurrentTrack() const override { return current_track_; }
    void SetVolume(float volume) override;
    float Volume() const override { return volume_.load(); }
    void SetMuted(bool muted) override { muted_.store(muted); }
    void MixInto(float* out_stereo, int frames) override;

private:
    struct Channel {
        uint8_t instrument = 0;
        float volume = 1.0f;
        float pan = 0.0f;
        float pitch_bend = 0.0f;
    };

    struct Voice {
        bool active = false;
        bool releasing = false;
        bool percussion = false;
        int channel = 0;
        int note = 0;
        int wave_kind = 0; // 0=25% pulse, 1=50% square, 2=triangle, 3=stepped saw
        float velocity = 0.8f;
        float env = 0.0f;
        float age = 0.0f;
        double phase = 0.0;
        double freq = 440.0;
        uint32_t rng = 0x2468ACE0u;
    };

    void HandleEvent(const MusEvent& ev);
    void TriggerNote(int ch, int note, int vol7);
    void ReleaseNote(int ch, int note);
    void UpdateChannelPitch(int ch);

    MusParser parser_;
    std::string current_track_;
    std::array<Channel, 16> channels_{};
    std::array<Voice, 16> voices_{};
    float lp_l_ = 0.0f;
    float lp_r_ = 0.0f;

    std::mutex mutex_;
    std::atomic<bool> playing_{false};
    std::atomic<bool> muted_{false};
    std::atomic<float> volume_{0.5f};
};

} // namespace doom
