#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace doom {

enum class MusicEngineKind : int {
    Opl2 = 0,      // Built-in 48 kHz GENMIDI 2-operator OPL2 FM synthesizer (default)
    Wavetable = 1, // Built-in 48 kHz harmonic wavetable/additive GM synth + chorus & reverb
    Chiptune = 2,  // Built-in 48 kHz retro pulse/triangle/saw/noise synth
    Count = 3,
};

inline const char* GetMusicEngineName(MusicEngineKind kind) {
    switch (kind) {
        case MusicEngineKind::Opl2:      return "OPL2 FM";
        case MusicEngineKind::Wavetable: return "WAVETABLE";
        case MusicEngineKind::Chiptune:  return "CHIPTUNE";
        default:                         return "OPL2 FM";
    }
}

inline std::optional<MusicEngineKind> ParseMusicEngineName(const std::string& raw) {
    std::string s;
    s.reserve(raw.size());
    for (char c : raw) {
        s.push_back(static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c));
    }
    if (s == "0" || s == "opl2" || s == "opl" || s == "fm" || s == "adlib") {
        return MusicEngineKind::Opl2;
    }
    if (s == "1" || s == "wavetable" || s == "wave" || s == "gm" || s == "synth") {
        return MusicEngineKind::Wavetable;
    }
    if (s == "2" || s == "chiptune" || s == "chip" || s == "retro" || s == "pc") {
        return MusicEngineKind::Chiptune;
    }
    return std::nullopt;
}

// Shared event representation emitted by DMX MUS tracks (140 Hz clock).
struct MusEvent {
    enum class Type : uint8_t {
        NoteOff = 0,
        NoteOn = 1,
        PitchBend = 2,
        System = 3,
        Controller = 4,
        End = 6,
    };
    Type type = Type::End;
    int channel = 0; // 0..14 melodic, 15 percussion
    int data1 = 0;   // note / controller / pitch bend (0..255)
    int data2 = 0;   // velocity (-1 if omitted) / controller value
    bool has_volume = false;
};

// Clean-room DMX MUS stream parser shared by all music backends.
class MusParser {
public:
    bool Load(const uint8_t* data, size_t size);
    void Reset();
    void Clear();
    bool IsLoaded() const { return !data_.empty() && score_end_ > score_off_; }

    // Advances timing by `sample_step` samples (typically 1.0) and emits all due events.
    // Returns false if no score is loaded.
    bool ProcessDueEvents(const std::function<void(const MusEvent&)>& on_event);
    void StepSample() { samples_until_event_ -= 1.0; }
    bool EventDue() const { return samples_until_event_ <= 0.0; }
    void EnsureMinimumDelay();

    static double MidiToFreq(double midi_note);

private:
    std::vector<uint8_t> data_;
    size_t score_off_ = 0;
    size_t score_end_ = 0;
    size_t cursor_ = 0;
    double samples_until_event_ = 0.0;
};

// Pluggable music synthesis backend interface consumed by SoundMixer.
class IMusicBackend {
public:
    virtual ~IMusicBackend() = default;

    virtual MusicEngineKind Kind() const = 0;
    virtual const char* Name() const = 0;

    // Optional instrument bank (e.g. DOOM GENMIDI "#OPL_II#", or SF2 for TinySoundFont).
    virtual bool LoadBank(const uint8_t* /*data*/, size_t /*size*/) { return true; }
    virtual bool HasBank() const { return true; }

    virtual bool LoadMus(const uint8_t* data, size_t size, const std::string& track_name = "") = 0;
    virtual void Stop() = 0;
    virtual bool IsPlaying() const = 0;
    virtual const std::string& CurrentTrack() const = 0;

    virtual void SetVolume(float volume) = 0;
    virtual float Volume() const = 0;
    virtual void SetMuted(bool muted) = 0;

    // Additive interleaved stereo float mixing into `out_stereo` (frames * 2 floats).
    virtual void MixInto(float* out_stereo, int frames) = 0;
};

// Constructs the requested music synthesis backend.
// Optional third-party engines (e.g. Nuked OPL3, TinySoundFont) can be plugged in here
// via compile-time flags (-DUSE_NUKED_OPL3 / -DUSE_TSF) without touching SoundMixer.
std::unique_ptr<IMusicBackend> CreateMusicBackend(MusicEngineKind kind);

} // namespace doom
