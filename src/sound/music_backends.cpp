#include "sound/music_backends.hpp"

#include "core/math.hpp"
#include "core/types.hpp"
#include "sound/music.hpp"

#include <algorithm>
#include <cmath>

namespace doom {

namespace {

float RandBi(uint32_t& rng) {
    rng = rng * 1664525u + 1013904223u;
    return (static_cast<float>(rng & 0xFFFFu) / 32768.0f) - 1.0f;
}

float RenderDrumSample(int note, float age, double& phase, uint32_t& rng, bool& active) {
    constexpr double kDt = 1.0 / static_cast<double>(kAudioSampleRate);
    if (note == 35 || note == 36) {
        double kf = 160.0 * std::exp(-age * 28.0) + 45.0;
        phase += kTwoPi * kf * kDt;
        float amp = std::exp(-age * 14.0f);
        float click = (age < 0.005f) ? RandBi(rng) * 0.4f : 0.0f;
        if (age > 0.32f) active = false;
        return (static_cast<float>(std::sin(phase)) * 1.2f + click) * amp;
    }
    if (note == 38 || note == 40) {
        float amp = std::exp(-age * 16.0f);
        phase += kTwoPi * 185.0 * kDt;
        if (age > 0.30f) active = false;
        return (RandBi(rng) * 0.72f + static_cast<float>(std::sin(phase)) * 0.38f) * amp * 0.9f;
    }
    if (note == 42 || note == 44) {
        float amp = std::exp(-age * 46.0f);
        if (age > 0.11f) active = false;
        return RandBi(rng) * amp * 0.42f;
    }
    if (note == 46 || note == 49 || note == 51 || note == 57) {
        float amp = std::exp(-age * (note == 46 ? 10.0f : 3.4f));
        if (age > 1.0f) active = false;
        return RandBi(rng) * amp * 0.36f;
    }
    double tf = (92.0 + (note % 12) * 14.0) * std::exp(-age * 11.0) + 58.0;
    phase += kTwoPi * tf * kDt;
    float amp = std::exp(-age * 11.0f);
    if (age > 0.36f) active = false;
    return static_cast<float>(std::sin(phase)) * amp * 0.8f;
}

float WrapPhase01(double p) {
    return static_cast<float>(p - std::floor(p));
}

} // namespace

// ============================================================================
// WavetableMusicBackend — warm 48 kHz additive/harmonic GM synth + stereo reverb
// ============================================================================

float WavetableMusicBackend::CombDelay::Process(float in) {
    float out = buf[pos];
    damp = out * 0.62f + damp * 0.38f;
    buf[pos] = in + damp * feedback;
    if (++pos >= buf.size()) pos = 0;
    return out;
}

WavetableMusicBackend::WavetableMusicBackend() {
    combs_l_[0].buf.assign(static_cast<size_t>(kAudioSampleRate * 0.0317), 0.0f);
    combs_l_[0].feedback = 0.40f;
    combs_l_[1].buf.assign(static_cast<size_t>(kAudioSampleRate * 0.0431), 0.0f);
    combs_l_[1].feedback = 0.33f;
    combs_r_[0].buf.assign(static_cast<size_t>(kAudioSampleRate * 0.0349), 0.0f);
    combs_r_[0].feedback = 0.40f;
    combs_r_[1].buf.assign(static_cast<size_t>(kAudioSampleRate * 0.0467), 0.0f);
    combs_r_[1].feedback = 0.33f;
}

void WavetableMusicBackend::SetVolume(float volume) {
    volume_.store(Clamp(volume, 0.0f, 1.0f));
}

bool WavetableMusicBackend::LoadMus(const uint8_t* data, size_t size, const std::string& track_name) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!parser_.Load(data, size)) return false;
    current_track_ = track_name;
    for (auto& c : channels_) c = Channel{};
    channels_[15].volume = 0.92f;
    for (auto& v : voices_) v.active = false;
    lp_l_ = lp_r_ = 0.0f;
    playing_.store(true);
    return true;
}

void WavetableMusicBackend::Stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    playing_.store(false);
    for (auto& v : voices_) v.active = false;
}

void WavetableMusicBackend::UpdateChannelPitch(int ch) {
    float bend = channels_[ch].pitch_bend;
    for (auto& v : voices_) {
        if (v.active && !v.percussion && v.channel == ch) {
            v.freq = MusParser::MidiToFreq(Clamp(static_cast<double>(v.note) + bend, 12.0, 118.0));
        }
    }
}

void WavetableMusicBackend::TriggerNote(int ch, int note, int vol7) {
    Voice* slot = &voices_[0];
    float best = 1e9f;
    for (auto& v : voices_) {
        if (!v.active) { slot = &v; break; }
        float score = v.releasing ? (v.env * 0.2f) : (v.env + 1.0f);
        if (score < best) { best = score; slot = &v; }
    }
    slot->active = true;
    slot->releasing = false;
    slot->percussion = (ch == 15);
    slot->channel = ch;
    slot->note = note;
    slot->instrument = channels_[ch].instrument;
    slot->velocity = Clamp(static_cast<float>(vol7) / 127.0f, 0.05f, 1.0f);
    slot->env = 0.0f;
    slot->age = 0.0f;
    slot->phase_a = 0.0;
    slot->phase_b = 0.0;
    slot->freq = MusParser::MidiToFreq(Clamp(static_cast<double>(note) + channels_[ch].pitch_bend, 12.0, 118.0));
    slot->rng = 0xCAFEBABEu ^ static_cast<uint32_t>(note * 2654435761u + ch * 131);
}

void WavetableMusicBackend::ReleaseNote(int ch, int note) {
    for (auto& v : voices_) {
        if (v.active && v.channel == ch && v.note == note) v.releasing = true;
    }
}

void WavetableMusicBackend::HandleEvent(const MusEvent& ev) {
    switch (ev.type) {
        case MusEvent::Type::NoteOff:
            ReleaseNote(ev.channel, ev.data1);
            break;
        case MusEvent::Type::NoteOn: {
            int vol = static_cast<int>(channels_[ev.channel].volume * 127.0f);
            if (ev.has_volume) {
                vol = ev.data2;
                channels_[ev.channel].volume = Clamp(static_cast<float>(vol) / 127.0f, 0.0f, 1.0f);
            }
            TriggerNote(ev.channel, ev.data1, vol);
            break;
        }
        case MusEvent::Type::PitchBend:
            channels_[ev.channel].pitch_bend = (static_cast<float>(ev.data1) - 128.0f) / 64.0f;
            UpdateChannelPitch(ev.channel);
            break;
        case MusEvent::Type::Controller:
            if (ev.data1 == 0) channels_[ev.channel].instrument = static_cast<uint8_t>(ev.data2 & 0x7F);
            else if (ev.data1 == 3) channels_[ev.channel].volume = Clamp(ev.data2 / 127.0f, 0.0f, 1.0f);
            else if (ev.data1 == 4) channels_[ev.channel].pan = Clamp((ev.data2 - 64.0f) / 64.0f, -1.0f, 1.0f);
            break;
        case MusEvent::Type::End:
            for (auto& v : voices_) v.releasing = true;
            break;
        default:
            break;
    }
}

float WavetableMusicBackend::RenderInstrumentSample(const Voice& v, double /*dt*/) {
    // Rich band-limited harmonic shapes mapped to General MIDI instrument families
    double pa = v.phase_a;
    double pb = v.phase_b;
    int inst = v.instrument;

    if (inst >= 32 && inst <= 39) {
        // Warm punchy bass: fundamental + octave + soft 3rd harmonic
        float s = static_cast<float>(
            std::sin(pa) * 0.72 + std::sin(pa * 2.0) * 0.24 + std::sin(pb * 3.0) * 0.08);
        return s * 0.95f;
    }
    if (inst >= 24 && inst <= 31) {
        // Overdriven rock guitar: stacked detuned odd+even harmonics + soft tube saturation
        float raw = static_cast<float>(
            std::sin(pa) * 0.62 + std::sin(pa * 2.0) * 0.34 +
            std::sin(pb * 3.0) * 0.26 + std::sin(pa * 4.0) * 0.14 +
            std::sin(pb * 5.0) * 0.10);
        return std::tanh(raw * (inst >= 29 ? 2.4f : 1.4f)) * 0.68f;
    }
    if (inst >= 16 && inst <= 23) {
        // Drawbar organ: lush additive pipe harmonics
        return static_cast<float>(
            std::sin(pa) * 0.45 + std::sin(pa * 2.0) * 0.30 +
            std::sin(pb * 3.0) * 0.22 + std::sin(pa * 4.0) * 0.15) * 0.72f;
    }
    if (inst >= 56 && inst <= 63) {
        // Warm brass section: bright detuned harmonic bloom
        float br = std::min(1.0f, v.age * 4.5f);
        return static_cast<float>(
            std::sin(pa) * 0.55 + std::sin(pb * 2.0) * (0.28 * br) +
            std::sin(pa * 3.0) * (0.18 * br) + std::sin(pb * 4.0) * (0.10 * br)) * 0.78f;
    }
    if ((inst >= 40 && inst <= 55) || (inst >= 88 && inst <= 95)) {
        // Lush ensemble strings / pad: dual detuned warm oscillators
        return static_cast<float>(
            (std::sin(pa) + std::sin(pb)) * 0.35 +
            (std::sin(pa * 2.0) + std::sin(pb * 2.0)) * 0.12) * 0.85f;
    }
    // Piano / lead / default: crisp bell-warm additive voice
    return static_cast<float>(
        std::sin(pa) * 0.58 + std::sin(pb * 2.0) * 0.26 + std::sin(pa * 3.0) * 0.12) * 0.80f;
}

void WavetableMusicBackend::MixInto(float* out_stereo, int frames) {
    if (!playing_.load() || muted_.load()) return;
    const float master = volume_.load() * 0.30f;
    if (master <= 0.0001f) return;

    std::lock_guard<std::mutex> lock(mutex_);
    if (!parser_.IsLoaded()) return;

    constexpr float kDt = 1.0f / static_cast<float>(kAudioSampleRate);

    for (int i = 0; i < frames; ++i) {
        while (parser_.EventDue()) {
            parser_.ProcessDueEvents([&](const MusEvent& ev) { HandleEvent(ev); });
            if (!playing_.load()) return;
            parser_.EnsureMinimumDelay();
            break;
        }
        parser_.StepSample();

        float dry_l = 0.0f;
        float dry_r = 0.0f;
        for (auto& v : voices_) {
            if (!v.active) continue;
            v.age += kDt;

            float s = 0.0f;
            if (v.percussion) {
                s = RenderDrumSample(v.note, v.age, v.phase_a, v.rng, v.active);
            } else {
                bool pad = (v.instrument >= 40 && v.instrument <= 55) ||
                           (v.instrument >= 88 && v.instrument <= 95);
                if (v.releasing) {
                    v.env -= kDt * (pad ? 3.2f : 6.5f);
                    if (v.env <= 0.001f) { v.active = false; continue; }
                } else {
                    float attack = pad ? 4.5f : 55.0f;
                    if (v.age < 1.0f / attack) {
                        v.env = std::min(1.0f, v.env + kDt * attack);
                    } else {
                        float decay = (v.instrument >= 16 && v.instrument <= 23) ? 0.15f : 1.1f;
                        v.env = std::max(pad ? 0.72f : 0.32f, v.env - kDt * decay);
                    }
                }
                if (v.age > 6.0f) { v.active = false; continue; }

                // Gentle stereo chorus detune (+5 cents on oscillator B)
                v.phase_a += kTwoPi * v.freq * kDt;
                v.phase_b += kTwoPi * v.freq * 1.003 * kDt;
                s = RenderInstrumentSample(v, kDt) * v.env;
            }

            float pan = channels_[v.channel].pan;
            float amp = s * v.velocity * master;
            dry_l += amp * (1.0f - std::max(0.0f, pan) * 0.68f);
            dry_r += amp * (1.0f + std::min(0.0f, pan) * 0.68f);
        }

        float rev_l = (combs_l_[0].Process(dry_l) + combs_l_[1].Process(dry_l)) * 0.16f;
        float rev_r = (combs_r_[0].Process(dry_r) + combs_r_[1].Process(dry_r)) * 0.16f;

        lp_l_ += 0.52f * ((dry_l + rev_l) - lp_l_);
        lp_r_ += 0.52f * ((dry_r + rev_r) - lp_r_);

        out_stereo[i * 2]     += lp_l_;
        out_stereo[i * 2 + 1] += lp_r_;
    }
}

// ============================================================================
// ChiptuneMusicBackend — crisp 48 kHz retro pulse/triangle/saw/noise synth
// ============================================================================

void ChiptuneMusicBackend::SetVolume(float volume) {
    volume_.store(Clamp(volume, 0.0f, 1.0f));
}

bool ChiptuneMusicBackend::LoadMus(const uint8_t* data, size_t size, const std::string& track_name) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!parser_.Load(data, size)) return false;
    current_track_ = track_name;
    for (auto& c : channels_) c = Channel{};
    channels_[15].volume = 0.85f;
    for (auto& v : voices_) v.active = false;
    lp_l_ = lp_r_ = 0.0f;
    playing_.store(true);
    return true;
}

void ChiptuneMusicBackend::Stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    playing_.store(false);
    for (auto& v : voices_) v.active = false;
}

void ChiptuneMusicBackend::UpdateChannelPitch(int ch) {
    float bend = channels_[ch].pitch_bend;
    for (auto& v : voices_) {
        if (v.active && !v.percussion && v.channel == ch) {
            v.freq = MusParser::MidiToFreq(Clamp(static_cast<double>(v.note) + bend, 12.0, 118.0));
        }
    }
}

void ChiptuneMusicBackend::TriggerNote(int ch, int note, int vol7) {
    Voice* slot = &voices_[0];
    float best = 1e9f;
    for (auto& v : voices_) {
        if (!v.active) { slot = &v; break; }
        float score = v.releasing ? (v.env * 0.2f) : (v.env + 1.0f);
        if (score < best) { best = score; slot = &v; }
    }
    int inst = channels_[ch].instrument;
    slot->active = true;
    slot->releasing = false;
    slot->percussion = (ch == 15);
    slot->channel = ch;
    slot->note = note;
    // Map GM roles to authentic retro chip channels
    slot->wave_kind = (inst >= 32 && inst <= 39) ? 2   // triangle bass
                    : (inst >= 24 && inst <= 31) ? 3   // edgy saw guitar
                    : (inst % 2 == 0)            ? 0   // 25% pulse wave
                                                 : 1;  // 50% square wave
    slot->velocity = Clamp(static_cast<float>(vol7) / 127.0f, 0.05f, 1.0f);
    slot->env = 1.0f;
    slot->age = 0.0f;
    slot->phase = 0.0;
    slot->freq = MusParser::MidiToFreq(Clamp(static_cast<double>(note) + channels_[ch].pitch_bend, 12.0, 118.0));
    slot->rng = 0x2468ACE0u ^ static_cast<uint32_t>(note * 40503u + ch * 17);
}

void ChiptuneMusicBackend::ReleaseNote(int ch, int note) {
    for (auto& v : voices_) {
        if (v.active && v.channel == ch && v.note == note) v.releasing = true;
    }
}

void ChiptuneMusicBackend::HandleEvent(const MusEvent& ev) {
    switch (ev.type) {
        case MusEvent::Type::NoteOff:
            ReleaseNote(ev.channel, ev.data1);
            break;
        case MusEvent::Type::NoteOn: {
            int vol = static_cast<int>(channels_[ev.channel].volume * 127.0f);
            if (ev.has_volume) {
                vol = ev.data2;
                channels_[ev.channel].volume = Clamp(static_cast<float>(vol) / 127.0f, 0.0f, 1.0f);
            }
            TriggerNote(ev.channel, ev.data1, vol);
            break;
        }
        case MusEvent::Type::PitchBend:
            channels_[ev.channel].pitch_bend = (static_cast<float>(ev.data1) - 128.0f) / 64.0f;
            UpdateChannelPitch(ev.channel);
            break;
        case MusEvent::Type::Controller:
            if (ev.data1 == 0) channels_[ev.channel].instrument = static_cast<uint8_t>(ev.data2 & 0x7F);
            else if (ev.data1 == 3) channels_[ev.channel].volume = Clamp(ev.data2 / 127.0f, 0.0f, 1.0f);
            else if (ev.data1 == 4) channels_[ev.channel].pan = Clamp((ev.data2 - 64.0f) / 64.0f, -1.0f, 1.0f);
            break;
        case MusEvent::Type::End:
            for (auto& v : voices_) v.releasing = true;
            break;
        default:
            break;
    }
}

void ChiptuneMusicBackend::MixInto(float* out_stereo, int frames) {
    if (!playing_.load() || muted_.load()) return;
    const float master = volume_.load() * 0.22f;
    if (master <= 0.0001f) return;

    std::lock_guard<std::mutex> lock(mutex_);
    if (!parser_.IsLoaded()) return;

    constexpr float kDt = 1.0f / static_cast<float>(kAudioSampleRate);

    for (int i = 0; i < frames; ++i) {
        while (parser_.EventDue()) {
            parser_.ProcessDueEvents([&](const MusEvent& ev) { HandleEvent(ev); });
            if (!playing_.load()) return;
            parser_.EnsureMinimumDelay();
            break;
        }
        parser_.StepSample();

        float dry_l = 0.0f;
        float dry_r = 0.0f;
        for (auto& v : voices_) {
            if (!v.active) continue;
            v.age += kDt;

            float s = 0.0f;
            if (v.percussion) {
                // Crunchy stepped retro noise / kick
                float step = (v.note == 35 || v.note == 36) ? 16.0f : 32.0f;
                v.phase += kTwoPi * ((v.note == 35 || v.note == 36) ? (120.0 * std::exp(-v.age * 24.0) + 42.0) : 1.0) * kDt;
                float raw = (v.note == 35 || v.note == 36)
                                ? static_cast<float>(std::sin(v.phase))
                                : ((static_cast<int>(v.age * 6500.0f) % 2 == 0) ? RandBi(v.rng) : 0.0f);
                float amp = std::exp(-v.age * (v.note == 42 || v.note == 44 ? 50.0f : 18.0f));
                s = (std::floor(raw * step) / step) * amp * 0.9f;
                if (v.age > 0.24f) v.active = false;
            } else {
                if (v.releasing) {
                    v.env -= kDt * 12.0f;
                    if (v.env <= 0.001f) { v.active = false; continue; }
                } else {
                    v.env = std::max(0.28f, v.env - kDt * 2.2f);
                }
                if (v.age > 4.0f) { v.active = false; continue; }

                v.phase += v.freq * kDt;
                float p = WrapPhase01(v.phase);
                switch (v.wave_kind) {
                    case 0: s = (p < 0.25f) ? 0.85f : -0.85f; break;           // 25% pulse
                    case 1: s = (p < 0.50f) ? 0.78f : -0.78f; break;           // 50% square
                    case 2: s = 1.0f - 4.0f * std::abs(p - 0.5f); break;       // triangle bass
                    default: s = (std::floor((p * 2.0f - 1.0f) * 8.0f) / 8.0f) * 0.8f; break; // stepped saw
                }
                s *= v.env;
            }

            float pan = channels_[v.channel].pan;
            float amp = s * v.velocity * master;
            dry_l += amp * (1.0f - std::max(0.0f, pan) * 0.55f);
            dry_r += amp * (1.0f + std::min(0.0f, pan) * 0.55f);
        }

        // Gentle anti-alias rolloff so square edges stay crisp without harsh ringing
        lp_l_ += 0.45f * (dry_l - lp_l_);
        lp_r_ += 0.45f * (dry_r - lp_r_);
        out_stereo[i * 2]     += lp_l_;
        out_stereo[i * 2 + 1] += lp_r_;
    }
}

std::unique_ptr<IMusicBackend> CreateMusicBackend(MusicEngineKind kind) {
    switch (kind) {
        case MusicEngineKind::Wavetable:
            return std::make_unique<WavetableMusicBackend>();
        case MusicEngineKind::Chiptune:
            return std::make_unique<ChiptuneMusicBackend>();
        case MusicEngineKind::Opl2:
        default:
            return std::make_unique<MusicPlayer>();
    }
}

} // namespace doom
