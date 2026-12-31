#include "sound/music_backend.hpp"

#include "core/types.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace doom {

namespace {

constexpr double kMusTickRate = 140.0; // classic DOOM DMX MUS clock (140 Hz)
constexpr double kSamplesPerMusTick = static_cast<double>(kAudioSampleRate) / kMusTickRate;

uint16_t ReadU16LE(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

} // namespace

double MusParser::MidiToFreq(double midi_note) {
    return 440.0 * std::pow(2.0, (midi_note - 69.0) / 12.0);
}

bool MusParser::Load(const uint8_t* data, size_t size) {
    if (!data || size < 16) return false;
    if (std::memcmp(data, "MUS\x1a", 4) != 0) return false;

    uint16_t score_len = ReadU16LE(data + 4);
    uint16_t score_off = ReadU16LE(data + 6);
    if (score_off >= size) return false;
    size_t score_end = std::min<size_t>(size, static_cast<size_t>(score_off) + score_len);
    if (score_end <= score_off) return false;

    data_.assign(data, data + size);
    score_off_ = score_off;
    score_end_ = score_end;
    Reset();
    return true;
}

void MusParser::Reset() {
    cursor_ = score_off_;
    samples_until_event_ = 0.0;
}

void MusParser::Clear() {
    data_.clear();
    score_off_ = 0;
    score_end_ = 0;
    cursor_ = 0;
    samples_until_event_ = 0.0;
}

void MusParser::EnsureMinimumDelay() {
    if (samples_until_event_ <= 0.0) {
        samples_until_event_ = kSamplesPerMusTick;
    }
}

bool MusParser::ProcessDueEvents(const std::function<void(const MusEvent&)>& on_event) {
    if (!IsLoaded()) return false;

    int guard = 0;
    while (guard++ < 512) {
        if (cursor_ >= score_end_) {
            MusEvent end_ev;
            end_ev.type = MusEvent::Type::End;
            on_event(end_ev);
            Reset();
            return true;
        }

        uint8_t ev = data_[cursor_++];
        bool last = (ev & 0x80) != 0;
        uint8_t type = (ev >> 4) & 0x07;
        int ch = ev & 0x0F;

        MusEvent out;
        out.channel = ch;

        switch (type) {
            case 0: // Release note
                if (cursor_ >= score_end_) { Reset(); return true; }
                out.type = MusEvent::Type::NoteOff;
                out.data1 = data_[cursor_++] & 0x7F;
                on_event(out);
                break;

            case 1: { // Play note
                if (cursor_ >= score_end_) { Reset(); return true; }
                uint8_t nb = data_[cursor_++];
                out.type = MusEvent::Type::NoteOn;
                out.data1 = nb & 0x7F;
                if (nb & 0x80) {
                    if (cursor_ >= score_end_) { Reset(); return true; }
                    out.data2 = data_[cursor_++] & 0x7F;
                    out.has_volume = true;
                }
                on_event(out);
                break;
            }

            case 2: // Pitch wheel
                if (cursor_ >= score_end_) { Reset(); return true; }
                out.type = MusEvent::Type::PitchBend;
                out.data1 = data_[cursor_++];
                on_event(out);
                break;

            case 3: // System event
                if (cursor_ >= score_end_) { Reset(); return true; }
                out.type = MusEvent::Type::System;
                out.data1 = data_[cursor_++];
                on_event(out);
                break;

            case 4: // Controller change
                if (cursor_ + 1 >= score_end_) { Reset(); return true; }
                out.type = MusEvent::Type::Controller;
                out.data1 = data_[cursor_++];
                out.data2 = data_[cursor_++];
                on_event(out);
                break;

            case 6: // Score end -> seamless loop
                out.type = MusEvent::Type::End;
                on_event(out);
                cursor_ = score_off_;
                samples_until_event_ += kSamplesPerMusTick * 2.0;
                return true;

            default:
                break;
        }

        if (last) {
            uint32_t delay_ticks = 0;
            while (cursor_ < score_end_) {
                uint8_t b = data_[cursor_++];
                delay_ticks = (delay_ticks << 7) | (b & 0x7F);
                if ((b & 0x80) == 0) break;
            }
            samples_until_event_ += static_cast<double>(delay_ticks) * kSamplesPerMusTick;
            return true;
        }
    }
    return true;
}

} // namespace doom
