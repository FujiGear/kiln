/* SPDX-License-Identifier: MIT
 * kiln.combat.damage v1 (Kiln 0.2.0-dev.32.9, kiln#174): the end of the game's damage computation. Published by
 * kiln-combat.dll. Managed face: Kiln.Combat's Combat.OnDamageCalculated. Usage: docs/kiln/services/combat.md
 * ("Damage calculation"); evidence: docs/re/combat.md ("Damage computation").
 *
 * Every hit the game computes goes through the Impact native applyDamage: weapon swings, projectiles, explosions,
 * creature attacks and the ticks of zone spells (Blizzard's zone calls it once per tick and target). Inside it the game
 * builds the hit as 13 per-type values (KILN_DAMAGE_TYPES, DamageSetup's order: Cut Pierce Blunt Fire Ice Fog Lightning
 * Healing Poison Wood Stone Metal Explosion):
 *   raw         the call's Damage config, absolute (weapon/spell power x its type distribution);
 *   base        raw x stat_scale x weapon_scale x attack_mod (types 0-6 and 8; healing x attack_mod; wood..explosion
 *               unscaled): the part a critical hit multiplies;
 *   hit         base + every percent bonus, each added as (f - 1) x base: DamageMod (players), Melee/Ranged/Magic
 *               DamageMod and their per-type parts, ToolDamageMod_*, DamageModSkillShot, DamageModAgainst_*;
 *   pre_target  hit + (crit_factor - 1) x base when the crit roll landed, + the backstab/sneak/merciless increment;
 *   susceptible pre_target x the target's DamageSusceptibility (Physical or Magical, and the type's own);
 *   final       susceptible after the target's armour (Armor_*_Mod, then ArmorPoints_* per type, not below 0).
 * The health change is round_half_away(|healing| - sum of the other twelve): negative for damage.
 *
 * While a dispatcher is set, the dispatcher runs once per applyDamage call that computes a hit, right after the game's
 * final sum and before the game uses it (the immune and ineffective tests, the block, the visceral kill rule and the
 * hit record kiln.combat's EntityHurtEvent is built from). It reads the parts and may change `amount` (the health change
 * the hit applies) and `crit` (the hit's Crit flag, HitEvent flag 8: the client's critical number). Nothing changed: the
 * game's own result, byte for byte. Not seen here: Kiln's own hits (kiln.combat damage(): true damage, no applyDamage),
 * fall, drowning and regeneration (no hit), and calls that stop before computing (PvP off, a repeat hit).
 * Limits that stay the game's: a target the game makes immune (flags KILN_DAMAGE_HIT_IMMUNE) takes 0 whatever `amount`
 * says, and a hit the target blocks takes no health (the block is decided after this point, from the pre-armour sum).
 *
 * Threads: the dispatcher runs on the thread that runs the game's Impact programs (the server world's thread on a
 * dedicated server), inside the simulation step: it must not block or call tick-only functions. set_dispatcher on the
 * tick thread (it installs four kiln.hooks mid links inside applyDamage the first time a dispatcher is set; nothing is
 * hooked before); status on any thread. Server worlds only: a dedicated server, or a client that hosts its own game
 * (applyDamage does not run on a joined client).
 *
 * Per build (sigdb feature combat.damage_calc, sigdb/symbols/server.d/combat-damage.json): the function, the four mid
 * sites, the frame slots and the registers they read. Off with its reason when any of them does not resolve. The table
 * only grows at the end; check header.size before using a member added later. */
#ifndef KILN_COMBAT_DAMAGE_H
#define KILN_COMBAT_DAMAGE_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif

#define KILN_COMBAT_DAMAGE_SERVICE "kiln.combat.damage"
#define KILN_COMBAT_DAMAGE_VERSION 1u
#define KILN_DAMAGE_TYPES 13u

/* KilnDamageHit.flags */
#define KILN_DAMAGE_HIT_HEALING 0x1u         /* a healing hit (its Damage config has Healing): amount is positive */
#define KILN_DAMAGE_HIT_IMMUNE 0x2u          /* the game makes the target immune: it takes 0 whatever amount says */
#define KILN_DAMAGE_HIT_PLAYER_ATTACKER 0x4u /* the root attacker is a player (entity 1..1023) */
#define KILN_DAMAGE_HIT_RAW 0x8u             /* raw and attack_mod were read (else 0 and 1) */
#define KILN_DAMAGE_HIT_TARGET 0x10u         /* pre_target was read (else a copy of hit) */

typedef struct KilnDamageHit {
    uint32_t size;               /* sizeof(KilnDamageHit) */
    uint32_t flags;              /* KILN_DAMAGE_HIT_* */
    KilnEntity attacker;         /* the hit's root source: the player behind a swing, a projectile or a zone tick */
    KilnEntity target;           /* the entity hit */
    uint32_t impact_id;          /* the impact instance (one swing, projectile or zone): the same id as the hit's record */
    uint32_t program_id;         /* the calling Impact program (FNV-1a-32 of its GUID) */
    uint32_t attack_category;    /* the game's AttackCategoryMask after its own adjustments: bit n = keen::impact::AttackCategory n
                                    (Melee 0, Ranged 1, Magic 2, AoE 5 on 26430253 / 27054986) */
    uint32_t reserved0;
    float raw[KILN_DAMAGE_TYPES];
    float base[KILN_DAMAGE_TYPES];
    float hit[KILN_DAMAGE_TYPES];
    float pre_target[KILN_DAMAGE_TYPES];
    float susceptible[KILN_DAMAGE_TYPES];
    float final_value[KILN_DAMAGE_TYPES];
    float stat_scale;            /* 1 + the damageScaleAttribute's points x the balancing table's damage per point (1 without) */
    float weapon_scale;          /* the attacker's float attribute the hit's weapon category names (1 without) */
    float attack_mod;            /* the call's AttackMod (1 when it is not connected or not read) */
    float crit_chance;           /* what the game compared its roll with: CritChance + the category and soaked adders */
    float crit_factor;           /* CritDamageMod (+ CritDamageMod_Vs_Soaked on a soaked target): a crit adds
                                    (crit_factor - 1) x base */
    int32_t raw_amount;          /* the game's rounded health change of raw, */
    int32_t hit_amount;          /* of hit (the ordinary hit before crit and target), */
    int32_t game_amount;         /* and of final (0 for an immune target): what the hit applies without a change */
    int32_t amount;              /* in/out: the health change the hit applies (starts at game_amount; negative = damage) */
    uint8_t game_crit;           /* the game's crit flag: the roll landed and changed a type the target does not negate */
    uint8_t crit;                /* in/out: the hit's Crit flag (starts at game_crit) */
    uint8_t reserved1[2];
} KilnDamageHit;

/* The dispatcher. `hit` lives on the game's stack for the call only. */
typedef void(KILN_CALL* KilnDamageFn)(KilnDamageHit* hit, void* user);

typedef struct KilnDamageStatus {
    uint32_t size;               /* in: sizeof(KilnDamageStatus) */
    uint32_t available;          /* 1: combat.damage_calc resolved on this build (a dispatcher can be set) */
    uint32_t installed;          /* 1: the mid links are in */
    uint32_t dispatcher;         /* 1: a dispatcher is set */
    uint64_t calls;              /* hits that reached the final sum while the links were in */
    uint64_t dispatched;         /* of those, given to the dispatcher */
    uint64_t amount_changed;     /* hits whose amount the dispatcher changed (and the game applied) */
    uint64_t crit_changed;       /* hits whose Crit flag it changed */
    uint64_t partial;            /* hits dispatched without the raw or the pre-target stage (flags tell) */
    uint64_t faults;             /* dispatcher calls that faulted (the game's result stood) */
    uint64_t slow;               /* dispatcher calls over 0.2 ms */
    char detail[184];            /* why available or installed is 0 ("" when both are 1), NUL-terminated */
} KilnDamageStatus;

typedef struct KilnCombatDamageApi {
    KilnServiceHeader header; /* { sizeof(KilnCombatDamageApi), KILN_COMBAT_DAMAGE_VERSION } */
    /* tick. Sets the one dispatcher (fn NULL: none; hits are untouched from the next call on). The first non-NULL fn
     * installs the mid links (checked: no thread of the game inside the bytes they replace); they stay for the
     * process and do nothing without a dispatcher. UNAVAILABLE: combat.damage_calc did not resolve, or a link could
     * not be installed (status.detail says which); WRONG_THREAD: not the tick thread. `fn`/`user` must stay valid
     * until a call in flight returns after it was replaced. */
    KilnResult(KILN_CALL* set_dispatcher)(KilnDamageFn fn, void* user);
    /* any thread. */
    KilnResult(KILN_CALL* status)(KilnDamageStatus* out);
} KilnCombatDamageApi;

#ifdef __cplusplus
static_assert(sizeof(KilnDamageHit) == 384, "KilnDamageHit layout (managed mirror: Kiln.Combat/DamageNative.cs)");
static_assert(sizeof(KilnDamageStatus) == 256, "KilnDamageStatus layout (managed mirror: Kiln.Combat/DamageNative.cs)");
}
#endif

#endif /* KILN_COMBAT_DAMAGE_H */
