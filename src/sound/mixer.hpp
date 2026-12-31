#pragma once

#include "sound/music_backend.hpp"
#include "wad/doom_assets.hpp"
#include "wad/wad.hpp"

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace doom {

enum class SfxId : int {
    Pistol = 0,
    Shotgun,
    Plasma,
    Punch,
    DoorOpen,
    DoorClose,
    EnemyPain,
    EnemyDeath,
    EnemyFire,
    Pickup,
    PlayerHurt,
    BarrelBoom,
    ExitSwitch,
    SwitchOn,
    LiftStart,
    LiftStop,
    RocketLaunch,
    RocketExplode,
    BfgFire,
    Chainsaw,
    Teleport,
    PowerUp,
    PlayerDeath,
    PlayerDeathHigh,
    SuperShotgun,
    Count
};

// Thread-safe 8-channel software PCM mixer with procedural SFX synthesis
// and optional DMX lump loading from a WAD.
class SoundMixer {
public:
    SoundMixer();

    void GenerateProceduralSfx();
    void LoadWadSfx(const WadArchive& wad);
    void LoadGenMidi(const WadArchive& wad);

    void Play(SfxId id, float volume = 0.8f, float pan = 0.0f, bool occluded = false);
    // Triggers SFX only if no active voice is already playing the same sound
    void PlayIfNotPlaying(SfxId id, float volume = 0.8f, float pan = 0.0f, bool occluded = false);
    bool IsPlaying(SfxId id) const;
    void SetMusicEngine(MusicEngineKind kind);
    MusicEngineKind MusicEngine() const;
    const char* MusicEngineName() const;

    bool PlayMusicFromWad(const WadArchive& wad, const std::string& lump_name);
    void StopMusic();
    void SetMusicVolume(float volume);
    float MusicVolume() const;
    const std::string& CurrentMusic() const;
    void SetMuted(bool muted);
    bool IsMuted() const { return muted_.load(); }
    void SetMasterVolume(float volume) {
        if (volume < 0.0f) volume = 0.0f;
        if (volume > 1.0f) volume = 1.0f;
        master_volume_.store(volume);
    }
    float MasterVolume() const { return master_volume_.load(); }

    // Called from SDL audio callback: outputs interleaved stereo float samples
    void Mix(float* out_stereo, int frames);

private:
    struct Voice {
        bool active = false;
        const DecodedSfx* sfx = nullptr;
        double position = 0.0;
        double step = 1.0;
        float gain_l = 0.5f;
        float gain_r = 0.5f;
        bool occluded = false;
        float lp_state = 0.0f; // per-voice low-pass state for closed-door occlusion
    };

    void StartVoiceLocked(const DecodedSfx* sfx, float volume, float pan, bool occluded);
    static DecodedSfx SynthToneBurst(int duration_ms, double f0, double f1, double noise_mix,
                                     double decay, double amp = 0.85);

    std::array<DecodedSfx, static_cast<size_t>(SfxId::Count)> bank_{};
    std::array<Voice, 12> voices_{};
    mutable std::mutex music_mutex_;
    std::unique_ptr<IMusicBackend> music_;
    MusicEngineKind music_engine_ = MusicEngineKind::Opl2;
    std::vector<uint8_t> genmidi_data_;
    std::vector<uint8_t> mus_data_;
    std::string current_track_;
    float music_volume_ = 0.5f;
    mutable std::mutex mutex_;
    std::atomic<bool> muted_{false};
    std::atomic<float> master_volume_{0.8f};
};

} // namespace doom
