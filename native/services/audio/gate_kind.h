// SPDX-License-Identifier: MIT
// kiln.audio's client-owned kind on the Gate (schema/registry/localAudio.json, lane G15): its actions' arguments (checked
// against the schema by gate_actions.h) read into the service's own KilnAudioPlay. No game memory: the host test runs it
// (core/tests/client_gate_test.cpp).
//   localAudio[world].play {cue: "<guid>", scene, at: [x, y, z], follow, volume, fadeInMs}
//   localAudio[world].stop {sound, fadeMs}   (no sound: every sound and line of the calling mod)
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#include "../../core/src/gate_actions.h"
#include "services/kiln_audio.h"

namespace kau {

// "8-4-4-4-12" hex (braces allowed) -> the 16 bytes of .NET's Guid.ToByteArray() (the game's byte order, kiln_audio.h)
inline bool guid_bytes(std::string_view text, uint8_t out[16]) {
    if (text.size() == 38 && text.front() == '{' && text.back() == '}') text = text.substr(1, 36);
    if (text.size() != 36 || text[8] != '-' || text[13] != '-' || text[18] != '-' || text[23] != '-') return false;
    uint8_t b[16];
    size_t n = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '-') continue;
        auto hex = [](char c) -> int { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
        const int hi = hex(text[i]), lo = i + 1 < text.size() ? hex(text[i + 1]) : -1;
        if (hi < 0 || lo < 0 || n >= 16) return false;
        b[n++] = static_cast<uint8_t>(hi * 16 + lo);
        ++i;
    }
    if (n != 16) return false;
    // Data1 (4), Data2 (2), Data3 (2) little-endian, Data4 (8) as written
    const uint8_t order[16] = {3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15};
    for (int i = 0; i < 16; ++i) out[i] = b[order[i]];
    bool any = false;
    for (int i = 0; i < 16; ++i) any |= out[i] != 0;
    return any;
}

inline bool play_from_args(const kiln::gate::actions::Args& a, KilnAudioPlay* out, std::string* why) {
    KilnAudioPlay p{};
    p.size = sizeof p;
    if (!guid_bytes(a.text("cue"), p.cue)) return *why = "gate:range: play: \"cue\" is a GUID (8-4-4-4-12 hex, not all zero)", false;
    p.scene = static_cast<uint32_t>(a.integer("scene", KILN_AUDIO_SCENE_GAME));
    if (p.scene == KILN_AUDIO_SCENE_VOICECHAT) return *why = "gate:range: play: scene 5 is voice chat (not for mods)", false;
    p.volume = static_cast<float>(a.number("volume", 1.0));
    p.fade_in_ns = a.integer("fadeInMs", 0) * 1000000;
    if (a.has("at")) {
        const auto v = a.vec3("at");
        p.flags |= KILN_AUDIO_AT;
        p.position = KilnVec3{v.x, v.y, v.z};
    }
    if (a.has("follow")) {
        p.flags |= KILN_AUDIO_FOLLOW;
        p.entity = static_cast<KilnEntity>(a.integer("follow"));
        if (p.flags & KILN_AUDIO_AT) p.flags |= KILN_AUDIO_VERIFY;  // at + follow: follow only an entity near there
    }
    *out = p;
    return true;
}

}  // namespace kau
