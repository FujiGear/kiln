// A data pack can raise balance.levelCap: both character views must use the applied registry result, not vanilla 50.
import { describe, expect, test } from 'bun:test';
import React from 'react';
import { QueryClient, QueryClientProvider } from '@tanstack/react-query';
import { renderToStaticMarkup } from 'react-dom/server';
import { qk } from '../src/api/hooks';
import Equipment from '../src/editor/kiln/Equipment.jsx';
import Character from '../src/editor/src/Character.jsx';
import { characterLevelCap } from '../src/editor/kiln/character-level.js';

const gameId = 'level-cap-client';
const report = (cap) => JSON.stringify({ format: 1, fields: [{
  registry: 'balance', id: 'game:balance', field: 'levelCap', applies: 'restart',
  base: { origin: 'archive', value: 50 }, result: cap, winner: 'level-pack',
  writers: [{ kind: 'oldPack', mod: 'level-pack', stage: 'boot', value: cap }],
}] });
const model = { level: 49, xp: 0, equipMask: 0, equipment: [], extra: [], skills: [] };
const find = (node, match) => {
  if (!React.isValidElement(node)) return null;
  if (match(node)) return node;
  for (const child of React.Children.toArray(node.props.children)) {
    const found = find(child, match);
    if (found) return found;
  }
  return null;
};

// Render the view and its level stepper under real hooks, retaining the input handler without mounting unrelated art.
function levelControl(View, snapshot, id = gameId) {
  const client = new QueryClient({ defaultOptions: { queries: { retry: false } } });
  client.setQueryData(qk.games, [{ id, kind: 'client' }]);
  client.setQueryData(qk.settings, { defaultGameId: id });
  client.setQueryData(['editor-level-cap', 'another-client'], report(700));
  client.setQueryData(['editor-level-cap', id], snapshot);
  let stepper, input, changed;
  function Probe() {
    const tree = View({ model, setModel: (next) => { changed = next; } });
    stepper = find(tree, (node) => node.type.name === 'Stepper' && node.props.min === 1);
    input = find(stepper.type(stepper.props), (node) => node.type === 'input');
    return null;
  }
  renderToStaticMarkup(<QueryClientProvider client={client}><Probe /></QueryClientProvider>);
  client.clear();
  return {
    max: stepper.props.max,
    enter: (value) => { input.props.onChange({ target: { value: String(value) } }); return changed.level; },
  };
}

test('the composed cap wins over a pack’s earlier value, even beyond the display page’s row limit', () => {
  const snapshot = JSON.parse(report(90));
  snapshot.fields[0].writers[0].value = 150;
  snapshot.fields.unshift(...Array.from({ length: 501 }, () => ({ registry: 'items', field: 'levelCap', result: 200 })));
  expect(characterLevelCap(JSON.stringify(snapshot))).toBe(90);
});

test('missing, malformed, non-numeric and unrelated cap data falls back to 50', () => {
  for (const snapshot of [undefined, null, '', 'not json', '{}', '{"format":1,"fields":{}}',
    report(null), report('150'), report(0), report(-1), report(1.5), report(Number.MAX_SAFE_INTEGER + 1)]) {
    expect(characterLevelCap(snapshot)).toBe(50);
  }
  const snapshot = JSON.parse(report(150));
  for (const change of [{ registry: 'items' }, { id: 'mod:other' }, { field: 'skillPointsPerLevel' }, { raw: true }]) {
    expect(characterLevelCap(JSON.stringify({ ...snapshot, fields: [{ ...snapshot.fields[0], ...change }] }))).toBe(50);
  }
  expect(characterLevelCap(JSON.stringify({ ...snapshot, format: 2 }))).toBe(50);
});

for (const [name, View] of [['Equipment', Equipment], ['Character', Character]]) {
  describe(name, () => {
    test('a pack with cap 150 allows level 150 in the character stepper', () => {
      const control = levelControl(View, report(150));
      expect(control.max).toBe(150);
      expect(control.enter(150)).toBe(150);
      expect(control.enter(151)).toBe(150);
    });

    test('no pack gives the vanilla level cap of 50, not another install’s cap', () => {
      const control = levelControl(View, null);
      expect(control.max).toBe(50);
      expect(control.enter(150)).toBe(50);
    });

    test('a lower active cap is respected too', () => {
      const control = levelControl(View, report(30));
      expect(control.max).toBe(30);
      expect(control.enter(31)).toBe(30);
    });
  });
}
