#include "sound/mixer.hpp"

#include "core/math.hpp"
#include "core/types.hpp"

#include <cmath>
#include <cstring>

namespace doom {

namespace {

uint32_t AudioRng(uint32_t& state) {
    state = state * 1664525u + 1013904223u;
    return state;
}

} // namespace

SoundMixer::SoundMixer() {
    music_ = CreateMusicBackend(music_engine_);
    GenerateProceduralSfx();
}

DecodedSfx SoundMixer::SynthToneBurst(int duration_ms, double f0, double f1,
                                      double noise_mix, double decay, double amp) {
    DecodedSfx sfx;
    sfx.sample_rate = kAudioSampleRate;
    int count = std::max(64, (kAudioSampleRate * duration_ms) / 1000);
    sfx.samples.resize(static_cast<size_t>(count));

    uint32_t rng = 0x12345678u;
    double phase = 0.0;
    for (int i = 0; i < count; ++i) {
        double t = static_cast<double>(i) / static_cast<double>(count);
        double freq = f0 + (f1 - f0) * t;
        phase += kTwoPi * freq / static_cast<double>(kAudioSampleRate);

        double tone = std::sin(phase) + 0.35 * std::sin(phase * 2.0);
        double noise = (static_cast<double>(AudioRng(rng) & 0xFFFF) / 32768.0) - 1.0;
        double env = std::pow(1.0 - t, decay);
        double sample = ((1.0 - noise_mix) * tone + noise_mix * noise) * env * amp;
        sfx.samples[static_cast<size_t>(i)] = static_cast<float>(Clamp(sample, -1.0, 1.0));
    }
    return sfx;
}

void SoundMixer::GenerateProceduralSfx() {
    std::lock_guard<std::mutex> lock(mutex_);
    auto set = [&](SfxId id, DecodedSfx sfx) {
        bank_[static_cast<size_t>(id)] = std::move(sfx);
    };

    set(SfxId::Pistol,     SynthToneBurst(160, 420.0, 75.0,  0.72, 2.2, 0.85));
    set(SfxId::Shotgun,    SynthToneBurst(320, 220.0, 48.0,  0.86, 1.8, 0.95));
    set(SfxId::Plasma,     SynthToneBurst(140, 1150.0, 240.0, 0.15, 1.4, 0.72));
    set(SfxId::Punch,      SynthToneBurst(120, 160.0, 45.0,  0.60, 2.5, 0.80));
    set(SfxId::DoorOpen,   SynthToneBurst(420, 95.0,  150.0, 0.55, 0.7, 0.45));
    set(SfxId::DoorClose,  SynthToneBurst(420, 150.0, 72.0,  0.55, 0.9, 0.45));
    set(SfxId::EnemyPain,  SynthToneBurst(220, 290.0, 125.0, 0.35, 1.6, 0.65));
    set(SfxId::EnemyDeath, SynthToneBurst(460, 240.0, 52.0,  0.48, 1.3, 0.75));
    set(SfxId::EnemyFire,  SynthToneBurst(240, 520.0, 110.0, 0.50, 1.8, 0.65));
    set(SfxId::Pickup,     SynthToneBurst(160, 520.0, 980.0, 0.05, 1.2, 0.55));
    set(SfxId::PlayerHurt, SynthToneBurst(200, 190.0, 62.0,  0.45, 2.0, 0.80));
    set(SfxId::BarrelBoom, SynthToneBurst(560, 130.0, 28.0,  0.90, 1.4, 0.98));
    set(SfxId::ExitSwitch, SynthToneBurst(300, 380.0, 880.0, 0.08, 1.0, 0.68));
    set(SfxId::SwitchOn,      SynthToneBurst(110, 420.0, 260.0, 0.25, 2.0, 0.60));
    set(SfxId::LiftStart,     SynthToneBurst(260, 120.0, 85.0,  0.40, 1.2, 0.55));
    set(SfxId::LiftStop,      SynthToneBurst(180, 95.0,  55.0,  0.50, 1.8, 0.55));
    set(SfxId::RocketLaunch,  SynthToneBurst(340, 320.0, 65.0,  0.75, 1.5, 0.85));
    set(SfxId::RocketExplode, SynthToneBurst(600, 110.0, 22.0,  0.92, 1.3, 0.98));
    set(SfxId::BfgFire,       SynthToneBurst(520, 680.0, 95.0,  0.30, 1.2, 0.90));
    set(SfxId::Chainsaw,      SynthToneBurst(130, 95.0,  110.0, 0.55, 0.6, 0.65));
    set(SfxId::Teleport,        SynthToneBurst(320, 920.0, 180.0, 0.25, 1.4, 0.72));
    set(SfxId::PowerUp,         SynthToneBurst(260, 420.0, 1240.0,0.08, 1.0, 0.65));
    set(SfxId::PlayerDeath,     SynthToneBurst(680, 260.0, 62.0,  0.35, 1.1, 0.92));
    set(SfxId::PlayerDeathHigh, SynthToneBurst(620, 480.0, 95.0,  0.40, 1.0, 0.95));
    set(SfxId::SuperShotgun,    SynthToneBurst(460, 180.0, 36.0,  0.90, 1.5, 0.98));
}

void SoundMixer::LoadWadSfx(const WadArchive& wad) {
    if (!wad.IsLoaded()) return;
    struct MapEntry { SfxId id; const char* lump; };
    const MapEntry table[] = {
        {SfxId::Pistol,     "DSPISTOL"},
        {SfxId::Shotgun,    "DSSHOTGN"},
        {SfxId::Plasma,     "DSPLASMA"},
        {SfxId::Punch,      "DSPUNCH"},
        {SfxId::DoorOpen,   "DSDOROPN"},
        {SfxId::DoorClose,  "DSDORCLS"},
        {SfxId::EnemyPain,  "DSPOPAIN"},
        {SfxId::EnemyDeath, "DSPODTH1"},
        {SfxId::EnemyFire,  "DSFIRSHT"},
        {SfxId::Pickup,     "DSITEMUP"},
        {SfxId::PlayerHurt, "DSPLPAIN"},
        {SfxId::BarrelBoom, "DSBAREXP"},
        {SfxId::ExitSwitch, "DSSWTCHX"},
        {SfxId::SwitchOn,      "DSSWTCHN"},
        {SfxId::LiftStart,     "DSPSTART"},
        {SfxId::LiftStop,      "DSPSTOP"},
        {SfxId::RocketLaunch,  "DSRLAUNC"},
        {SfxId::RocketExplode, "DSRXPLOD"},
        {SfxId::BfgFire,       "DSBFG"},
        {SfxId::Chainsaw,      "DSSAWFUL"},
        {SfxId::Teleport,        "DSTELEPT"},
        {SfxId::PowerUp,         "DSGETPOW"},
        {SfxId::PlayerDeath,     "DSPLDETH"},
        {SfxId::PlayerDeathHigh, "DSPDIEHI"},
        {SfxId::SuperShotgun,    "DSDSHTGN"},
    };

    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& entry : table) {
        if (auto idx = wad.FindLump(entry.lump)) {
            DecodedSfx decoded;
            if (DoomAssets::DecodeDmxSound(wad.LumpData(*idx), wad.LumpSize(*idx), decoded)) {
                bank_[static_cast<size_t>(entry.id)] = std::move(decoded);
            }
        }
    }
}

void SoundMixer::StartVoiceLocked(const DecodedSfx* sfx, float volume, float pan, bool occluded) {
    // Find an inactive voice or steal the oldest slot
    Voice* slot = &voices_[0];
    double max_pos = -1.0;
    for (auto& v : voices_) {
        if (!v.active) {
            slot = &v;
            break;
        }
        if (v.position > max_pos) {
            max_pos = v.position;
            slot = &v;
        }
    }

    float p = Clamp(pan, -1.0f, 1.0f);
    // Equal-power stereo panning feels much wider and cleaner than linear panning
    float angle = (p + 1.0f) * (static_cast<float>(kPi) * 0.25f);
    float vol = Clamp(volume, 0.0f, 1.0f) * 0.55f * (occluded ? 0.65f : 1.0f);
    slot->active = true;
    slot->sfx = sfx;
    slot->position = 0.0;
    slot->step = static_cast<double>(sfx->sample_rate) / static_cast<double>(kAudioSampleRate);
    slot->gain_l = vol * std::cos(angle);
    slot->gain_r = vol * std::sin(angle);
    slot->occluded = occluded;
    slot->lp_state = 0.0f;
}

void SoundMixer::Play(SfxId id, float volume, float pan, bool occluded) {
    if (muted_.load()) return;
    size_t idx = static_cast<size_t>(id);
    if (idx >= bank_.size()) return;

    std::lock_guard<std::mutex> lock(mutex_);
    const DecodedSfx* sfx = &bank_[idx];
    if (sfx->samples.empty()) return;
    StartVoiceLocked(sfx, volume, pan, occluded);
}

void SoundMixer::PlayIfNotPlaying(SfxId id, float volume, float pan, bool occluded) {
    if (muted_.load()) return;
    size_t idx = static_cast<size_t>(id);
    if (idx >= bank_.size()) return;

    std::lock_guard<std::mutex> lock(mutex_);
    const DecodedSfx* sfx = &bank_[idx];
    if (sfx->samples.empty()) return;
    for (const auto& v : voices_) {
        if (v.active && v.sfx == sfx) return;
    }
    StartVoiceLocked(sfx, volume, pan, occluded);
}

bool SoundMixer::IsPlaying(SfxId id) const {
    size_t idx = static_cast<size_t>(id);
    if (idx >= bank_.size()) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    const DecodedSfx* sfx = &bank_[idx];
    for (const auto& v : voices_) {
        if (v.active && v.sfx == sfx) return true;
    }
    return false;
}

void SoundMixer::SetMusicEngine(MusicEngineKind kind) {
    std::lock_guard<std::mutex> lock(music_mutex_);
    if (music_ && music_engine_ == kind) return;
    bool was_playing = music_ && music_->IsPlaying();
    music_engine_ = kind;
    music_ = CreateMusicBackend(kind);
    music_->SetVolume(music_volume_);
    music_->SetMuted(muted_.load());
    if (!genmidi_data_.empty()) {
        music_->LoadBank(genmidi_data_.data(), genmidi_data_.size());
    }
    if (!mus_data_.empty() && was_playing) {
        music_->LoadMus(mus_data_.data(), mus_data_.size(), current_track_);
    }
}

MusicEngineKind SoundMixer::MusicEngine() const {
    std::lock_guard<std::mutex> lock(music_mutex_);
    return music_engine_;
}

const char* SoundMixer::MusicEngineName() const {
    std::lock_guard<std::mutex> lock(music_mutex_);
    return music_ ? music_->Name() : GetMusicEngineName(music_engine_);
}

bool SoundMixer::PlayMusicFromWad(const WadArchive& wad, const std::string& lump_name) {
    if (!wad.IsLoaded() || lump_name.empty()) return false;
    std::lock_guard<std::mutex> lock(music_mutex_);
    if (music_ && music_->CurrentTrack() == lump_name && music_->IsPlaying()) return true;
    auto idx = wad.FindLump(lump_name);
    if (!idx) return false;
    const uint8_t* ptr = wad.LumpData(*idx);
    size_t sz = wad.LumpSize(*idx);
    mus_data_.assign(ptr, ptr + sz);
    current_track_ = lump_name;
    return music_ ? music_->LoadMus(mus_data_.data(), mus_data_.size(), current_track_) : false;
}

void SoundMixer::StopMusic() {
    std::lock_guard<std::mutex> lock(music_mutex_);
    if (music_) music_->Stop();
}

void SoundMixer::SetMusicVolume(float volume) {
    std::lock_guard<std::mutex> lock(music_mutex_);
    music_volume_ = Clamp(volume, 0.0f, 1.0f);
    if (music_) music_->SetVolume(music_volume_);
}

float SoundMixer::MusicVolume() const {
    std::lock_guard<std::mutex> lock(music_mutex_);
    return music_volume_;
}

const std::string& SoundMixer::CurrentMusic() const {
    std::lock_guard<std::mutex> lock(music_mutex_);
    return current_track_;
}

void SoundMixer::SetMuted(bool muted) {
    muted_.store(muted);
    std::lock_guard<std::mutex> lock(music_mutex_);
    if (music_) music_->SetMuted(muted);
}

void SoundMixer::LoadGenMidi(const WadArchive& wad) {
    if (!wad.IsLoaded()) return;
    if (auto idx = wad.FindLump("GENMIDI")) {
        const uint8_t* ptr = wad.LumpData(*idx);
        size_t sz = wad.LumpSize(*idx);
        std::lock_guard<std::mutex> lock(music_mutex_);
        genmidi_data_.assign(ptr, ptr + sz);
        if (music_) {
            music_->LoadBank(genmidi_data_.data(), genmidi_data_.size());
        }
    }
}

void SoundMixer::Mix(float* out_stereo, int frames) {
    std::memset(out_stereo, 0, static_cast<size_t>(frames) * 2 * sizeof(float));
    if (muted_.load()) return;

    // Mix 48 kHz background soundtrack from active pluggable IMusicBackend
    {
        std::lock_guard<std::mutex> lock(music_mutex_);
        if (music_) music_->MixInto(out_stereo, frames);
    }

    const float master = master_volume_.load();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& v : voices_) {
            if (!v.active || !v.sfx) continue;
            const auto& samples = v.sfx->samples;
            const size_t n = samples.size();
            for (int i = 0; i < frames; ++i) {
                size_t pos = static_cast<size_t>(v.position);
                if (pos >= n) {
                    v.active = false;
                    break;
                }
                // Catmull-Rom cubic interpolation for smooth, alias-free 11 kHz -> 48 kHz SFX upsampling
                float t = static_cast<float>(v.position - static_cast<double>(pos));
                float s0 = (pos > 0) ? samples[pos - 1] : samples[0];
                float s1 = samples[pos];
                float s2 = (pos + 1 < n) ? samples[pos + 1] : s1;
                float s3 = (pos + 2 < n) ? samples[pos + 2] : s2;
                float a0 = -0.5f * s0 + 1.5f * s1 - 1.5f * s2 + 0.5f * s3;
                float a1 = s0 - 2.5f * s1 + 2.0f * s2 - 0.5f * s3;
                float a2 = -0.5f * s0 + 0.5f * s2;
                float s = ((a0 * t + a1) * t + a2) * t + s1;

                // Subtle low-pass occlusion when sound originates behind a wall or closed door
                if (v.occluded) {
                    v.lp_state += 0.16f * (s - v.lp_state);
                    s = v.lp_state;
                }

                s *= master;
                out_stereo[i * 2]     += s * v.gain_l;
                out_stereo[i * 2 + 1] += s * v.gain_r;
                v.position += v.step;
            }
        }
    }

    // Smooth soft-knee tanh master limiter (prevents harsh digital clipping)
    for (int i = 0; i < frames * 2; ++i) {
        out_stereo[i] = std::tanh(out_stereo[i]) * 0.92f;
    }
}

} // namespace doom
