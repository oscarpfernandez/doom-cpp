#include "sound/music.hpp"

#include "core/math.hpp"
#include "core/types.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace doom {

namespace {

uint16_t ReadU16LE(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

int16_t ReadI16LE(const uint8_t* p) {
    return static_cast<int16_t>(ReadU16LE(p));
}

float NoiseSample(uint32_t& rng) {
    rng = rng * 1664525u + 1013904223u;
    return (static_cast<float>(rng & 0xFFFFu) / 32768.0f) - 1.0f;
}

double OplMultiplier(uint8_t code) {
    static const double kTable[16] = {
        0.5, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0,
        8.0, 9.0, 10.0, 10.0, 12.0, 12.0, 15.0, 15.0
    };
    return kTable[code & 0x0F];
}

// Convert OPL2 4-bit attack/decay/release nibble (0..15) into exponential envelope rate (1/sec)
double OplRateFromNibble(uint8_t n, bool is_attack) {
    if (n == 0) return 0.05;
    if (is_attack) {
        // OPL2 attack times range from ~2.8s (rate 1) down to ~1ms (rate 15)
        double sec = 2.6 * std::pow(0.56, static_cast<double>(n - 1));
        return 1.0 / std::max(0.001, sec);
    }
    // Decay/release times range from ~12s (rate 1) down to ~4ms (rate 15)
    double sec = 6.5 * std::pow(0.58, static_cast<double>(n - 1));
    return 1.0 / std::max(0.004, sec);
}

} // namespace

MusicPlayer::MusicPlayer() {
    // Prime-ratio stereo room reverb delays (~29ms, ~37ms L; ~31ms, ~41ms R at 48 kHz)
    combs_l_[0].buf.assign(static_cast<size_t>(kAudioSampleRate * 0.0297), 0.0f);
    combs_l_[0].feedback = 0.34f;
    combs_l_[1].buf.assign(static_cast<size_t>(kAudioSampleRate * 0.0371), 0.0f);
    combs_l_[1].feedback = 0.28f;
    combs_r_[0].buf.assign(static_cast<size_t>(kAudioSampleRate * 0.0313), 0.0f);
    combs_r_[0].feedback = 0.34f;
    combs_r_[1].buf.assign(static_cast<size_t>(kAudioSampleRate * 0.0411), 0.0f);
    combs_r_[1].feedback = 0.28f;
}

void MusicPlayer::SetVolume(float volume) {
    volume_.store(Clamp(volume, 0.0f, 1.0f));
}

float MusicPlayer::OplWave(double phase, int wave) {
    double p = phase - std::floor(phase / kTwoPi) * kTwoPi;
    float s = static_cast<float>(std::sin(p));
    switch (wave & 3) {
        case 1: return (s > 0.0f) ? s : 0.0f;           // half-sine
        case 2: return std::abs(s);                     // abs-sine
        case 3: return (std::fmod(p, kPi) < kHalfPi) ? std::abs(s) : 0.0f; // quarter-sine
        default: return s;                              // pure sine
    }
}

MusicPlayer::OplOp MusicPlayer::DecodeOplOp(uint8_t ch, uint8_t ad, uint8_t sr,
                                            uint8_t wave, uint8_t lvl) {
    OplOp op;
    op.mult = OplMultiplier(ch & 0x0F);
    op.sustain_flag = (ch & 0x20) != 0;
    op.attack_rate = OplRateFromNibble((ad >> 4) & 0x0F, true);
    op.decay_rate = OplRateFromNibble(ad & 0x0F, false);
    uint8_t sl = (sr >> 4) & 0x0F;
    op.sustain_level = static_cast<double>(std::pow(10.0, -(static_cast<double>(sl) * 3.0) / 20.0));
    if (sl == 15) op.sustain_level = 0.0;
    op.release_rate = OplRateFromNibble(sr & 0x0F, false);
    op.wave = wave & 3;
    // OPL2 total level attenuation: 0.75 dB per step (0 = loudest, 63 = quietest)
    double db = -static_cast<double>(lvl & 0x3F) * 0.75;
    op.level = static_cast<float>(std::pow(10.0, db / 20.0));
    return op;
}

void MusicPlayer::StepOpEnv(OpRuntime& rt, const OplOp& op, float dt, bool releasing) {
    if (releasing && rt.stage != OpRuntime::Stage::Off) {
        rt.stage = OpRuntime::Stage::Release;
    }
    switch (rt.stage) {
        case OpRuntime::Stage::Attack:
            rt.env += static_cast<float>(op.attack_rate * dt * 2.2);
            if (rt.env >= 1.0f) {
                rt.env = 1.0f;
                rt.stage = OpRuntime::Stage::Decay;
            }
            break;
        case OpRuntime::Stage::Decay: {
            float target = static_cast<float>(op.sustain_level);
            rt.env -= static_cast<float>(op.decay_rate * dt) * (rt.env - target + 0.02f);
            if (rt.env <= target + 0.002f) {
                rt.env = target;
                rt.stage = op.sustain_flag ? OpRuntime::Stage::Sustain : OpRuntime::Stage::Release;
            }
            break;
        }
        case OpRuntime::Stage::Sustain:
            rt.env = static_cast<float>(op.sustain_level);
            break;
        case OpRuntime::Stage::Release:
            rt.env -= static_cast<float>(op.release_rate * dt) * (rt.env + 0.015f);
            if (rt.env <= 0.001f) {
                rt.env = 0.0f;
                rt.stage = OpRuntime::Stage::Off;
            }
            break;
        case OpRuntime::Stage::Off:
            rt.env = 0.0f;
            break;
    }
}

bool MusicPlayer::LoadGenMidi(const uint8_t* data, size_t size) {
    // GENMIDI format: "#OPL_II#" (8 bytes) + 175 * 36-byte instrument records
    constexpr size_t kNeeded = 8 + 175 * 36;
    if (!data || size < kNeeded) return false;
    if (std::memcmp(data, "#OPL_II#", 8) != 0) return false;

    std::lock_guard<std::mutex> lock(mutex_);
    for (int i = 0; i < 175; ++i) {
        const uint8_t* p = data + 8 + static_cast<size_t>(i) * 36;
        GenMidiInstrument& inst = genmidi_[static_cast<size_t>(i)];
        inst.flags = ReadU16LE(p);
        inst.fine_tuning = p[2];
        inst.fixed_note = p[3];

        for (int v = 0; v < 2; ++v) {
            const uint8_t* vp = p + 4 + static_cast<size_t>(v) * 16;
            OplVoiceDef& vd = inst.voices[v];
            vd.mod = DecodeOplOp(vp[0], vp[1], vp[2], vp[3], vp[5]);
            vd.feedback = (vp[6] >> 1) & 0x07;
            vd.additive = (vp[6] & 0x01) != 0;
            vd.car = DecodeOplOp(vp[7], vp[8], vp[9], vp[10], vp[12]);
            vd.note_offset = ReadI16LE(vp + 14);
        }
    }
    has_genmidi_ = true;
    return true;
}

bool MusicPlayer::LoadMus(const uint8_t* data, size_t size, const std::string& track_name) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!parser_.Load(data, size)) return false;
    current_track_ = track_name;
    ResetPlayback();
    playing_.store(true);
    return true;
}

void MusicPlayer::Stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    playing_.store(false);
    for (auto& v : voices_) v.active = false;
}

void MusicPlayer::ResetPlayback() {
    parser_.Reset();
    for (auto& c : channels_) c = ChannelState{};
    channels_[15].volume = 0.92f;
    for (auto& v : voices_) v.active = false;
    lp_l_ = lp_r_ = 0.0f;
}

void MusicPlayer::AdvanceVoicePitch(int channel) {
    float bend = channels_[channel].pitch_bend;
    for (auto& v : voices_) {
        if (v.active && !v.percussion && v.channel == channel) {
            double n = static_cast<double>(v.note + v.opl_def.note_offset) + bend + v.detune_semitones;
            v.freq = MusParser::MidiToFreq(Clamp(n, 12.0, 118.0));
        }
    }
}

void MusicPlayer::SpawnVoice(int channel, int note, int volume_7bit, int inst_idx,
                             int sub_voice, double detune_st, bool is_perc) {
    // Pick a free voice, or steal the quietest releasing/active voice
    SynthVoice* slot = &voices_[0];
    float best_score = 1e9f;
    for (auto& v : voices_) {
        if (!v.active) {
            slot = &v;
            break;
        }
        float score = v.releasing ? (v.car_rt.env * 0.25f) : (v.car_rt.env + 1.0f);
        if (score < best_score) {
            best_score = score;
            slot = &v;
        }
    }

    float vel = Clamp(static_cast<float>(volume_7bit) / 127.0f, 0.05f, 1.0f);
    slot->active = true;
    slot->releasing = false;
    slot->percussion = is_perc;
    slot->use_opl = has_genmidi_ && inst_idx >= 0 && inst_idx < 175 && !is_perc;
    slot->channel = channel;
    slot->note = note;
    slot->instrument = inst_idx;
    slot->sub_voice = sub_voice;
    slot->detune_semitones = detune_st;
    slot->velocity = vel;
    slot->age = 0.0f;
    slot->phase = 0.0;
    slot->mod_rt = OpRuntime{};
    slot->car_rt = OpRuntime{};
    slot->mod_rt.stage = OpRuntime::Stage::Attack;
    slot->car_rt.stage = OpRuntime::Stage::Attack;
    slot->rng = 0x13579BDFu ^ static_cast<uint32_t>(note * 2654435761u + sub_voice * 997);

    if (has_genmidi_ && inst_idx >= 0 && inst_idx < 175) {
        const auto& gm = genmidi_[static_cast<size_t>(inst_idx)];
        slot->opl_def = gm.voices[sub_voice];
        double base_note = (gm.flags & 0x0001)
                               ? static_cast<double>(gm.fixed_note)
                               : static_cast<double>(note + slot->opl_def.note_offset);
        base_note += channels_[channel].pitch_bend + detune_st;
        slot->freq = MusParser::MidiToFreq(Clamp(base_note, 12.0, 118.0));
    } else {
        slot->opl_def = OplVoiceDef{};
        slot->freq = MusParser::MidiToFreq(static_cast<double>(note) + channels_[channel].pitch_bend + detune_st);
    }
}

void MusicPlayer::TriggerNote(int channel, int note, int volume_7bit) {
    if (channel == 15) {
        // Percussion: use punchy hybrid drum synth + subtle GENMIDI body
        SpawnVoice(channel, note, volume_7bit, -1, 0, 0.0, true);
        return;
    }

    int inst_idx = Clamp<int>(channels_[channel].instrument, 0, 127);
    if (has_genmidi_) {
        const auto& gm = genmidi_[static_cast<size_t>(inst_idx)];
        if (gm.flags & 0x0004) {
            // Double-voice detuned GENMIDI patch (fat stereo lead/guitar!)
            double det = (static_cast<double>(gm.fine_tuning) - 128.0) / 128.0 * 0.25;
            SpawnVoice(channel, note, volume_7bit, inst_idx, 0, -det, false);
            SpawnVoice(channel, note, static_cast<int>(volume_7bit * 0.88f), inst_idx, 1, det, false);
            return;
        }
    }
    SpawnVoice(channel, note, volume_7bit, inst_idx, 0, 0.0, false);
}

void MusicPlayer::ReleaseNote(int channel, int note) {
    for (auto& v : voices_) {
        if (v.active && v.channel == channel && v.note == note) {
            v.releasing = true;
        }
    }
}

void MusicPlayer::HandleMusEvent(const MusEvent& ev) {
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
            AdvanceVoicePitch(ev.channel);
            break;
        case MusEvent::Type::Controller:
            if (ev.data1 == 0) {
                channels_[ev.channel].instrument = static_cast<uint8_t>(ev.data2 & 0x7F);
            } else if (ev.data1 == 3) {
                channels_[ev.channel].volume = Clamp(static_cast<float>(ev.data2) / 127.0f, 0.0f, 1.0f);
            } else if (ev.data1 == 4) {
                channels_[ev.channel].pan = Clamp((static_cast<float>(ev.data2) - 64.0f) / 64.0f, -1.0f, 1.0f);
            }
            break;
        default:
            break;
    }
}

void MusicPlayer::MixInto(float* out_stereo, int frames) {
    if (!playing_.load() || muted_.load()) return;
    const float master = volume_.load() * 0.28f;
    if (master <= 0.0001f) return;

    std::lock_guard<std::mutex> lock(mutex_);
    if (!parser_.IsLoaded()) return;

    constexpr float kDt = 1.0f / static_cast<float>(kAudioSampleRate);

    for (int i = 0; i < frames; ++i) {
        while (parser_.EventDue()) {
            parser_.ProcessDueEvents([&](const MusEvent& ev) { HandleMusEvent(ev); });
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
                // Tight 48 kHz studio rock drum kit
                if (v.note == 35 || v.note == 36) {
                    float kf = 155.0f * std::exp(-v.age * 30.0f) + 46.0f;
                    v.phase += kTwoPi * kf * kDt;
                    float amp = std::exp(-v.age * 15.0f);
                    float click = (v.age < 0.006f) ? NoiseSample(v.rng) * 0.45f : 0.0f;
                    s = (static_cast<float>(std::sin(v.phase)) * 1.25f + click) * amp;
                    if (v.age > 0.30f) v.active = false;
                } else if (v.note == 38 || v.note == 40) {
                    float amp = std::exp(-v.age * 18.0f);
                    v.phase += kTwoPi * 190.0 * kDt;
                    s = (NoiseSample(v.rng) * 0.72f + static_cast<float>(std::sin(v.phase)) * 0.38f) * amp * 0.9f;
                    if (v.age > 0.28f) v.active = false;
                } else if (v.note == 42 || v.note == 44) {
                    float amp = std::exp(-v.age * 48.0f);
                    s = NoiseSample(v.rng) * amp * 0.44f;
                    if (v.age > 0.10f) v.active = false;
                } else if (v.note == 46 || v.note == 49 || v.note == 51 || v.note == 57) {
                    float amp = std::exp(-v.age * (v.note == 46 ? 11.0f : 3.8f));
                    s = NoiseSample(v.rng) * amp * 0.38f;
                    if (v.age > 0.95f) v.active = false;
                } else {
                    float tf = (90.0f + (v.note % 12) * 14.0f) * std::exp(-v.age * 12.0f) + 60.0f;
                    v.phase += kTwoPi * tf * kDt;
                    float amp = std::exp(-v.age * 12.0f);
                    s = static_cast<float>(std::sin(v.phase)) * amp * 0.8f;
                    if (v.age > 0.35f) v.active = false;
                }
            } else if (v.use_opl) {
                // Authentic 2-operator OPL2 FM synthesis driven directly by DOOM.wad GENMIDI!
                StepOpEnv(v.mod_rt, v.opl_def.mod, kDt, v.releasing);
                StepOpEnv(v.car_rt, v.opl_def.car, kDt, v.releasing);
                if (v.car_rt.stage == OpRuntime::Stage::Off || v.age > 6.0f) {
                    v.active = false;
                    continue;
                }

                v.mod_rt.phase += kTwoPi * v.freq * v.opl_def.mod.mult * kDt;
                v.car_rt.phase += kTwoPi * v.freq * v.opl_def.car.mult * kDt;

                // Self-feedback modulation on operator 1
                float fb_mod = 0.0f;
                if (v.opl_def.feedback > 0) {
                    float scale = static_cast<float>(std::pow(2.0, v.opl_def.feedback - 8)) * 3.14159f;
                    fb_mod = (v.mod_rt.prev1 + v.mod_rt.prev2) * scale;
                }
                float mod_out = OplWave(v.mod_rt.phase + fb_mod, v.opl_def.mod.wave) *
                                v.mod_rt.env * v.opl_def.mod.level;
                v.mod_rt.prev2 = v.mod_rt.prev1;
                v.mod_rt.prev1 = mod_out;

                if (v.opl_def.additive) {
                    float car_out = OplWave(v.car_rt.phase, v.opl_def.car.wave) *
                                    v.car_rt.env * v.opl_def.car.level;
                    s = (mod_out + car_out) * 0.55f;
                } else {
                    // Authentic OPL2 phase modulation index (~pi * mod_out * 2)
                    float car_out = OplWave(v.car_rt.phase + mod_out * 4.2, v.opl_def.car.wave) *
                                    v.car_rt.env * v.opl_def.car.level;
                    s = car_out * 0.85f;
                }
            } else {
                // Clean fallback synth when no GENMIDI is loaded
                StepOpEnv(v.car_rt, v.opl_def.car, kDt, v.releasing);
                if (v.car_rt.stage == OpRuntime::Stage::Off) { v.active = false; continue; }
                v.phase += kTwoPi * v.freq * kDt;
                s = static_cast<float>(std::sin(v.phase)) * v.car_rt.env * 0.55f;
            }

            float pan = channels_[v.channel].pan;
            // Subtle stereo spread between dual-voice GENMIDI layers
            if (v.sub_voice == 1) pan = Clamp(pan + 0.25f, -1.0f, 1.0f);
            float amp = s * v.velocity * master;
            dry_l += amp * (1.0f - std::max(0.0f, pan) * 0.65f);
            dry_r += amp * (1.0f + std::min(0.0f, pan) * 0.65f);
        }

        // Gentle stereo room reverb (adds depth & removes dry buzz)
        float rev_l = (combs_l_[0].Process(dry_l) + combs_l_[1].Process(dry_l)) * 0.11f;
        float rev_r = (combs_r_[0].Process(dry_r) + combs_r_[1].Process(dry_r)) * 0.11f;

        // Warm one-pole low-pass filter (~11 kHz rolloff at 48 kHz tames harsh FM aliasing)
        lp_l_ += 0.58f * ((dry_l + rev_l) - lp_l_);
        lp_r_ += 0.58f * ((dry_r + rev_r) - lp_r_);

        out_stereo[i * 2]     += lp_l_;
        out_stereo[i * 2 + 1] += lp_r_;
    }
}

} // namespace doom
