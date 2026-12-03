/*
 * DeviceSession against the simulated control module: the app-side contract
 * of SYSTEM_ARCHITECTURE §7.4 and §9.5, end to end through real frames, on
 * virtual time.
 *
 *   - connect: HELLO, then the history replays from EVT_BOOT;
 *   - requests resolve, error statuses reject with their names;
 *   - events arrive in evSeq order, exactly once, even when frames are lost;
 *   - a reconnect (or a transport switch) continues where it stopped;
 *   - a device reboot shows as a new bootId, also under a BLE link that
 *     stays up (ERR_NO_SESSION → HELLO again);
 *   - binding: UNBOUND waits, binds live, gets kicked after 60 s;
 *   - one real-timer test keeps the realScheduler path honest.
 */

import assert from 'node:assert/strict';
import { describe, test } from 'node:test';

import { DeviceError, DeviceSession } from '../src/device/deviceSession.ts';
import { FrameDecoder } from '../src/protocol/codec.ts';
import { decodePacket, encodePacket } from '../src/protocol/packet.ts';
import { encodeStruct } from '../src/protocol/wire.ts';
import { SimDevice } from '../src/device/simDevice.ts';
import {
  BindChange, BindState, BoardType, ClientKind, HELLO_RSP, HeaderFlag, PING_RSP, PROTO, RESUME_RSP, LANE_POWER_REQ, LANE_POWER_RSP, LANE_STATUS_REQ, LANE_STATUS_RSP, LaneState,
  MESSAGE_BY_ID, MsgId, NODE_LIST_REQ, NODE_LIST_RSP, PressKind, REBOOT_REQ, REBOOT_RSP, RebootTarget, Status,
} from '../src/protocol/generated.ts';
import type { NodeListRsp } from '../src/protocol/generated.ts';
import { named, recorder, rig } from './helpers.ts';
import type { Recorder } from './helpers.ts';

const seqs = (r: Recorder): number[] => r.events.map((e) => e.evSeq);
const isExactly = (r: Recorder, n: number): boolean => seqs(r).join() === Array.from({ length: n }, (_, i) => i).join();

describe('connect', () => {
  test('HELLO answers, the history replays from EVT_BOOT', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      const rec = recorder();
      const s = t.session(dev, rec);
      const hello = await s.connect();
      assert.equal(hello.bootId, dev.bootId);
      assert.equal(hello.bindState, BindState.TRUSTED);
      assert.equal(s.boardType, BoardType.CONTROL);
      assert.equal(s.state, 'open');
      assert.deepEqual(rec.boots, [dev.bootId]);
      await t.until(() => rec.events.length >= 1);
      assert.equal(rec.events[0]?.name, 'EVT_BOOT');
      assert.equal(rec.events[0]?.evSeq, 0);
    });
  });

  test('the clock estimate follows the device', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      const s = t.session(dev);
      await s.connect();
      await t.sleep(3000);
      const est = s.sysUsNow();
      assert.ok(est !== null);
      assert.ok(Math.abs(Number(est - dev.sysUs())) < 2000);
      assert.ok((s.rttMs() ?? 99) < 10);
    });
  });
});

describe('requests', () => {
  test('NODE_LIST and LANE_POWER resolve with decoded bodies', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      const rec = recorder();
      const s = t.session(dev, rec);
      await s.connect();
      const before = await s.request<NodeListRsp>(NODE_LIST_REQ, {}, MsgId.NODE_LIST, NODE_LIST_RSP);
      assert.equal(before.nodes.length, 2);                                     // CTRL + BLE
      await s.request(LANE_POWER_REQ, { on: 1 }, MsgId.LANE_POWER, LANE_POWER_RSP);
      await t.until(() => named(rec, 'EVT_LANE_STATE').filter((e) => e.value?.['state'] === LaneState.CONFIGURED).length === 6);
      const after = await s.request<NodeListRsp>(NODE_LIST_REQ, {}, MsgId.NODE_LIST, NODE_LIST_RSP);
      assert.equal(after.nodes.length, 8);
    });
  });

  test('an error status rejects with DeviceError and its name', async () => {
    const t = rig();
    await t.run(async () => {
      const s = t.session(t.sim());
      await s.connect();
      await assert.rejects(
        s.request(LANE_STATUS_REQ, { lane: 9 }, MsgId.LANE_STATUS, LANE_STATUS_RSP),
        (err: unknown) => err instanceof DeviceError && err.status === Status.ERR_INVALID_ARG && /ERR_INVALID_ARG/.test(err.message),
      );
    });
  });

  test('requestRaw: unknown ids and wrong lengths get their status', async () => {
    const t = rig();
    await t.run(async () => {
      const s = t.session(t.sim());
      await s.connect();
      assert.equal((await s.requestRaw(0x0f, new Uint8Array(0))).status, Status.ERR_UNSUPPORTED);
      assert.equal((await s.requestRaw(MsgId.PING, new Uint8Array(3))).status, Status.ERR_BAD_LENGTH);
      assert.equal((await s.requestRaw(MsgId.STATUS, new Uint8Array(0))).status, Status.OK);
    });
  });

  test('requestMsg drives any request by descriptor', async () => {
    const t = rig();
    await t.run(async () => {
      const s = t.session(t.sim());
      await s.connect();
      const msg = MESSAGE_BY_ID.get(MsgId.LANE_POWER);
      assert.ok(msg);
      assert.equal((await s.requestMsg(msg, { on: 0 }))['status'], Status.OK);
    });
  });
});

describe('events', () => {
  test('arrive in order, exactly once', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      const rec = recorder();
      await t.session(dev, rec).connect();
      for (let i = 0; i < 20; i++) dev.pressButton(1 + (i % 3), PressKind.SHORT);
      await t.until(() => rec.events.length === 21);
      assert.ok(isExactly(rec, 21));
    });
  });

  test('lost frames are noticed and RESUMEd: still exactly once, in order', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      const rec = recorder();
      await t.session(dev, rec).connect();
      await t.until(() => rec.events.length === 1);
      dev.dropNextEvents(3);
      for (let i = 0; i < 10; i++) dev.pressButton(2, PressKind.SHORT);
      await t.until(() => rec.events.length === 11);
      assert.ok(isExactly(rec, 11), seqs(rec).join());
      assert.deepEqual(rec.gaps, []);
    });
  });

  test('events overwritten on the device are reported as a gap, the rest delivered', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim({ logCapacity: 8 });
      const rec = recorder();
      const s = t.session(dev, rec);
      await s.connect();
      await t.until(() => rec.events.length === 1);
      await s.close();
      for (let i = 0; i < 20; i++) dev.pressButton(1, PressKind.SHORT);   // 21 events in a log of 8
      const rec2 = recorder();
      await t.session(dev, rec2, { resume: s.resumePoint }).connect();
      await t.until(() => rec2.events.length === 8);
      assert.deepEqual(rec2.gaps, [[1, 13]]);
      assert.deepEqual(seqs(rec2), [13, 14, 15, 16, 17, 18, 19, 20]);
    });
  });
});

describe('reconnect', () => {
  test('USB → BLE with the resume point: no repeats, nothing lost (transport switch)', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      const rec = recorder();
      const s1 = t.session(dev, rec, { clientKind: ClientKind.WEBAPP });   // USB HELLO binds this browser
      await s1.connect();
      dev.pressButton(1, PressKind.SHORT);
      await t.until(() => named(rec, 'EVT_BUTTON').length === 1);
      dev.unplugUsb();
      await t.until(() => s1.state === 'closed');

      dev.pressButton(2, PressKind.SHORT);                                  // while nobody listens
      dev.pressButton(3, PressKind.SHORT);
      const s2 = t.session(dev, rec, { kind: 'ble', clientKind: ClientKind.WEBAPP, resume: s1.resumePoint });
      const hello = await s2.connect();
      assert.equal(hello.bindState, BindState.BOUND);
      dev.pressButton(1, PressKind.LONG);
      await t.until(() => named(rec, 'EVT_BUTTON').length === 4);
      const n = rec.events.length;
      assert.ok(isExactly(rec, n), seqs(rec).join());
      assert.deepEqual(rec.boots, [dev.bootId]);
    });
  });

  test('a device reboot closes USB and shows a new bootId on reconnect', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      const rec = recorder();
      const s1 = t.session(dev, rec);
      await s1.connect();
      const firstBoot = dev.bootId;
      await s1.request(REBOOT_REQ, { target: RebootTarget.APP }, MsgId.REBOOT, REBOOT_RSP);
      await t.until(() => s1.state === 'closed');
      await assert.rejects(t.session(dev, rec, { resume: s1.resumePoint }).connect(), /re-enumerating/);
      await t.sleep(500);
      const s2 = t.session(dev, rec, { resume: s1.resumePoint });
      await s2.connect();
      assert.notEqual(dev.bootId, firstBoot);
      assert.deepEqual(rec.boots, [firstBoot, dev.bootId]);
      await t.until(() => rec.events.some((e) => e.bootId === dev.bootId && e.name === 'EVT_BOOT'));
    });
  });

  test('a reboot under a BLE link: ERR_NO_SESSION, HELLO again, the new boot replays', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      const rec = recorder();
      const s = t.session(dev, rec, { kind: 'ble', clientKind: ClientKind.WEBAPP });
      await t.session(dev, {}, { clientKind: ClientKind.WEBAPP }).connect();   // binds over USB first
      await s.connect();
      const first = dev.bootId;
      await s.request(REBOOT_REQ, { target: RebootTarget.APP }, MsgId.REBOOT, REBOOT_RSP);
      await t.until(() => dev.bootId !== first);
      assert.equal(s.state, 'open');                                     // the BLE link stayed up
      await t.until(() => rec.boots.length === 2, 5000, 'second boot');
      await t.until(() => rec.events.some((e) => e.bootId === dev.bootId && e.name === 'EVT_BOOT'));
      dev.pressButton(1, PressKind.SHORT);
      await t.until(() => rec.events.some((e) => e.bootId === dev.bootId && e.name === 'EVT_BUTTON'));
    });
  });
});

describe('binding over BLE', () => {
  test('unknown client waits UNBOUND; the BLE button binds it live; events flow', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      const rec = recorder();
      const s = t.session(dev, rec, { kind: 'ble', clientKind: ClientKind.WEBAPP });
      const connecting = s.connect();
      await t.until(() => s.state === 'unbound');
      await assert.rejects(s.request(NODE_LIST_REQ, {}, MsgId.NODE_LIST, NODE_LIST_RSP),
        (e: unknown) => e instanceof DeviceError && e.status === Status.ERR_NOT_BOUND);
      await t.sleep(5000);
      dev.pressBleButton(PressKind.LONG);
      const hello = await connecting;
      assert.equal(hello.bindState, BindState.BOUND);
      assert.equal(s.state, 'open');
      await t.until(() => named(rec, 'EVT_BIND_CHANGED').some((e) => e.value?.['change'] === BindChange.ADDED));
      assert.ok(isExactly(rec, rec.events.length));
    });
  });

  test('BIND_ALLOW over USB opens the window for a waiting BLE client', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      const usb = t.session(dev);
      await usb.connect();
      const ble = t.session(dev, {}, { kind: 'ble', clientId: new Uint8Array(16).fill(9), clientKind: ClientKind.WEBAPP });
      const connecting = ble.connect();
      await t.until(() => ble.state === 'unbound');
      await usb.requestMsg(MESSAGE_BY_ID.get(MsgId.BIND_ALLOW)!, { windowS: 30 });
      assert.equal((await connecting).bindState, BindState.BOUND);
      assert.equal(dev.bindList.length, 1);
    });
  });

  test('not bound within 60 s: kicked, connect rejects, REJECTED is logged', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      const s = t.session(dev, {}, { kind: 'ble', clientKind: ClientKind.WEBAPP });
      const started = t.clock.now();
      await assert.rejects(s.connect(), /binding|closed/);
      assert.ok(t.clock.now() - started >= 60000);
      assert.ok(dev.eventLog().some((e) => e.name === 'EVT_BIND_CHANGED' && e.value['change'] === BindChange.REJECTED));
    });
  });

  test('binds cleared while connected (button 10 s): back to waiting, then bound again, nothing repeats', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      const rec = recorder();
      await t.session(dev, {}, { clientKind: ClientKind.WEBAPP }).connect();   // bind via USB
      const s = t.session(dev, rec, { kind: 'ble', clientKind: ClientKind.WEBAPP });
      await s.connect();
      dev.pressBleButton(PressKind.VERY_LONG);
      await t.sleep(1500);                                                       // PINGs still work...
      await assert.rejects(s.request(NODE_LIST_REQ, {}, MsgId.NODE_LIST, NODE_LIST_RSP));   // ...the rest does not
      await t.until(() => s.state === 'unbound');
      dev.pressButton(1, PressKind.SHORT);
      dev.pressBleButton(PressKind.LONG);
      await t.until(() => s.state === 'open');
      await t.until(() => named(rec, 'EVT_BUTTON').length === 3);                // VERY_LONG, BTN1, LONG
      assert.ok(isExactly(rec, rec.events.length), seqs(rec).join());
    });
  });
});

describe('binding rules shared with the firmware', () => {
  test('a BLE bind closes the window at once (live and at HELLO)', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      const changes = (): number[] => dev.eventLog().filter((e) => e.name === 'EVT_BIND_CHANGED').map((e) => e.value['change'] as number);
      // live: connect first, button second
      const a = t.session(dev, {}, { kind: 'ble', clientId: new Uint8Array(16).fill(9), clientKind: ClientKind.WEBAPP });
      const connecting = a.connect();
      await t.until(() => a.state === 'unbound');
      dev.pressBleButton(PressKind.LONG);
      assert.equal((await connecting).bindState, BindState.BOUND);
      assert.equal(dev.pairingWindowOpen, false);
      assert.deepEqual(changes(), [BindChange.WINDOW_OPENED, BindChange.ADDED, BindChange.WINDOW_CLOSED]);
      await a.close();
      // at HELLO: button first, connect second
      dev.pressBleButton(PressKind.LONG);
      assert.equal(dev.pairingWindowOpen, true);
      const b = t.session(dev, {}, { kind: 'ble', clientId: new Uint8Array(16).fill(10), clientKind: ClientKind.WEBAPP });
      assert.equal((await b.connect()).bindState, BindState.BOUND);
      assert.equal(dev.pairingWindowOpen, false);
      assert.deepEqual(changes().slice(3), [BindChange.WINDOW_OPENED, BindChange.ADDED, BindChange.WINDOW_CLOSED]);
    });
  });

  test('the zero clientId is never bound, even with the window open', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      dev.pressBleButton(PressKind.LONG);
      const s = t.session(dev, {}, { kind: 'ble', clientId: new Uint8Array(16), clientKind: ClientKind.WEBAPP });
      const connecting = s.connect();
      await t.until(() => s.state === 'unbound');
      assert.equal(dev.bindList.length, 0);
      connecting.catch(() => undefined);
    });
  });

  test('BIND_ALLOW is clamped to 600 s', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      const usb = t.session(dev);
      await usb.connect();
      await usb.requestMsg(MESSAGE_BY_ID.get(MsgId.BIND_ALLOW)!, { windowS: 5000 });
      const list = await usb.requestMsg(MESSAGE_BY_ID.get(MsgId.BIND_LIST)!, { start: 0 });
      assert.equal((list as { windowS: number }).windowS, 600);
    });
  });

  test('an LRU-evicted client loses its open BLE session', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      dev.pressBleButton(PressKind.LONG);
      const ble = t.session(dev, {}, { kind: 'ble', clientId: new Uint8Array(16).fill(9), clientKind: ClientKind.WEBAPP });
      assert.equal((await ble.connect()).bindState, BindState.BOUND);
      for (let i = 1; i <= 8; i++) {                                  // the 8th web app evicts the oldest: the BLE client
        const o = t.session(dev, {}, { clientKind: ClientKind.WEBAPP, clientId: new Uint8Array(16).fill(0x10 + i), clientName: `c${i}` });
        await o.connect();
        await o.close();
      }
      assert.equal(dev.bindList.length, 8);
      await assert.rejects(ble.request(NODE_LIST_REQ, {}, MsgId.NODE_LIST, NODE_LIST_RSP));
    });
  });
});

describe('stale link', () => {
  test('silence for 3 s is reported, and the next byte clears it', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      const stale: boolean[] = [];
      const transport = dev.transport('usb');
      let mute = false;
      const muted = {
        kind: transport.kind, label: transport.label,
        open: (h: Parameters<typeof transport.open>[0]) => transport.open({ onBytes: (b) => { if (!mute) h.onBytes(b); }, onClose: h.onClose }),
        write: (b: Uint8Array) => transport.write(b),
        close: () => transport.close(),
      };
      const s = new DeviceSession(muted, { clientId: new Uint8Array(16).fill(1), clientName: 't', scheduler: t.clock, requestTimeoutMs: 300 },
        { onStale: (x) => stale.push(x) });
      t.sessions.push(s);
      await s.connect();
      mute = true;
      await t.sleep(4500);
      assert.deepEqual(stale, [true]);
      mute = false;
      await t.sleep(1500);
      assert.deepEqual(stale, [true, false]);
    });
  });

  test('a throttled heartbeat (hidden tab: timers once a minute) is not taken for a dead link', async () => {
    const t = rig();
    await t.run(async () => {
      const dev = t.sim();
      const stale: boolean[] = [];
      // The browser runs the 1 s PING interval once a minute; the device answers every PING.
      const throttled = { ...t.clock, now: () => t.clock.now(),
        setTimeout: t.clock.setTimeout.bind(t.clock), clearTimeout: t.clock.clearTimeout.bind(t.clock),
        setInterval: (fn: () => void) => t.clock.setInterval(fn, 60_000), clearInterval: t.clock.clearInterval.bind(t.clock) };
      const s = new DeviceSession(dev.transport('usb'), { clientId: new Uint8Array(16).fill(2), clientName: 't', scheduler: throttled },
        { onStale: (x) => stale.push(x) });
      t.sessions.push(s);
      await s.connect();
      await t.sleep(5 * 60_000);
      assert.deepEqual(stale, []);
    });
  });
});

describe('real timers', () => {
  test('the session works on the real scheduler too', async () => {
    const dev = new SimDevice({ seed: 1 });
    const s = new DeviceSession(dev.transport(), { clientId: new Uint8Array(16).fill(3), clientName: 'rt', pingIntervalMs: 50 });
    try {
      const hello = await s.connect();
      assert.equal(hello.bootId, dev.bootId);
      await new Promise((r) => setTimeout(r, 120));
      assert.ok(s.rttMs() !== null);
    } finally {
      await s.close();
      dev.dispose();
    }
  });
});

describe('request matching and transport failures', () => {
  // A scripted link: answers HELLO/PING itself, lets the test decide about everything else.
  const fakeLink = (onRequest: (tag: number, msgId: number, reply: (payload: Uint8Array) => void) => void, failOpen = false,
                    throwOnWrite = false) => {
    let h: import('../src/transport/transport.ts').TransportHandlers | null = null;
    const log = { closed: 0, tags: [] as number[], inject: (_b: Uint8Array): void => undefined };
    const t: import('../src/transport/transport.ts').Transport = {
      kind: 'usb', label: 'fake',
      open: async (handlers) => { h = handlers; log.inject = (b) => handlers.onBytes(b); if (failOpen) throw new Error('no streams'); },
      write: (bytes) => {
        if (throwOnWrite) throw new Error('sync boom');
        const dec = new FrameDecoder(PROTO.headerBytes + PROTO.maxPayload);
        dec.feed(bytes, (raw) => {
          const p = decodePacket(raw);
          log.tags.push(p.header.tag);
          const reply = (payload: Uint8Array): void => {
            h!.onBytes(encodePacket({ msgId: p.header.msgId, flags: HeaderFlag.RESPONSE, tag: p.header.tag }, payload));
          };
          if (p.header.msgId === MsgId.HELLO) {
            reply(encodeStruct(HELLO_RSP, {
              status: 0, protoMajor: PROTO.major, protoMinor: PROTO.minor, transport: 0, bindState: BindState.TRUSTED, bootId: 1,
              sysUs: 0n, logOldestSeq: 0, logNextSeq: 0, otherSessions: 0, boardType: 0, reserved: new Uint8Array(2),
            }));
          } else if (p.header.msgId === MsgId.PING) {
            reply(encodeStruct(PING_RSP, { status: 0, hostMs: 0, sysUs: 5n }));
          } else if (p.header.msgId === MsgId.RESUME) {
            reply(encodeStruct(RESUME_RSP, { status: 0, logOldestSeq: 0, logNextSeq: 0 }));
          } else onRequest(p.header.tag, p.header.msgId, reply);
        });
        return Promise.resolve();
      },
      close: async () => { log.closed++; },
    };
    return { t, log };
  };
  const opts = (r: ReturnType<typeof rig>) => ({ clientId: new Uint8Array(16).fill(1), clientName: 't', requestTimeoutMs: 100, pingIntervalMs: 100000, scheduler: r.clock });

  test('a late answer after a timeout is ignored and its tag is not reused for the next request', async () => {
    const r = rig();
    await r.run(async () => {
      let first: (() => void) | null = null;
      let calls = 0;
      const { t, log } = fakeLink((_tag, _id, reply) => {
        calls++;
        if (calls === 1) first = () => reply(Uint8Array.of(Status.ERR_BUSY & 0xff, (Status.ERR_BUSY >> 8) & 0xff));
        else reply(encodeStruct(NODE_LIST_RSP, { status: 0, nodes: [] }));
      });
      const s = new DeviceSession(t, opts(r));
      await s.connect();
      const a = s.request(NODE_LIST_REQ, {}, MsgId.NODE_LIST, NODE_LIST_RSP);
      await assert.rejects(a, /no response/);
      const lateTag = log.tags.at(-1)!;
      const b = s.request<NodeListRsp>(NODE_LIST_REQ, {}, MsgId.NODE_LIST, NODE_LIST_RSP);
      assert.notEqual(log.tags.at(-1), lateTag, 'tag of a timed-out request reused');
      first!();                                          // the late answer arrives while b waits
      assert.equal((await b).nodes.length, 0);
      assert.equal(calls, 2);
    });
  });

  test('tags wrap past 0xFFFF and skip tags still waiting', async () => {
    const r = rig();
    await r.run(async () => {
      let hold = true;
      const held: number[] = [];
      const { t, log } = fakeLink((tag, id, reply) => {
        if (id === MsgId.NODE_LIST && hold) { held.push(tag); return; }
        reply(encodeStruct(NODE_LIST_RSP, { status: 0, nodes: [] }));
      });
      const s = new DeviceSession(t, { ...opts(r), requestTimeoutMs: 10_000_000 });
      await s.connect();
      const waiting = s.request(NODE_LIST_REQ, {}, MsgId.NODE_LIST, NODE_LIST_RSP);   // keeps its tag for the whole loop
      hold = false;
      const heldTag = held[0]!;
      for (let i = 0; i < 70000; i++) await s.request(NODE_LIST_REQ, {}, MsgId.NODE_LIST, NODE_LIST_RSP);
      assert.equal(log.tags.filter((x) => x === heldTag).length, 1, 'a pending tag was reused');
      assert.ok(log.tags.every((x) => x >= 1 && x <= 0xffff));
      void waiting.catch(() => undefined);
      await s.close();
    });
  });

  test('a response for an unknown tag changes nothing', async () => {
    const r = rig();
    await r.run(async () => {
      let release: (() => void) | null = null;
      const { t, log } = fakeLink((tag, _id, reply) => { release = () => reply(encodeStruct(NODE_LIST_RSP, { status: 0, nodes: [] })); void tag; });
      const s = new DeviceSession(t, opts(r));
      await s.connect();
      const p = s.request<NodeListRsp>(NODE_LIST_REQ, {}, MsgId.NODE_LIST, NODE_LIST_RSP);
      log.inject(encodePacket({ msgId: MsgId.NODE_LIST, flags: HeaderFlag.RESPONSE, tag: 0x7777 }, Uint8Array.of(Status.ERR_BUSY, 0)));
      log.inject(encodePacket({ msgId: MsgId.NODE_LIST, flags: HeaderFlag.RESPONSE, tag: 0 }, Uint8Array.of(0, 0)));
      release!();
      assert.equal((await p).nodes.length, 0);
    });
  });

  test('a transport whose open() fails is closed and the session ends up closed, not stuck connecting', async () => {
    const r = rig();
    await r.run(async () => {
      const { t, log } = fakeLink(() => undefined, true);
      const s = new DeviceSession(t, opts(r));
      await assert.rejects(s.connect(), /no streams/);
      assert.equal(s.state, 'closed');
      assert.equal(log.closed, 1);
    });
  });

  test('a write() that throws synchronously rejects the request and leaves no timer behind', async () => {
    const r = rig();
    await r.run(async () => {
      const { t } = fakeLink(() => undefined, false, true);
      const s = new DeviceSession(t, opts(r));
      await assert.rejects(s.connect(), /sync boom/);
    });
  });

  test('a resume point beyond the device log is clamped instead of failing with ERR_INVALID_ARG', async () => {
    const r = rig();
    await r.run(async () => {
      const dev = r.sim();
      const probe = r.session(dev);
      await probe.connect();
      const boot = probe.hello!.bootId;
      const next = probe.hello!.logNextSeq;
      await probe.close();
      const rec = recorder();
      const s = r.session(dev, rec, { resume: { bootId: boot, nextEvSeq: 99999 } });
      await s.connect();
      assert.equal(s.state, 'open');
      assert.ok(s.resumePoint!.nextEvSeq <= next + 5);
    });
  });
});
