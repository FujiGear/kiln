import { expect, test } from 'bun:test';
import { readdirSync, readFileSync } from 'node:fs';
import { join } from 'node:path';
import { zstdDecompressSync } from 'node:zlib';
import items from '../src/editor/data/items.json';
import skills from '../src/editor/data/skills.json';
const equipmentSlots = new Set(['Armour_Head', 'Armour_UpperBody', 'Armour_Arms', 'Armour_LowerBody', 'Armour_Feet', 'Armour_Ring', 'Shield', 'HookShot', 'Glider', 'Backpack']);
// @ts-ignore: shared browser codec
import { readExactCharacter, writeExactCharacter, readItemRecord, writeItemRecord } from '../src/editor/shared/character-exact.mjs';
// @ts-ignore
import { readCharacter, buildCharacter } from '../src/editor/shared/character.mjs';
// @ts-ignore
import * as sv2c from '../src/editor/shared/sv2c-web.mjs';

const u32 = (n: number) => { const b = Buffer.alloc(4); b.writeUInt32LE(n); return b; };
const row = (slot: number, flags = 0) => Buffer.concat([Buffer.from([slot]), u32(0x12345678), Buffer.from([2, 0, flags]), ...(flags ? [Buffer.from([0]), u32(0), u32(99), u32(3), u32(4), Buffer.from('12345678', 'hex'), Buffer.from([5, 0]), Buffer.from('1234567800', 'hex')] : [])]);
// The record's tail, field by field as the game's character reader takes it: u16 + u16 actionbar page indices, u8
// selection, then (revision 6, Enshrouded Patch #2) an i64 keen::Time span (BuffContainer.hungerStartTime minus the
// save time), then u8 flag and four u32 material ids. Distinct bytes, so a field that moves or drops shows.
export function characterTail(version = 5, hunger = -123456789012n) {
  const time = Buffer.alloc(8); time.writeBigInt64LE(hunger);
  return Buffer.concat([Buffer.from([0x02, 0x01, 0x04, 0x03, 0x05]), ...(version >= 6 ? [time] : []), Buffer.from([1]), u32(0x11111111), u32(0x22222222), u32(0x33333333), u32(0x44444444)]);
}
// Independent wire bytes, including a buff with all six options (not the 0x78 in-memory stride).
export function characterBytes({ pages = 5, main = [row(0)], extraPages = 4, extra = [row(1)], buffs = false, version = 5, tail = Buffer.alloc(version >= 6 ? 30 : 22) } = {}) {
  const appearance = Buffer.alloc(version >= 5 ? 38 : 37);
  const buff = Buffer.concat([Buffer.alloc(20), Buffer.from([63, 0]), Buffer.alloc(1 + 4 + 4 + 1 + 8 + 52)]);
  return Buffer.concat([appearance, Buffer.alloc(20), u32(3), u32(7), u32(0), u32(buffs ? 1 : 0), ...(buffs ? [buff] : []), u32(0x30021), row(0), row(1, 63), Buffer.from([0, 0, 1, 0]), Buffer.from([pages, main.length, extraPages, extra.length]), ...main, ...extra, tail]);
}

test('exact field traversal, sparse equipment, references and every record option round-trip', () => {
  const bytes = characterBytes({ buffs: true });
  const c = readExactCharacter(bytes, 5);
  expect(c.equipment.length).toBe(16);
  expect(c.equipment[0].itemId).toBe(0x12345678);
  expect(c.equipment[5].durability).toBe(0);
  expect(c.equipment[1]).toBeNull();
  expect(c.references).toEqual([0, 1, null, null]);
  expect(c.mainPages).toBe(5); expect(c.backpackPages).toBe(4);
  expect(c.main).toHaveLength(1); expect(c.extra).toHaveLength(1);
  expect(writeExactCharacter(c)).toEqual(bytes);
});

test('pre-5 appearance layout is explicit, not guessed', () => {
  const bytes = characterBytes({ version: 4 });
  expect(writeExactCharacter(readExactCharacter(bytes, 4))).toEqual(bytes);
  expect(() => readExactCharacter(bytes, 5)).toThrow();
  expect(() => readExactCharacter(bytes, 6)).toThrow();
});

// Enshrouded Patch #2 (server 27054986, client 27054636/27063612) saves player_character revision 6 (kiln#173).
test('revision 6 reads, keeps the hunger time byte-exact through a write, and edits leave it in place', () => {
  const tail = characterTail(6);
  const bytes = characterBytes({ version: 6, buffs: true, tail });
  const c = readExactCharacter(bytes, 6);
  expect(c.version).toBe(6);
  expect(c.level).toBe(3); expect(c.xp).toBe(7);
  expect(c.equipment[0].itemId).toBe(0x12345678); expect(c.references).toEqual([0, 1, null, null]);
  expect(c.mainPages).toBe(5); expect(c.backpackPages).toBe(4);
  expect(c.main).toHaveLength(1); expect(c.extra).toHaveLength(1);
  expect(writeExactCharacter(c)).toEqual(bytes);
  // a changed inventory (what a storage return writes) keeps the whole revision-6 tail, hunger time included
  const edited = writeExactCharacter({ ...c, mainPages: 6, main: [...c.main, readItemRecord(row(40, 63)).record] });
  expect(edited.subarray(edited.length - 30)).toEqual(tail);
  expect(edited.readBigInt64LE(edited.length - 30 + 5)).toBe(-123456789012n);
  const back = readExactCharacter(edited, 6);
  expect(back.main.map((e: any) => e.slot)).toEqual([0, 40]);
  expect(writeExactCharacter(back)).toEqual(edited);
});

test('revision 6 and 5 layouts are told apart by the revision, never guessed; unknown revisions refuse', () => {
  const six = characterBytes({ version: 6, tail: characterTail(6) });
  const five = characterBytes({ version: 5, tail: characterTail(5) });
  expect(writeExactCharacter(readExactCharacter(five, 5))).toEqual(five);
  expect(() => readExactCharacter(six, 5)).toThrow();
  expect(() => readExactCharacter(five, 6)).toThrow();
  expect(() => readExactCharacter(six, 7)).toThrow();
  for (let n = 0; n < six.length; n++) expect(() => readExactCharacter(six.subarray(0, n), 6)).toThrow();
  // a revision-5 envelope cannot be written out as revision 6 (or back): the tail must match the record's revision
  const c5 = readExactCharacter(five, 5), c6 = readExactCharacter(six, 6);
  expect(() => writeExactCharacter({ ...c5, version: 6 })).toThrow();
  expect(() => writeExactCharacter({ ...c6, version: 5 })).toThrow();
  expect(() => writeExactCharacter({ ...c6, version: 7 })).toThrow();
});

test('all truncations and unknown record flags fail closed', () => {
  const bytes = characterBytes({ buffs: true });
  for (let n = 0; n < bytes.length; n++) expect(() => readExactCharacter(bytes.subarray(0, n))).toThrow();
  expect(() => readItemRecord(Buffer.concat([Buffer.alloc(7), Buffer.from([64])]))).toThrow();
  expect(() => readExactCharacter(Buffer.concat([bytes, Buffer.from([0])]))).toThrow();
});

test('engine page and combined-record limits apply on read and write', () => {
  expect(() => readExactCharacter(characterBytes({ pages: 17 }))).toThrow();
  const c = readExactCharacter(characterBytes());
  expect(() => writeExactCharacter({ ...c, backpackPages: 17 })).toThrow();
  expect(() => readExactCharacter(characterBytes({ main: Array.from({ length: 249 }, () => row(0)), extra: [] }))).toThrow();
  expect(() => writeExactCharacter({ ...c, main: Array(248).fill(c.main[0]) })).toThrow();
});

test('record bytes round-trip, explicit zero option differs from absence', () => {
  const bytes = row(7, 63);
  expect(writeItemRecord(readItemRecord(bytes).record)).toEqual(bytes);
  expect(() => writeItemRecord({ slot: 256, itemId: 1, count: 1 })).toThrow();
  expect(() => writeItemRecord({ slot: 0, itemId: 1, count: 1, appearance: '00' })).toThrow();
});

const fixtureRoot = process.env.KILN_CHARACTER_FIXTURES;
function files(root: string): string[] {
  return readdirSync(root, { withFileTypes: true }).flatMap((e) => e.isDirectory() ? files(join(root, e.name)) : /character\d+\.ksd(?:\.backup-\d+)?$/.test(e.name) ? [join(root, e.name)] : []);
}
for (const path of fixtureRoot ? files(fixtureRoot) : ['real character snapshots (KILN_CHARACTER_FIXTURES unset)']) {
  (fixtureRoot ? test : test.skip)(path.slice(fixtureRoot?.length ?? 0), async () => {
    await sv2c.init();
    const save = await sv2c.parse(readFileSync(path), (b: Uint8Array) => zstdDecompressSync(b), ['player_character']);
    const pc = save.blocks.find((b: any) => b.name === 'player_character');
    const c = readExactCharacter(pc.payload, pc.head.readUInt32LE(10));
    const old = readCharacter(pc.payload, (n: number) => Object.hasOwn(items, n), (n: number) => Object.hasOwn(skills.nodes, n), (n: number) => equipmentSlots.has((items as any)[n]?.slot)).character;
    expect(c.equipment.filter(Boolean)).toEqual(old.equipment);
    expect(c.main).toEqual(old.main); expect(c.extra).toEqual(old.extra);
    expect(writeExactCharacter(c)).toEqual(pc.payload);
    expect(buildCharacter(old)).toEqual(pc.payload);
  });
}

test('browser mock fixtures use the exact game field order too', async () => {
  const { editorMockHandlers } = await import('../src/api/mockEditor');
  const h = editorMockHandlers((_c, msg) => { throw new Error(msg); }, () => false);
  const files = await h.editor_list_saves({}) as { path: string }[];
  const bytes = await h.editor_read_file({ path: files[0].path });
  await sv2c.init();
  const save = await sv2c.parse(new Uint8Array(bytes as ArrayBuffer), () => { throw Error('compressed'); }, ['player_character']);
  const pc = save.blocks.find((b: any) => b.name === 'player_character');
  expect(writeExactCharacter(readExactCharacter(pc.payload, pc.head.readUInt32LE(10)))).toEqual(pc.payload);
});

test('pre-3 legacy reference mask bits are consumed and byte-preserved, not inventory records', () => {
  const bytes = characterBytes({ version: 2 });
  const maskOffset = 37 + 20 + 8 + 4 + 4;
  const mask = bytes.readUInt32LE(maskOffset) | (1 << 20) | (1 << 23);
  const modified = Buffer.from(bytes); modified.writeUInt32LE(mask, maskOffset);
  const afterRefs = maskOffset + 4 + row(0).length + row(1, 63).length + 4;
  const legacy = Buffer.concat([modified.subarray(0, afterRefs), Buffer.from([0x34, 0x12, 0xff, 0xff]), modified.subarray(afterRefs)]);
  const c = readExactCharacter(legacy, 2);
  expect(c._legacyReferences).toEqual([0x1234, null, null, 0xffff]);
  expect(c.main).toHaveLength(1);
  expect(writeExactCharacter(c)).toEqual(legacy);
});
