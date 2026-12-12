import { test } from 'node:test';
import assert from 'node:assert/strict';
import { destinations, raceResultRows, stageStandings, zones, type RaceResultRow } from '../src/grandPrix/standings.ts';
import { planTournament } from '../src/tournaments/plan.ts';
import { BUILTIN_TEMPLATES, BUILTIN_TEMPLATE_IDS } from '../src/tournaments/template.ts';
import type { Standing } from '../src/race/types.ts';

const linear = [6, 5, 4, 3, 2, 1];
const st = (lane: number, position: number, status = 'finished', bestLapMs: number | null = 20_000): Standing =>
  ({ position, lane, driver: `L${lane}`, status, laps: 5, totalMs: null, gap: null, interval: null, bestLapMs, lastLapMs: null } as Standing);

/** A race: drivers in finishing order (driver = lane - 1 here). */
const race = (...order: number[]): RaceResultRow[] =>
  order.map((driver, i) => ({ driver, lane: driver + 1, place: i + 1, points: linear[i], bestLapMs: 20_000 + driver, status: 'finished' }));

test('places become points; a disqualified car or one beyond the table gets none', () => {
  const lanes = new Map([[1, 0], [2, 1], [3, 2]]);
  const rows = raceResultRows([st(2, 1), st(1, 2), st(3, 3, 'disqualified')], lanes, linear);
  assert.deepEqual(rows.map(r => [r.driver, r.place, r.points]), [[1, 1, 6], [0, 2, 5], [2, 3, 0]]);
  assert.deepEqual(raceResultRows([st(1, 1)], new Map([[1, 0]]), [9]).map(r => r.points), [9]);
});

test('standings add the points up and show the last race and the move', () => {
  const s = stageStandings(3, [race(0, 1, 2), race(2, 1, 0)], 'winsThenBestLap');
  // 0: 6+4 = 10, 1: 5+5 = 10, 2: 4+6 = 10 → all on 10; wins: 0 and 2 have one, best lap: 0 is faster.
  assert.deepEqual(s.map(r => [r.driver, r.points, r.rank, r.gained]), [[0, 10, 1, 4], [2, 10, 2, 6], [1, 10, 3, 5]]);
  assert.deepEqual(s.map(r => r.prevRank), [1, 3, 2]);
  assert.deepEqual(s.map(r => r.prevSlot), [0, 2, 1]);
});

test('after the first race the move starts from the seat order', () => {
  const s = stageStandings(3, [race(2, 0, 1)], 'winsThenBestLap');
  assert.deepEqual(s.map(r => [r.driver, r.slot, r.prevSlot, r.prevRank]), [[2, 0, 2, null], [0, 1, 0, null], [1, 2, 1, null]]);
});

test('"more wins only" leaves a tie a shared place', () => {
  const s = stageStandings(2, [race(0, 1), race(1, 0)], 'wins');
  assert.deepEqual(s.map(r => r.rank), [1, 1]);
  const b = stageStandings(2, [race(0, 1), race(1, 0)], 'bestLap');
  assert.deepEqual(b.map(r => [r.driver, r.rank]), [[0, 1], [1, 2]]);
});

test('zones: where each place of a group goes, and none for a final', () => {
  const grf = BUILTIN_TEMPLATES.find(t => t.id === BUILTIN_TEMPLATE_IDS.groupsRepechageFinal)!;
  const plan = planTournament(grf, 12, 6, { smallFinal: true });
  const g = destinations(plan.stages, 'G1', 6);
  assert.deepEqual(g.map(d => d?.kind ?? null), ['final', 'final', 'repechage', 'repechage', 'repechage', 'repechage']);
  assert.deepEqual(zones(g).map(z => `${z.from}-${z.to}:${z.kind}`), ['1-2:final', '3-6:repechage']);
  assert.deepEqual(zones(destinations(plan.stages, 'F', 6)), []);
  const r = destinations(plan.stages, 'R1', 4);
  assert.deepEqual(zones(r).map(z => `${z.from}-${z.to}:${z.kind}`), ['1-1:final', '2-4:smallFinal']);
});
