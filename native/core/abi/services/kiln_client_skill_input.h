/* SPDX-License-Identifier: MIT
 * kiln.client.skill_input v1 (since 0.2.0-dev.32.9, mod API 0.2.37): unlock or unlearn one skill node, or reset the whole
 * tree, for the local player of this game client, through the player's own input exactly as the game's skill screens
 * send it. The server (hosted or dedicated) handles it as the player's own: it checks the node, the links and the skill
 * points, and pays the Runes an unlearn or a reset costs (or refuses). Managed face: Kiln.ClientSkills.Unlock / Unlearn /
 * ResetAll (Kiln.Skills). docs/kiln/services/skills.md "From the local player's client"; the game side:
 * docs/re/abilities.md "The client side of a skill request".
 *
 * The game's path. The skill screens send UI command 0x4e (UnlockSkillEvent; skill 0 = reset all) or 0x4f
 * (UnlearnSkillEvent) into the client world; the client frame's input action writer, after the step's input message,
 * turns the local player's event into keen::ecs::ClientPlayerInput.data.unlockSkillAction {skillId, unlearnSkill,
 * resetAllSkills, versionData}, stamped with the client world's step counter. Every later input message carries the whole
 * record; the server's player_skilltree runs the action once, when its version differs from the one it consumed last
 * (ServerConsumedPlayerInput.consumedUnlockSkillAction), and stores that version whether the action succeeded or not.
 *
 * What Kiln does. At kiln.client's observation of the local input writer (the point building input and game input use,
 * sigdb client.input_observation), before that step's input message copies the record, one queued request writes the
 * action's fields and then a new version: the client world's previous step (the step counter minus one). The game never
 * stamps that number again (its next stamp is this step's), and the record shows it stamped nothing at the previous
 * step, so the player's own action of this frame and Kiln's never share a version (the server would drop the second).
 * A request waits, unwritten, while the previous action is unacknowledged: a nonzero action may be replaced only when
 * the hosted server world's consumed version equals it. Local observation counts and PlayerSkillsUi changes are NOT
 * acknowledgements. Even an empty hosted record waits for a fresh consumed-version sample before choosing a version. Joined requests
 * are unavailable (capability reason session) until a real per-action acknowledgement path is proven.
 * Writes also wait for a live matching client world, the InGame HUD, a living/ready NetworkActor and no Teleport.
 * Missing reflection or kiln.ui screen support leaves the producer unavailable. One request at a time for the client.
 *
 * Request life (status().state):
 *   QUEUED     waiting for the input path (the player's own pending action, the first visit, blocked input);
 *              TIMEOUT after KILN_SKILL_INPUT_QUEUE_MS
 *   SENT       written into the local player's ClientPlayerInput (status().version); each input message carries it
 *   CONSUMED   final: the hosted server world's consumed version is the request's (a host only): the game's handler ran
 *              it, paid and applied, or refused (no Runes, no points, an unknown or unlinked node). Read the tree.
 *   APPLIED    final, reserved for joined clients (not reached while joined requests are refused): the local player's skill
 *              data the server replicates (keen::ecs::PlayerSkillsUi) changed after the request was sent: the server
 *              took it (or something changed the tree at the same moment)
 *   DELIVERED  final: on a host, unchanged for 10 x KILN_SKILL_INPUT_HOLD_STEPS observation steps without confirmation
 *              (flag UNCONFIRMED; joined requests are refused). Despite its name, this proves neither message send
 *              nor delivery nor execution; it never allows a later request to replace the action.
 *   SUPERSEDED final: the player's own skill action replaced it in the input before it was confirmed, or the local
 *              player's input record changed (respawn); the server may or may not have run it: read the tree
 *   TIMEOUT    final: still queued after KILN_SKILL_INPUT_QUEUE_MS
 *   CANCELLED  final: cancelled while queued, its owner revoked while queued, its client world stopped, the producer
 *              was rebound, or a guarded copy faulted
 * A final request frees the caller's slot, not permission to overwrite an unacknowledged action. Nothing Kiln wrote
 * is ever written again: a request is written at most once. An immediately following player click can supersede it.
 *
 * Refusals of submit, in order: KILN_ERR_INVALID_ARGUMENT (no record or out, a short record, owner 0); KILN_ERR_REVOKED;
 * KILN_ERR_UNAVAILABLE (a dedicated server, safe idle, or this build's path is not proven: no observation point, the
 * game's skill action stores not found by sigdb client.skill_input_sites, or their offsets or the stamp's getter not the
 * ones the build's reflection and observation name; or a joined session without a proven acknowledgement path;
 * capability client.skill_input says which); KILN_ERR_INVALID_ARGUMENT
 * (op above 2, UNLOCK or UNLEARN without a node, RESET with one, reserved not 0); KILN_SKILL_INPUT_ERR_STALE (no live
 * client world, or expected_session names another); the first install (KILN_ERR_UNAVAILABLE when it fails);
 * KILN_SKILL_INPUT_ERR_BUSY (a request of any owner is open).
 *
 * Threads: submit, status and cancel from any thread; none waits for the game (the first submit of the process may take a
 * few milliseconds: it hooks the observation point if building input or game input did not). The producer runs on the
 * game's main thread inside the input writer and never waits for a caller. Lazy: nothing is hooked before the first submit.
 */
#ifndef KILN_CLIENT_SKILL_INPUT_H
#define KILN_CLIENT_SKILL_INPUT_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif

#define KILN_CLIENT_SKILL_INPUT_SERVICE "kiln.client.skill_input"
#define KILN_CLIENT_SKILL_INPUT_VERSION 1u

/* Base observation grace; a host waits ten times this before ending DELIVERED without confirmation.
 * These are not transport acknowledgements and never permit replacing the action. */
#define KILN_SKILL_INPUT_HOLD_STEPS 60u
/* A request still queued after this long ends TIMEOUT. */
#define KILN_SKILL_INPUT_QUEUE_MS 10000u

/* KilnSkillInputRequest.op */
enum {
    KILN_SKILL_INPUT_UNLOCK = 0,  /* unlock `node` (the game's skill screen's unlock: costs a skill point) */
    KILN_SKILL_INPUT_UNLEARN = 1, /* unlearn `node` (the respec tree's unlearn: costs the node's Runes) */
    KILN_SKILL_INPUT_RESET = 2,   /* reset the whole tree (the Flame Altar's reskill: costs Runes, free when the world's
                                     free-skills setting is on); node 0 */
};

/* KilnSkillInputStatus.state */
enum {
    KILN_SKILL_INPUT_UNKNOWN = 0, /* not the caller's latest request */
    KILN_SKILL_INPUT_QUEUED = 1,
    KILN_SKILL_INPUT_SENT = 2,
    KILN_SKILL_INPUT_CONSUMED = 3,
    KILN_SKILL_INPUT_APPLIED = 4,
    KILN_SKILL_INPUT_DELIVERED = 5,
    KILN_SKILL_INPUT_SUPERSEDED = 6,
    KILN_SKILL_INPUT_TIMEOUT = 7,
    KILN_SKILL_INPUT_CANCELLED = 8,
};

/* KilnSkillInputStatus.flags */
enum {
    KILN_SKILL_INPUT_HOST = 1u,        /* the hosted server world's consumed version was read for this request */
    KILN_SKILL_INPUT_UNCONFIRMED = 2u, /* DELIVERED without a consumed-version confirmation */
};

#define KILN_SKILL_INPUT_ERR_BUSY 200  /* a request (of any owner) is open */
#define KILN_SKILL_INPUT_ERR_STALE 201 /* no client world is live, or expected_session is not its session */

typedef struct KilnSkillInputRequest {
    uint32_t size;     /* set by the caller: sizeof(KilnSkillInputRequest) */
    uint32_t op;       /* KILN_SKILL_INPUT_UNLOCK / _UNLEARN / _RESET */
    uint32_t node;     /* the skill node id (keen::SkillNodeId); 0 for RESET */
    uint32_t reserved; /* 0 */
} KilnSkillInputRequest;

typedef struct KilnSkillInputStatus {
    uint32_t size;     /* set by the caller: sizeof(KilnSkillInputStatus) */
    uint32_t state;    /* KILN_SKILL_INPUT_* (UNKNOWN for any id but the caller's latest) */
    uint32_t op;       /* the request's op and node */
    uint32_t node;
    KilnEntity player; /* the local player it was written for (0 before SENT) */
    uint32_t version;  /* the unlockSkillAction version Kiln wrote (0 before SENT) */
    uint32_t flags;    /* KILN_SKILL_INPUT_HOST, _UNCONFIRMED */
    uint32_t steps;    /* distinct input observation steps since writing; not a delivery count */
    uint64_t age_ms;   /* since submit */
} KilnSkillInputStatus;

typedef struct KilnClientSkillInputApi {
    KilnServiceHeader header; /* { sizeof(KilnClientSkillInputApi), KILN_CLIENT_SKILL_INPUT_VERSION } */
    /* Queues one request for the live client session (`expected_session` 0, or KilnClientState.client_session).
     * *request_id: its id, never 0. Refusals above. */
    KilnResult(KILN_CALL* submit)(KilnOwner owner, uint64_t expected_session, const KilnSkillInputRequest* request,
                                  uint32_t* request_id);
    /* A copy of the request's state; any id but the caller's latest answers UNKNOWN. KILN_ERR_INVALID_ARGUMENT (no out, a
     * short out, owner 0), KILN_ERR_REVOKED, KILN_ERR_UNAVAILABLE (a dedicated server, safe idle). */
    KilnResult(KILN_CALL* status)(KilnOwner owner, uint32_t request_id, KilnSkillInputStatus* out);
    /* *cancelled 1 for the caller's latest request while QUEUED; a SENT one cannot be called back (0). */
    KilnResult(KILN_CALL* cancel)(KilnOwner owner, uint32_t request_id, uint32_t* cancelled);
} KilnClientSkillInputApi;

#ifdef __cplusplus
}
static_assert(sizeof(KilnSkillInputRequest) == 16, "KilnSkillInputRequest layout");
static_assert(sizeof(KilnSkillInputStatus) == 40, "KilnSkillInputStatus layout");
static_assert(sizeof(KilnClientSkillInputApi) == 32, "KilnClientSkillInputApi layout");
#endif
#endif
