// SPDX-License-Identifier: MIT
// kiln.gameplay.protect on the host: the kind rules, the object table's checks, the input actions' pending test and
// consume write (the refusal), slot numbering. No game, no Wine.
#include "../protect_core.h"

#include <cstdio>
#include <vector>

using namespace kg::protect;

namespace {
int checks = 0, failed = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAIL %d %s\n", __LINE__, #x); } } while (0)

void test_kinds() {
    KindFacts f;
    CHECK(classify(f) == KILN_GAMEPLAY_KIND_NONE);  // nothing: no offer, no kind
    f.offer = true;
    CHECK(classify(f) == KILN_GAMEPLAY_KIND_OTHER);
    KindFacts chest;
    chest.inventory = true;
    chest.offer = true;
    CHECK(classify(chest) == KILN_GAMEPLAY_KIND_CONTAINER);
    KindFacts npc_inv = chest;
    npc_inv.inventory_flags = kInventoryIsNpc;
    CHECK(classify(npc_inv) == KILN_GAMEPLAY_KIND_OTHER);  // an NPC's inventory without NPC components is no container
    npc_inv.npc = true;
    CHECK(classify(npc_inv) == KILN_GAMEPLAY_KIND_NPC);
    KindFacts player = chest;
    player.player = true;
    player.inventory_flags = kInventoryIsPlayer;
    CHECK(classify(player) == KILN_GAMEPLAY_KIND_NONE);
    KindFacts forge = chest;
    forge.station = true;
    CHECK(classify(forge) == KILN_GAMEPLAY_KIND_STATION);  // a station's inventory is the station
    KindFacts altar = forge;
    altar.altar = true;
    CHECK(classify(altar) == KILN_GAMEPLAY_KIND_ALTAR);
    KindFacts door;
    door.toggle = true;
    door.path_grid = true;
    CHECK(classify(door) == KILN_GAMEPLAY_KIND_DOOR);
    door.path_grid = false;
    CHECK(classify(door) == KILN_GAMEPLAY_KIND_SWITCH);
    KindFacts bed;
    bed.attachment = true;
    bed.comfort = true;
    bed.comfort_category = kComfortBed;
    CHECK(classify(bed) == KILN_GAMEPLAY_KIND_BED);
    bed.comfort_category = 2;  // a chair
    CHECK(classify(bed) == KILN_GAMEPLAY_KIND_OTHER);
    KindFacts portal;
    portal.portal = true;
    CHECK(classify(portal) == KILN_GAMEPLAY_KIND_PORTAL);
    KindFacts animal;
    animal.creature = true;
    animal.inventory = true;
    CHECK(classify(animal) == KILN_GAMEPLAY_KIND_CREATURE);
}

Object obj(uint32_t id, uint32_t entity, uint32_t deny, std::vector<uint64_t> allowed = {}, std::vector<uint32_t> slots = {},
           bool admins = true) {
    Object o;
    o.id = id;
    o.entity = entity;
    o.deny = deny;
    o.flags = admins ? KILN_GAMEPLAY_OBJECT_ALLOW_ADMINS : 0;
    o.allowed = std::move(allowed);
    o.slots = std::move(slots);
    return o;
}

void test_objects() {
    const std::vector<PlayerBits> players = {{1, 111, false}, {2, 222, false}, {3, 333, true}};
    ObjectSet s;
    s.objects.push_back(obj(5, 4000, KILN_GAMEPLAY_DENY_INTERACT | KILN_GAMEPLAY_DENY_TRANSFER, {111}));
    s.objects.push_back(obj(6, 4001, KILN_GAMEPLAY_DENY_TRANSFER, {}, {0, 1}, false));
    for (auto& o : s.objects) {
        o.allowed_mask = mask_for(o, players);
        s.deny_union |= o.deny;
    }
    CHECK(s.check(2, 4000, KILN_GAMEPLAY_DENY_INTERACT) == 5);   // a stranger
    CHECK(s.check(1, 4000, KILN_GAMEPLAY_DENY_INTERACT) == 0);   // the owner
    CHECK(s.check(3, 4000, KILN_GAMEPLAY_DENY_INTERACT) == 0);   // an admin (allowed by default)
    CHECK(s.check(2, 4000, KILN_GAMEPLAY_DENY_LOOT) == 0);       // not denied
    CHECK(s.check(2, 4002, KILN_GAMEPLAY_DENY_INTERACT) == 0);   // another entity
    CHECK(s.check(0, 4000, KILN_GAMEPLAY_DENY_INTERACT) == 0);   // not a player (a villager)
    // slots: only moves that touch protected slots, an unknown slot counts as protected; admins not allowed here
    CHECK(s.check(2, 4001, KILN_GAMEPLAY_DENY_TRANSFER, 1) == 6);
    CHECK(s.check(2, 4001, KILN_GAMEPLAY_DENY_TRANSFER, 5) == 0);
    CHECK(s.check(2, 4001, KILN_GAMEPLAY_DENY_TRANSFER, kNoSlot) == 6);
    CHECK(s.check(3, 4001, KILN_GAMEPLAY_DENY_TRANSFER, 0) == 6);
    // nothing denies a kind the union does not have
    ObjectSet empty;
    CHECK(empty.check(2, 4000, KILN_GAMEPLAY_DENY_INTERACT) == 0);

    // copy_in's refusals
    Object o;
    KilnGameplayObject in{};
    in.size = sizeof in;
    in.entity = 4000;
    in.deny = KILN_GAMEPLAY_DENY_INTERACT;
    CHECK(copy_in(&in, &o) == CopyOk && o.slots.empty() && o.flags == 0);
    in.entity = 7;  // a player
    CHECK(copy_in(&in, &o) == CopyBad);
    in.entity = 0;
    CHECK(copy_in(&in, &o) == CopyBad);
    in.entity = 4000;
    in.deny = KILN_GAMEPLAY_DENY_SPAWN;  // not an object action
    CHECK(copy_in(&in, &o) == CopyBad);
    in.deny = 0;
    CHECK(copy_in(&in, &o) == CopyBad);
    in.deny = KILN_GAMEPLAY_DENY_TRANSFER;
    const uint32_t slots[] = {5, 1, 5};
    in.slots = slots;
    in.slot_count = 3;
    in.flags = KILN_GAMEPLAY_OBJECT_ALLOW_ADMINS | 0x80;
    const char name[] = "Lena's chest";
    in.name = KilnStr{name, sizeof name - 1};
    CHECK(copy_in(&in, &o) == CopyOk && (o.slots == std::vector<uint32_t>{1, 5}) &&
          o.flags == KILN_GAMEPLAY_OBJECT_ALLOW_ADMINS && o.name == "Lena's chest");
    in.slots = nullptr;
    CHECK(copy_in(&in, &o) == CopyBad);
    in.size = 8;
    CHECK(copy_in(&in, &o) == CopyBad);

    // since 0.2.0-dev.32.17: a station's buttons (DENY_STATION) are an object action; ALL3 bounds every action
    KilnGameplayObject st{};
    st.size = sizeof st;
    st.entity = 4003;
    st.deny = KILN_GAMEPLAY_DENY_STATION;
    Object so;
    CHECK(copy_in(&st, &so) == CopyOk && so.deny == KILN_GAMEPLAY_DENY_STATION);
    st.deny = KILN_GAMEPLAY_DENY_STATION | KILN_GAMEPLAY_DENY_CRAFT;
    CHECK(copy_in(&st, &so) == CopyOk);
    st.deny = 0x400;  // no such action
    CHECK(copy_in(&st, &so) == CopyBad);
    static_assert((KILN_GAMEPLAY_DENY_ALL3 & ~KILN_GAMEPLAY_DENY_ALL2) == KILN_GAMEPLAY_DENY_STATION);
    ObjectSet ss;
    ss.objects.push_back(obj(9, 4003, KILN_GAMEPLAY_DENY_STATION, {111}));
    for (auto& x : ss.objects) {
        x.allowed_mask = mask_for(x, players);
        ss.deny_union |= x.deny;
    }
    CHECK(ss.check(2, 4003, KILN_GAMEPLAY_DENY_STATION) == 9);  // a stranger presses a button
    CHECK(ss.check(1, 4003, KILN_GAMEPLAY_DENY_STATION) == 0);  // the owner
    CHECK(ss.check(2, 4003, KILN_GAMEPLAY_DENY_CRAFT) == 0);    // STATION alone does not refuse crafts
}

// PlayerInput / ServerConsumedPlayerInput as the server lays them out on 26430253 (the captured sigdb values).
InputLayout layout() {
    InputLayout l;
    l.tr_version = 0x08, l.tr_consumed = 0x20, l.tr_source = 0x0c, l.tr_target = 0x10, l.tr_from_slot = 0x14,
    l.tr_to_slot = 0x1c, l.tr_type = 0x24, l.tr_flags = 0x25, l.tr_amount = 0x26;
    l.sort_version = 0x70, l.sort_consumed = 0x24, l.sort_target = 0x74;
    l.dep_version = 0x108, l.dep_consumed = 0x48, l.dep_target = 0x100, l.dep_enable = 0x104;
    l.up_version = 0x144, l.up_consumed = 0x4c, l.up_storage = 0x10c;
    l.alt_version = 0x218, l.alt_consumed = 0x84, l.alt_base = 0x214, l.alt_type = 0x21c;
    return l;
}

template <typename T>
void put(std::vector<uint8_t>& b, int64_t off, T v) { std::memcpy(b.data() + off, &v, sizeof v); }

void test_actions() {
    const InputLayout l = layout();
    CHECK(l.transfer() && l.container_ops() && l.altar());
    CHECK(!InputLayout{}.transfer() && !InputLayout{}.altar());
    std::vector<uint8_t> pi(1472, 0), sc(224, 0);
    uint32_t v = 0;
    // nothing new: nothing pending
    CHECK(!pending(pi.data(), 1472, sc.data(), 224, l.tr_version, l.tr_consumed, transfer_end(l), &v));
    // a transfer: chest 4000's slot (inventory 4100, index 3) into the player's inventory, Half
    put<uint32_t>(pi, l.tr_version, 17);
    put<uint32_t>(pi, l.tr_source, 0);
    put<uint32_t>(pi, l.tr_target, 2);
    put<uint32_t>(pi, l.tr_from_slot, 4100);
    pi[l.tr_from_slot + 4] = 3;
    pi[l.tr_type] = KILN_GAMEPLAY_TRANSFER_HALF;
    put<uint16_t>(pi, l.tr_amount, 0);
    put<uint32_t>(sc, l.tr_consumed, 16);
    CHECK(pending(pi.data(), 1472, sc.data(), 224, l.tr_version, l.tr_consumed, transfer_end(l), &v) && v == 17);
    const Transfer t = read_transfer(pi.data(), l, v);
    CHECK(t.source == 0 && t.target == 2 && t.from.entity == 4100 && t.from.index == 3 && t.to.none() &&
          t.type == KILN_GAMEPLAY_TRANSFER_HALF);
    CHECK(transfer_count(t.type, t.amount, 7) == 4 && transfer_count(KILN_GAMEPLAY_TRANSFER_ONE, 0, 7) == 1 &&
          transfer_count(KILN_GAMEPLAY_TRANSFER_ALL, 0, 7) == 7 && transfer_count(KILN_GAMEPLAY_TRANSFER_AMOUNT, 5, 7) == 5);
    // the refusal: the consumed field takes the new version, and the action is no longer pending
    consume(sc.data(), l.tr_consumed, v);
    CHECK(rd<uint32_t>(sc.data(), l.tr_consumed) == 17);
    CHECK(!pending(pi.data(), 1472, sc.data(), 224, l.tr_version, l.tr_consumed, transfer_end(l), &v));
    // nothing else in either component changed
    std::vector<uint8_t> sc2(224, 0);
    put<uint32_t>(sc2, l.tr_consumed, 17);
    CHECK(sc == sc2);
    // components too small for the layout: never pending (no read past them)
    CHECK(!pending(pi.data(), 0x20, sc.data(), 224, l.tr_version, l.tr_consumed, transfer_end(l), &v));
    CHECK(!pending(pi.data(), 1472, sc.data(), 0x20, l.tr_version, l.tr_consumed, transfer_end(l), &v));
    // the altar action and the sort, each with its own consumed field
    put<uint32_t>(pi, l.alt_version, 3);
    put<uint32_t>(pi, l.alt_base, 4200);
    pi[l.alt_type] = KILN_GAMEPLAY_ALTAR_ABANDON;
    CHECK(pending(pi.data(), 1472, sc.data(), 224, l.alt_version, l.alt_consumed, l.alt_type + 1, &v) && v == 3);
    consume(sc.data(), l.alt_consumed, v);
    CHECK(!pending(pi.data(), 1472, sc.data(), 224, l.alt_version, l.alt_consumed, l.alt_type + 1, &v));
    CHECK(rd<uint32_t>(sc.data(), l.tr_consumed) == 17);  // the transfer's field untouched
    put<uint32_t>(pi, l.sort_version, 9);
    CHECK(pending(pi.data(), 1472, sc.data(), 224, l.sort_version, l.sort_consumed, l.sort_target + 4, &v) && v == 9);
}

// The transfer handler (S 0x19e860) tests the flags before the type: quick stack (RefillStacks) and the move to the
// action bar or backpack run whatever the type says, then One/Half/All/Amount (with MoveAllStacks: move all), then
// Destroy; any other type moves nothing.
void test_transfer_paths() {
    InputLayout l = layout();
    CHECK(l.transfer());
    InputLayout no_flags = l;
    no_flags.tr_flags = -1;
    CHECK(!no_flags.transfer());  // the flags are part of the feature: without them a quick stack would go unseen
    CHECK(transfer_end(l) >= l.tr_flags + 1);
    std::vector<uint8_t> pi(1472, 0);
    pi[l.tr_type] = kTransferTypeDestroy;
    pi[l.tr_flags] = kTransferRefillStacks;
    put<uint32_t>(pi, l.tr_source, 2);
    put<uint32_t>(pi, l.tr_target, 4000);
    const Transfer t = read_transfer(pi.data(), l, 5);
    CHECK(t.flags == kTransferRefillStacks && t.type == kTransferTypeDestroy);
    CHECK(transfer_path(t.type, t.flags) == TransferPath::Move);  // a quick stack with type Destroy still moves
    CHECK(transfer_path(0xEE, kTransferToBackpack) == TransferPath::Move);
    CHECK(transfer_path(kTransferTypeDestroy, kTransferToActionbar) == TransferPath::Move);
    CHECK(transfer_path(KILN_GAMEPLAY_TRANSFER_ALL, kTransferMoveAll) == TransferPath::Move);
    CHECK(transfer_path(KILN_GAMEPLAY_TRANSFER_ONE, 0) == TransferPath::Move);
    CHECK(transfer_path(KILN_GAMEPLAY_TRANSFER_AMOUNT, kTransferGift) == TransferPath::Move);
    CHECK(transfer_path(kTransferTypeDestroy, 0) == TransferPath::Destroy);
    CHECK(transfer_path(kTransferTypeDestroy, kTransferMoveAll) == TransferPath::Destroy);  // move all needs a move type
    CHECK(transfer_path(5, 0) == TransferPath::None);
    CHECK(transfer_path(0xFF, kTransferMoveAll) == TransferPath::None);
    // the event's How: a flag move with another type is a whole-stack move
    CHECK(transfer_how(kTransferTypeDestroy) == KILN_GAMEPLAY_TRANSFER_ALL && transfer_how(0xEE) == KILN_GAMEPLAY_TRANSFER_ALL);
    CHECK(transfer_how(KILN_GAMEPLAY_TRANSFER_HALF) == KILN_GAMEPLAY_TRANSFER_HALF);
}

// The containers an action can touch: a client may put its own entity in the owner field the game does not use for a
// path (the action bar / backpack move and a Destroy take the source slot, a quick stack and move all the owners), so
// every named side is checked; players are no containers.
void test_transfer_sides() {
    Side out[4];
    // ToBackpack with the player as the named source and a chest's slot: the chest is checked
    uint32_t n = transfer_sides(TransferPath::Move, 2, 4000, 2, 2, out);
    CHECK(n == 1 && out[0].entity == 4000 && out[0].source);
    // a quick stack from the player into a chest, the chest named as the target owner
    n = transfer_sides(TransferPath::Move, 2, 0, 4001, 0, out);
    CHECK(n == 1 && out[0].entity == 4001 && !out[0].source);
    // chest to chest: both, sources first, no duplicates
    n = transfer_sides(TransferPath::Move, 4000, 4000, 4001, 4001, out);
    CHECK(n == 2 && out[0].entity == 4000 && out[0].source && out[1].entity == 4001 && !out[1].source);
    // the player's own inventories, or another player's: nothing to check
    CHECK(transfer_sides(TransferPath::Move, 2, 2, 3, 0, out) == 0);
    // a Destroy uses the source slot only: a named source owner is not what the game destroys from
    n = transfer_sides(TransferPath::Destroy, 2, 4000, 0, 0, out);
    CHECK(n == 1 && out[0].entity == 4000);
    CHECK(transfer_sides(TransferPath::Destroy, 4000, 2, 0, 0, out) == 0);  // the player's own stack: a discard
    CHECK(transfer_sides(TransferPath::None, 4000, 4000, 4001, 4001, out) == 0);
}

void test_area_deposit() {
    // chest 4000 is protected (objects say so), chest 4001 stands in a zone that denies Transfer
    auto object = [](uint32_t player, uint32_t e) { return e == 4000 && player != 1; };  // player 1 owns it
    auto zone = [](uint32_t, uint32_t e) { return e == 4001; };
    CHECK(area_deposit_refused(2, 4000, 2, false, false, object, zone));       // a stranger's deposit into it
    CHECK(!area_deposit_refused(1, 4000, 1, false, false, object, zone));      // the owner's
    CHECK(area_deposit_refused(4000, 2, 2, false, false, object, zone));       // out of it (move all)
    CHECK(area_deposit_refused(2, 4001, 2, false, false, object, zone));       // the zone
    CHECK(!area_deposit_refused(2, 4002, 2, false, false, object, zone));      // an open chest
    CHECK(!area_deposit_refused(2, 4000, 2, true, false, object, zone));       // a mod's Items.Move
    CHECK(!area_deposit_refused(2, 4000, 2, false, true, object, zone));       // a handler allowed it in Pre
    CHECK(!area_deposit_refused(5000, 4000, 0, false, false, object, zone));   // no player on either side
    CHECK(!area_deposit_refused(2, 2, 2, false, false, object, zone));         // the player's own inventories
}

void test_slots() {
    uint32_t links[16] = {};
    links[0] = 900;  // customization
    links[3] = 903;  // the backpack's first page
    CHECK(slot_number(links, SlotId{903, 2}) == 26);
    CHECK(slot_number(links, SlotId{900, 0}) == 0);
    CHECK(slot_number(links, SlotId{999, 0}) == kNoSlot);
    CHECK(slot_number(links, SlotId{903, 8}) == kNoSlot);
    CHECK(slot_number(links, SlotId{}) == kNoSlot);
}
}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    test_kinds();
    test_objects();
    test_actions();
    test_transfer_paths();
    test_transfer_sides();
    test_area_deposit();
    test_slots();
    std::printf("protect: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
