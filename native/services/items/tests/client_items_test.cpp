// SPDX-License-Identifier: MIT
// kiln.items.client's moves (kiln_items_client.h, since 0.2.0-dev.32.13), the pure part (client_items_logic.h) on the
// host, no game: the ABI layout the managed side mirrors, the UI command layout check, the command id found in jump
// tables, the move rules, the command a move becomes (Quick Deposit's deposit and split, byte for byte), and the queue's
// pacing, timeout, cancel and drops.
//   tests/client_items_logic_test.sh
#include <cstddef>
#include <cstdio>
#include <vector>

#include "../client_items_logic.h"

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        ++g_checks;                                                           \
        if (!(c)) {                                                           \
            ++g_failed;                                                       \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);          \
        }                                                                     \
    } while (0)

using namespace kitems::client_moves;

// The layout client 26430625, 27054636 and 27063612 capture (Quick Deposit's kCmd* for 26430625).
static CommandLayout qd_layout() {
    CommandLayout l;
    l.flag_index = 0x04;
    l.flag_on = 0x08;
    l.target = 0x0c;
    l.target_slot = 0x10;
    l.source = 0x18;
    l.source_slot = 0x1c;
    l.type = 0x24;
    l.amount = 0x26;
    return l;
}

// The values the three builds' reflection names (One 0, Half 1, All 2, CustomAmount 3, Destroy 4; RefillStacks 1,
// MoveAllStacks 2, ToActionbar 3, ToBackpack 4, Gifting 0).
static GameValues reflected() {
    GameValues g;
    for (int i = 0; i < 5; ++i) g.amount[i] = i;
    for (int i = 1; i < 5; ++i) g.flag[i] = i;
    g.flag[KILN_ITEMS_CLIENT_FLAG_GIFTING] = 0;
    return g;
}

static KilnItemsClientMove move() {
    KilnItemsClientMove m{};
    m.size = sizeof m;
    return m;
}

static void abi() {
    CHECK(offsetof(KilnItemsClientMove, source_slot) == 8);
    CHECK(offsetof(KilnItemsClientMove, target_slot) == 16);
    CHECK(offsetof(KilnItemsClientMove, source) == 24);
    CHECK(offsetof(KilnItemsClientMove, target) == 28);
    CHECK(offsetof(KilnItemsClientMove, flag) == 36);
    CHECK(offsetof(KilnItemsClientStatus, queued) == 8);
    CHECK(offsetof(KilnItemsClientStatus, sent) == 16);
    CHECK(offsetof(KilnItemsClientStatus, detail) == 24);
    CHECK(offsetof(KilnItemsClientMoveStatus, move) == 24);
    CHECK(offsetof(KilnItemsClientApi, submit) == 48);
}

static void layouts() {
    CHECK(layout_ok(qd_layout()));
    CommandLayout l = qd_layout();
    l.amount = 0x23;  // over the type byte
    CHECK(!layout_ok(l));
    l = qd_layout();
    l.type = 0;  // the command id's byte
    CHECK(!layout_ok(l));
    l = qd_layout();
    l.source_slot = kBuffer - 4;  // runs past the buffer
    CHECK(!layout_ok(l));
    CHECK(!layout_ok(CommandLayout{}));  // nothing captured
}

static void command_ids() {
    // ids 1..6: id 3 and id 5 share case 2 (the lowest wins), id 6 leads to case 0
    const uint8_t index[] = {0, 1, 2, 1, 2, 0};
    const uint32_t cases[] = {0x1000, 0x2000, 0x3000};
    CHECK(command_of(index, 6, cases, 3, 0x3000) == 3);
    CHECK(command_of(index, 6, cases, 3, 0x2000) == 2);
    CHECK(command_of(index, 6, cases, 3, 0x4000) == 0);
    const uint8_t bad[] = {0, 7};
    CHECK(command_of(bad, 2, cases, 3, 0x4000) == 0);  // an index past the case table
    CHECK(command_of(bad, 2, cases, 3, 0x1000) == 1);  // found before the bad index
}

static void rules() {
    KilnItemsClientMove m = move();
    m.source = 9;
    m.target = 77;
    m.flag = KILN_ITEMS_CLIENT_FLAG_REFILL_STACKS;
    m.amount = KILN_ITEMS_CLIENT_AMOUNT_ALL;
    CHECK(check(m) == KILN_OK);
    KilnItemsClientMove bad = m;
    bad.size = 36;
    CHECK(check(bad) == KILN_ERR_INVALID_ARGUMENT);
    bad = m;
    bad.count = 3;  // a count without AMOUNT_COUNT
    CHECK(check(bad) == KILN_ERR_INVALID_ARGUMENT);
    bad = m;
    bad.amount = KILN_ITEMS_CLIENT_AMOUNT_COUNT;  // AMOUNT_COUNT without one
    CHECK(check(bad) == KILN_ERR_INVALID_ARGUMENT);
    bad.count = 0x10000;
    CHECK(check(bad) == KILN_ERR_INVALID_ARGUMENT);
    bad.count = 0xFFFF;
    CHECK(check(bad) == KILN_OK);
    bad = m;
    bad.amount = KILN_ITEMS_CLIENT_AMOUNT_DESTROY;
    CHECK(check(bad) == KILN_OK);
    bad.amount = 5;
    CHECK(check(bad) == KILN_ERR_INVALID_ARGUMENT);
    bad = m;
    bad.flag = KILN_ITEMS_CLIENT_FLAG_GIFTING;
    CHECK(check(bad) == KILN_OK);
    bad.flag = 6;
    CHECK(check(bad) == KILN_ERR_INVALID_ARGUMENT);
    bad = m;
    bad.source = 0;  // nothing to take from
    CHECK(check(bad) == KILN_ERR_INVALID_ARGUMENT);
    bad.source_slot = KILN_SLOT_ID(40, 3);
    CHECK(check(bad) == KILN_OK);
    bad.source_slot = KILN_SLOT_ID(0, 3);  // a slot of no inventory
    CHECK(check(bad) == KILN_ERR_INVALID_ARGUMENT);
    bad.source_slot = KILN_SLOT_ID(40, 3) | (1ull << 40);  // bits past the index
    CHECK(check(bad) == KILN_ERR_INVALID_ARGUMENT);
    bad = m;
    bad.target = 0;
    CHECK(check(bad) == KILN_ERR_INVALID_ARGUMENT);
}

static uint32_t u32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

static void commands() {
    alignas(16) uint8_t buf[kBuffer];
    const CommandLayout l = qd_layout();
    const GameValues g = reflected();
    // Quick Deposit's deposit (client.cpp 741): flag RefillStacks on, target the chest, source the player, type All
    KilnItemsClientMove deposit = move();
    deposit.source = 9;
    deposit.target = 4242;
    deposit.flag = KILN_ITEMS_CLIENT_FLAG_REFILL_STACKS;
    deposit.amount = KILN_ITEMS_CLIENT_AMOUNT_ALL;
    CHECK(encode(l, 0x30, g, deposit, buf));
    std::vector<uint8_t> want(kBuffer, 0);
    want[0] = 0x30;
    want[0x04] = 1;
    want[0x08] = 1;
    want[0x0c] = 0x92;  // 4242
    want[0x0d] = 0x10;
    want[0x18] = 9;
    want[0x24] = 2;
    CHECK(std::memcmp(buf, want.data(), kBuffer) == 0);
    // Quick Deposit's split (client.cpp 1028): slots set, entities 0, CustomAmount with the count at the amount
    KilnItemsClientMove split = move();
    split.source_slot = KILN_SLOT_ID(501, 7);
    split.target_slot = KILN_SLOT_ID(602, 0);
    split.amount = KILN_ITEMS_CLIENT_AMOUNT_COUNT;
    split.count = 300;
    CHECK(encode(l, 0x2c, g, split, buf));
    CHECK(buf[0] == 0x2c && u32(buf + 0x10) == 602 && buf[0x14] == 0 && u32(buf + 0x1c) == 501 && buf[0x20] == 7);
    CHECK(u32(buf + 0x0c) == 0 && u32(buf + 0x18) == 0 && buf[0x24] == 3 && buf[0x26] == 44 && buf[0x27] == 1);
    CHECK(buf[0x04] == 0 && buf[0x08] == 0);
    // a flag this build does not name, or no command id: nothing to send
    GameValues missing = g;
    missing.flag[KILN_ITEMS_CLIENT_FLAG_TO_BACKPACK] = -1;
    deposit.flag = KILN_ITEMS_CLIENT_FLAG_TO_BACKPACK;
    CHECK(!encode(l, 0x30, missing, deposit, buf));
    missing.flag[KILN_ITEMS_CLIENT_FLAG_TO_BACKPACK] = 8;  // not a bit of the event's byte
    CHECK(!encode(l, 0x30, missing, deposit, buf));
    CHECK(!encode(l, 0, g, split, buf));
    // Gifting is the flags' bit 0: index 0, on
    KilnItemsClientMove gift = move();
    gift.source_slot = KILN_SLOT_ID(501, 1);
    gift.target = 77;
    gift.flag = KILN_ITEMS_CLIENT_FLAG_GIFTING;
    CHECK(encode(l, 0x30, g, gift, buf) && buf[0x04] == 0 && buf[0x08] == 1);
}

static void queue() {
    Queue q;
    const KilnOwner a = 11, b = 22;
    KilnItemsClientMove m = move();
    m.source = 9;
    m.target = 77;
    uint32_t id1 = 0, id2 = 0, id3 = 0;
    CHECK(q.add(a, 1, m, 1000, &id1) == KILN_OK && id1 != 0);
    CHECK(q.add(a, 1, m, 1000, &id2) == KILN_OK && id2 != id1);
    CHECK(q.add(b, 1, m, 1000, &id3) == KILN_OK);
    CHECK(q.queued() == 3);
    Entry e;
    CHECK(q.take(1000, 50, &e) && e.id == id1);
    Entry other;
    CHECK(!q.take(1000, 50, &other));  // one in flight at a time
    Entry seen;
    CHECK(q.find(a, id1, &seen) && seen.state == KILN_ITEMS_CLIENT_MOVE_QUEUED);
    q.finish(e, KILN_ITEMS_CLIENT_MOVE_SENT, 50, 1000);
    CHECK(q.find(a, id1, &seen) && seen.state == KILN_ITEMS_CLIENT_MOVE_SENT && seen.step == 50);
    CHECK(!q.find(b, id1, &seen));  // another owner's id is UNKNOWN
    // the pacing: 100 ms and two client steps
    CHECK(!q.take(1099, 60, &e));
    CHECK(!q.take(1200, 51, &e));
    CHECK(q.take(1100, 52, &e) && e.id == id2);
    q.finish(e, KILN_ITEMS_CLIENT_MOVE_DROPPED, 52, 1100);  // not sent: the pacing does not move on
    CHECK(q.take(1100, 52, &e) && e.id == id3);
    q.finish(e, KILN_ITEMS_CLIENT_MOVE_SENT, 52, 1100);
    CHECK(q.queued() == 0);
    // cancel: only the caller's own, only while queued
    uint32_t id4 = 0, id5 = 0;
    q.add(a, 1, m, 2000, &id4);
    q.add(b, 1, m, 2000, &id5);
    CHECK(q.cancel(b, id4) == 0);
    CHECK(q.cancel(a, id4) == 1);
    CHECK(q.cancel(a, id4) == 0);
    CHECK(q.find(a, id4, &seen) && seen.state == KILN_ITEMS_CLIENT_MOVE_CANCELLED);
    // an owner going drops only its own; a stopped world drops the rest
    uint32_t id6 = 0;
    q.add(a, 1, m, 2000, &id6);
    CHECK(q.drop(KILN_ITEMS_CLIENT_MOVE_CANCELLED, a) == 1);
    CHECK(q.queued() == 1);
    CHECK(q.drop(KILN_ITEMS_CLIENT_MOVE_DROPPED) == 1);
    CHECK(q.find(b, id5, &seen) && seen.state == KILN_ITEMS_CLIENT_MOVE_DROPPED);
    // timeout
    uint32_t id7 = 0;
    q.add(a, 1, m, 3000, &id7);
    q.expire(3000 + KILN_ITEMS_CLIENT_QUEUE_MS - 1);
    CHECK(q.find(a, id7, &seen) && seen.state == KILN_ITEMS_CLIENT_MOVE_QUEUED);
    CHECK(!q.take(3000 + KILN_ITEMS_CLIENT_QUEUE_MS, 1000, &e));
    CHECK(q.find(a, id7, &seen) && seen.state == KILN_ITEMS_CLIENT_MOVE_TIMEOUT);
    // the queue's bound, and the kept moves' bound
    Queue full;
    uint32_t id = 0, first = 0;
    for (uint32_t i = 0; i < KILN_ITEMS_CLIENT_MAX_QUEUED; ++i) CHECK(full.add(a, 1, m, 5000, i ? &id : &first) == KILN_OK);
    CHECK(full.add(a, 1, m, 5000, &id) == KILN_ITEMS_CLIENT_ERR_BUSY);
    CHECK(full.take(5000, 1000, &e));
    CHECK(full.queued() == KILN_ITEMS_CLIENT_MAX_QUEUED);
    CHECK(full.add(a, 1, m, 5000, &id) == KILN_ITEMS_CLIENT_ERR_BUSY);  // the in-flight move still occupies a place
    full.finish(e, KILN_ITEMS_CLIENT_MOVE_SENT, 1000, 5000);
    for (uint32_t i = 0; i < KILN_ITEMS_CLIENT_MAX_KEPT; ++i) {
        full.drop(KILN_ITEMS_CLIENT_MOVE_DROPPED);
        full.add(a, 1, m, 5000, &id);
    }
    CHECK(!full.find(a, first, &seen));  // fell out of the kept moves
}

int main() {
    abi();
    layouts();
    command_ids();
    rules();
    commands();
    queue();
    std::printf("client_items_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
