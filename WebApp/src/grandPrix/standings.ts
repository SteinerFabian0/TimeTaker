// The standings of a stage during the Grand Prix (GUI_SPEC §6.1c): after each
// race its places become points (the preset's points table), and the stage's
// drivers are ranked by their total. Ties on points are broken by the
// tournament's tie-break (template.ts TieBreak); the tiebreaker race itself is
// not built yet, so until then it orders like "more wins, then best lap".
//
// Drivers are numbered by their seat in the stage (0-based), as on the race page.

import type { Standing } from '../race/types.ts';
import type { Stage, StageKind } from '../tournaments/plan.ts';
import type { TieBreak } from '../tournaments/template.ts';

/** One driver's result in one finished race. */
export interface RaceResultRow {
  readonly driver: number;
  readonly lane: number;
  /** 1-based finishing place. */
  readonly place: number;
  readonly points: number;
  readonly bestLapMs: number | null;
  /** The car's status at the end (finished, crashed …). */
  readonly status: string;
}

/**
 * A finished race as points: each car's place from the race engine's
 * standings, points from the table (places beyond it, or beyond the field,
 * give none; a disqualified car gets none).
 */
export function raceResultRows(standings: readonly Standing[], driverOfLane: ReadonlyMap<number, number>,
  points: readonly number[]): RaceResultRow[] {
  const field = standings.length;
  return standings.flatMap(st => {
    const driver = driverOfLane.get(st.lane);
    if (driver === undefined) return [];
    const p = st.position;
    const pts = st.status === 'disqualified' || p > field ? 0 : points[p - 1] ?? 0;
    return [{ driver, lane: st.lane, place: p, points: pts, bestLapMs: st.bestLapMs, status: st.status }];
  });
}

export interface StandingRow {
  readonly driver: number;
  /** 1-based; tied drivers share it. */
  readonly rank: number;
  /** The row's slot on screen (0-based, unique). */
  readonly slot: number;
  readonly points: number;
  /** Points from the last race counted; null when the driver was not in it. */
  readonly gained: number | null;
  /** Place in the last race counted. */
  readonly lastPlace: number | null;
  readonly wins: number;
  readonly bestLapMs: number | null;
  readonly races: number;
  /** The slot before the last race (seed order before the first). */
  readonly prevSlot: number;
  /** The rank before the last race; null before the first. */
  readonly prevRank: number | null;
}

interface Tally { driver: number; points: number; wins: number; best: number | null; races: number }

function tally(drivers: number, races: readonly (readonly RaceResultRow[])[]): Tally[] {
  const t: Tally[] = Array.from({ length: drivers }, (_, driver) => ({ driver, points: 0, wins: 0, best: null, races: 0 }));
  for (const race of races) for (const r of race) {
    const x = t[r.driver];
    if (!x) continue;
    x.points += r.points;
    x.races++;
    if (r.place === 1 && r.status !== 'disqualified') x.wins++;
    if (r.bestLapMs !== null && (x.best === null || r.bestLapMs < x.best)) x.best = r.bestLapMs;
  }
  return t;
}

const lapKey = (ms: number | null) => ms ?? Number.POSITIVE_INFINITY;

/** Compares two tallies by points, then the tie-break; 0 = tied (a shared place). */
function compare(a: Tally, b: Tally, tie: TieBreak): number {
  if (a.points !== b.points) return b.points - a.points;
  if (tie !== 'bestLap' && a.wins !== b.wins) return b.wins - a.wins;
  if (tie !== 'wins' && lapKey(a.best) !== lapKey(b.best)) return lapKey(a.best) - lapKey(b.best);
  return 0;
}

/** Slots (unique, ties in seat order) and ranks (shared on a tie) of the tallies. */
function order(t: readonly Tally[], tie: TieBreak): { slot: Map<number, number>; rank: Map<number, number> } {
  const sorted = [...t].sort((a, b) => compare(a, b, tie) || a.driver - b.driver);
  const slot = new Map<number, number>(), rank = new Map<number, number>();
  sorted.forEach((x, i) => {
    slot.set(x.driver, i);
    rank.set(x.driver, i > 0 && compare(sorted[i - 1], x, tie) === 0 ? rank.get(sorted[i - 1].driver)! : i + 1);
  });
  return { slot, rank };
}

/**
 * The standings of a stage with `drivers` drivers after `races` (finished
 * races in order), sorted best first. The last race gives each row what it
 * gained and where it stood before it, so the screen can show the move.
 */
export function stageStandings(drivers: number, races: readonly (readonly RaceResultRow[])[], tie: TieBreak): StandingRow[] {
  const now = tally(drivers, races);
  const before = tally(drivers, races.slice(0, -1));
  const cur = order(now, tie);
  const prev = order(before, tie);
  const last = races.at(-1) ?? [];
  return now.map(x => {
    const r = last.find(q => q.driver === x.driver);
    return {
      driver: x.driver, rank: cur.rank.get(x.driver)!, slot: cur.slot.get(x.driver)!,
      points: x.points, gained: r ? r.points : null, lastPlace: r ? r.place : null,
      wins: x.wins, bestLapMs: x.best, races: x.races,
      prevSlot: races.length > 1 ? prev.slot.get(x.driver)! : x.driver,
      prevRank: races.length > 1 ? prev.rank.get(x.driver)! : null,
    };
  }).sort((a, b) => a.slot - b.slot);
}

/** Where a place of a stage leads: the kind of the next stage, or null (out; or the event result for a final). */
export type Destination = { readonly kind: StageKind; readonly stage: string } | null;

/** Each place 1 … n of `stageId`: the stage it is seated in next, from the plan's seats. */
export function destinations(stages: readonly Stage[], stageId: string, n: number): Destination[] {
  return Array.from({ length: n }, (_, i) => {
    const to = stages.find(s => s.seats.some(z => z.kind === 'rank' && z.stage === stageId && z.rank === i + 1));
    return to ? { kind: to.kind, stage: to.id } : null;
  });
}

/**
 * The zones of a stage's standings: runs of places that go to the same kind
 * of stage (the Grand Final, the second chance, out). Empty when no place
 * leads anywhere (a final): then no lines are drawn.
 */
export function zones(dest: readonly Destination[]): { readonly from: number; readonly to: number; readonly kind: StageKind | 'out' }[] {
  if (!dest.some(Boolean)) return [];
  const out: { from: number; to: number; kind: StageKind | 'out' }[] = [];
  dest.forEach((d, i) => {
    const kind = d ? d.kind : 'out';
    const z = out.at(-1);
    if (z && z.kind === kind) z.to = i + 1;
    else out.push({ from: i + 1, to: i + 1, kind });
  });
  return out;
}
