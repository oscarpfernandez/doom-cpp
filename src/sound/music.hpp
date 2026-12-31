#pragma once

#include "sound/music_backend.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace doom {

// Clean-room 48 kHz OPL2 2-operator FM synthesizer using DOOM's native GENMIDI
// (#OPL_II#) instrument bank + stereo room reverb.
class MusicPlayer final : public IMusicBackend {
public:
    MusicPlayer();

    MusicEngineKind Kind() const override { return MusicEngineKind::Opl2; }
    const char* Name() const override { return "OPL2 FM"; }

    bool LoadBank(const uint8_t* data, size_t size) override { return LoadGenMidi(data, size); }
    bool HasBank() const override { return has_genmidi_; }
    bool LoadGenMidi(const uint8_t* data, size_t size);
    bool HasGenMidi() const { return has_genmidi_; }

    bool LoadMus(const uint8_t* data, size_t size, const std::string& track_name = "") override;
    void Stop() override;
    bool IsPlaying() const override { return playing_.load(); }
    const std::string& CurrentTrack() const override { return current_track_; }

    void SetVolume(float volume) override;
    float Volume() const override { return volume_.load(); }
    void SetMuted(bool muted) override { muted_.store(muted); }

    // Additive stereo mix into `out_stereo` (frames * 2 floats)
    void MixInto(float* out_stereo, int frames) override;

private:
    struct OplOp {
        double mult = 1.0;
        double attack_rate = 100.0;
        double decay_rate = 4.0;
        double sustain_level = 0.5;
        double release_rate = 6.0;
        bool sustain_flag = true;
        int wave = 0;       // 0..3 OPL2 waveforms
        float level = 1.0f; // linear gain from 0.75 dB/step attenuation
    };

    struct OplVoiceDef {
        OplOp mod;
        OplOp car;
        int feedback = 0;    // 0..7
        bool additive = false;
        int note_offset = 0;
    };

    struct GenMidiInstrument {
        uint16_t flags = 0;
        uint8_t fine_tuning = 128;
        uint8_t fixed_note = 0;
        OplVoiceDef voices[2]{};
    };

    struct OpRuntime {
        enum class Stage : uint8_t { Off, Attack, Decay, Sustain, Release };
        Stage stage = Stage::Off;
        float env = 0.0f;
        double phase = 0.0;
        float prev1 = 0.0f;
        float prev2 = 0.0f;
    };

    struct ChannelState {
        uint8_t instrument = 0; // GM program 0..127
        float volume = 1.0f;    // 0..1
        float pan = 0.0f;       // -1..1
        float pitch_bend = 0.0f; // semitones
    };

    struct SynthVoice {
        bool active = false;
        bool releasing = false;
        bool percussion = false;
        bool use_opl = false;
        int channel = 0;
        int note = 0;
        int instrument = 0;
        int sub_voice = 0; // 0 or 1 for double-voice GENMIDI instruments
        double detune_semitones = 0.0;
        float velocity = 0.8f;
        float age = 0.0f;
        double phase = 0.0;
        double freq = 440.0;
        OplVoiceDef opl_def{};
        OpRuntime mod_rt{};
        OpRuntime car_rt{};
        uint32_t rng = 0x13579BDFu;
    };

    // Lightweight stereo feedback comb reverb for studio space
    struct CombDelay {
        std::vector<float> buf;
        size_t pos = 0;
        float feedback = 0.35f;
        float damp_state = 0.0f;
        float Process(float in) {
            float out = buf[pos];
            damp_state = out * 0.65f + damp_state * 0.35f;
            buf[pos] = in + damp_state * feedback;
            if (++pos >= buf.size()) pos = 0;
            return out;
        }
    };

    void ResetPlayback();
    void HandleMusEvent(const MusEvent& ev);
    void TriggerNote(int channel, int note, int volume_7bit);
    void SpawnVoice(int channel, int note, int volume_7bit, int inst_idx,
                    int sub_voice, double detune_st, bool is_perc);
    void ReleaseNote(int channel, int note);
    void AdvanceVoicePitch(int channel);
    static float OplWave(double phase, int wave);
    static OplOp DecodeOplOp(uint8_t ch, uint8_t ad, uint8_t sr, uint8_t wave, uint8_t lvl);
    static void StepOpEnv(OpRuntime& rt, const OplOp& op, float dt, bool releasing);

    MusParser parser_;

    bool has_genmidi_ = false;
    std::array<GenMidiInstrument, 175> genmidi_{}; // 128 melodic + 47 percussion (notes 35..81)

    std::string current_track_;
    std::array<ChannelState, 16> channels_{};
    std::array<SynthVoice, 32> voices_{}; // 32 voices supports dual-voice GENMIDI layers!

    // Stereo reverb lines & subtle output low-pass filter
    std::array<CombDelay, 2> combs_l_{};
    std::array<CombDelay, 2> combs_r_{};
    float lp_l_ = 0.0f;
    float lp_r_ = 0.0f;

    std::mutex mutex_;
    std::atomic<bool> playing_{false};
    std::atomic<bool> muted_{false};
    std::atomic<float> volume_{0.5f};
};

} // namespace doom
