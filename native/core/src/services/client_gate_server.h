// SPDX-License-Identifier: MIT
// kiln::clientgate on a dedicated server (lane G15): the client-owned kinds a server has no binder for.
//
// localCamera and localMarkers are registered on a dedicated server by their own services (kiln.camera and kiln.markers
// run there), so a server mod's write of one is refused gate:client_owned and a client's kiln:gate request for one is
// refused before GateRequestEvent (kiln.internal.gate.net check: the server's Gate resolves the ref and sees a client
// side). Six client-owned kinds have no service on a dedicated server: kiln-screen.dll, kiln-audio.dll and kiln-ui.dll
// are skipped there (localScreen, localAudio, localRender), kiln.ui.values and kiln.client's local player are a game
// client's only (localUi, localMap, localPlayer). Without a kind of that name the server answered gate:unmapped, and a
// client's request for one reached the server mods' GateRequestEvent as if it were a server-owned value.
//
// ServerStandIns names those six on a dedicated server's Gate from their generated descriptors (gate_schema.g.h), with no
// callbacks: the core refuses every write, action and hold of a client-owned kind on a server before any binder call
// (gate_core.cpp side_reason: gate:client_owned), and a read answers unavailable. A kind a service registered already
// keeps its binder (the stand-in's registration is refused and skipped). Nothing on a game client: there the services
// register the real kinds.
//
// Threads: attach() once from kiln.client's start and again at a server world's start until the Gate's tables are up
// (any thread; each kind's attach is idempotent).
#pragma once
#include <cstdint>

#include "../gate_schema.g.h"
#include "client_gate.h"

namespace kiln::clientgate {

namespace gs = kiln::gate::schema;

class ServerStandIns {
public:
    static constexpr uint32_t kCount = 6;

    ServerStandIns()
        : kinds_{Kind(gs::kLocalScreenRegistry, gs::kLocalScreenFields, gs::kLocalScreenFieldCount, gs::kLocalScreenActions,
                      gs::kLocalScreenActionCount, gs::kLocalScreenKey, KILN_WORLD_CLIENT, gs::kLocalScreenSide, Callbacks{}, kFlags),
                 Kind(gs::kLocalAudioRegistry, gs::kLocalAudioFields, gs::kLocalAudioFieldCount, gs::kLocalAudioActions,
                      gs::kLocalAudioActionCount, gs::kLocalAudioKey, KILN_WORLD_CLIENT, gs::kLocalAudioSide, Callbacks{}, kFlags),
                 Kind(gs::kLocalRenderRegistry, gs::kLocalRenderFields, gs::kLocalRenderFieldCount, gs::kLocalRenderActions,
                      gs::kLocalRenderActionCount, gs::kLocalRenderKey, KILN_WORLD_CLIENT, gs::kLocalRenderSide, Callbacks{}, kFlags),
                 Kind(gs::kLocalUiRegistry, gs::kLocalUiFields, gs::kLocalUiFieldCount, gs::kLocalUiActions, gs::kLocalUiActionCount,
                      gs::kLocalUiKey, KILN_WORLD_CLIENT, gs::kLocalUiSide, Callbacks{}, kFlags),
                 Kind(gs::kLocalMapRegistry, gs::kLocalMapFields, gs::kLocalMapFieldCount, nullptr, 0, gs::kLocalMapKey, KILN_WORLD_CLIENT,
                      gs::kLocalMapSide, Callbacks{}, kFlags),
                 Kind(gs::kLocalPlayerRegistry, gs::kLocalPlayerFields, gs::kLocalPlayerFieldCount, gs::kLocalPlayerActions,
                      gs::kLocalPlayerActionCount, gs::kLocalPlayerKey, KILN_WORLD_CLIENT, gs::kLocalPlayerSide, Callbacks{}, kFlags)} {}

    // side: this process's (KILN_SIDE_*); t, actions: kiln.internal.gate and kiln.internal.gate.actions; service: the owner
    // the stand-ins are registered under. Returns how many of the six are stand-ins on this Gate now (0 on a game client).
    uint32_t attach(uint32_t side, const KilnGateInternalApi* t, const KilnGateActionsInternalApi* actions, KilnOwner service) {
        if (side != KILN_SIDE_SERVER || !t || !service) return 0;
        uint32_t n = 0;
        for (Kind& k : kinds_) n += k.attach(t, actions, service) ? 1 : 0;  // refused: a service registered its own kind
        return n;
    }

private:
    static constexpr uint32_t kFlags = KILN_GATE_KIND_NO_SAVE | KILN_GATE_KIND_READ_ANY_THREAD;
    Kind kinds_[kCount];
};

}  // namespace kiln::clientgate
