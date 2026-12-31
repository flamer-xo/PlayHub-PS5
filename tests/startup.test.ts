import test from "node:test";
import assert from "node:assert/strict";
import {
  boundedStartup,
  emptySnapshot,
  demoSnapshot,
  readStartup,
  subscribeStartupRefresh,
} from "../trofy/startup.ts";

test("failed refresh preserves cached collection and reports its actual failure",async()=>{
  for(const reason of ["READER:POLL_ERROR","READER:INVALID_RESULT","READER:REFRESH_UNAVAILABLE"]){
    globalThis.__trofyPreview=false;
    let publish!: (value:typeof emptySnapshot)=>void;
    const updated=new Promise<typeof emptySnapshot>(resolve=>{publish=resolve;});
    const stop=subscribeStartupRefresh(publish);
    globalThis.__trofyReadOnly={
      readStartup:()=>({pending:true,cached:{...demoSnapshot,mode:"live",diagnostics:["CACHE:AWAITING_REFRESH"]}}),
      pollStartup:()=>{
        if(reason==="READER:INVALID_RESULT")return {} as typeof emptySnapshot;
        if(reason==="READER:REFRESH_UNAVAILABLE")return {...emptySnapshot,diagnostics:["COLLECT:UNAVAILABLE"]};
        throw Error("mock reader failure");
      },
      cancelStartup:()=>{},
    };
    try{
      const initial=await readStartup();assert.equal(initial.fromCache,true);
      const failed=await updated;
      assert.equal(failed.fromCache,true);assert.equal(failed.partial,true);
      assert.equal(failed.games.length,initial.games.length);
      assert.ok(failed.diagnostics?.includes(reason));
      if(reason==="READER:REFRESH_UNAVAILABLE")assert.ok(failed.diagnostics?.includes("COLLECT:UNAVAILABLE"));
      assert.ok(!failed.diagnostics?.includes("CACHE:AWAITING_REFRESH"));
    }finally{stop();}
  }
});
test("cached startup reveals immediately and publishes the fresh same-profile result", async () => {
 globalThis.__trofyPreview=false;let polls=0;let update!: (value: typeof emptySnapshot)=>void;
 const refreshed=new Promise<typeof emptySnapshot>(resolve=>{update=resolve;});const stop=subscribeStartupRefresh(update);
 globalThis.__trofyReadOnly={readStartup:()=>({name:"Local",pending:true,cached:{...demoSnapshot,mode:"live"}}),pollStartup:()=>++polls<2?null:{...demoSnapshot,mode:"live",games:demoSnapshot.games.slice(0,2)}};
 const cached=await readStartup();assert.equal(cached.fromCache,true);assert.equal(cached.profile,"Local");assert.equal(polls,0);
 const fresh=await refreshed;stop();assert.equal(fresh.fromCache,false);assert.equal(fresh.games.length,2);assert.equal(fresh.profile,"Local");
});
test("unavailable native statistics never silently become demo data", async () => {
  globalThis.__trofyPreview = false;
  globalThis.__trofyReadOnly = { readStartup: () => ({ name: "ExampleUser" }) };
  const s = await readStartup();
  assert.equal(s.profile, "ExampleUser");
  assert.equal(s.mode, "unavailable");
  assert.equal(s.games.length, 0);
  assert.equal(s.trophies.length, 0);
});
test("startup reads once and returns the available snapshot", async () => {
  let calls = 0;
  const result = await boundedStartup(async () => {
    calls++;
    return demoSnapshot;
  }, 30);
  assert.equal(calls, 1);
  assert.equal(result.snapshot, demoSnapshot);
  assert.equal(result.timedOut, false);
});
test("native poll exceptions retain profile and produce a diagnostic", async () => {
  globalThis.__trofyPreview = false;
  let canceled = false;
  globalThis.__trofyReadOnly = {
    readStartup: () => ({ name: "Usuário 1", pending: true }),
    pollStartup: () => { throw new Error("Native parse failure"); },
    cancelStartup: () => { canceled = true; },
  };
  const result = await readStartup();
  assert.equal(result.profile, "Usuário 1");
  assert.deepEqual(result.diagnostics, ["READER:POLL_ERROR"]);
  assert.equal(result.mode, "unavailable");
  assert.equal(canceled, true);
});
test("malformed native result produces a diagnostic without waiting for timeout", async () => {
  globalThis.__trofyPreview = false;
  globalThis.__trofyReadOnly = {
    readStartup: () => ({ name: "Usuário 1", pending: true }),
    pollStartup: () => ({} as typeof emptySnapshot),
  };
  const result = await readStartup();
  assert.equal(result.profile, "Usuário 1");
  assert.deepEqual(result.diagnostics, ["READER:INVALID_RESULT"]);
  assert.deepEqual(result.games, []);
});
test("profile failures retain their diagnostic without manufacturing statistics", async () => {
  globalThis.__trofyPreview = false;
  globalThis.__trofyReadOnly = { readStartup: () => ({ diagnostic: "PROFILE:-1" }) };
  const result = await readStartup();
  assert.equal(result.mode, "unavailable");
  assert.deepEqual(result.diagnostics, ["PROFILE:-1"]);
  assert.deepEqual(result.games, []);
});
test("a stuck async reader cannot keep the splash waiting indefinitely", async () => {
  let calls = 0;
  const start = Date.now();
  const result = await boundedStartup(() => {
    calls++;
    return new Promise(() => {});
  }, 20);
  assert.equal(result.snapshot, emptySnapshot);
  assert.equal(result.timedOut, true);
  assert.equal(calls, 1);
  assert.ok(Date.now() - start < 500);
});
test("late results do not change a completed timeout snapshot", async () => {
  let complete!: (s: typeof demoSnapshot) => void;
  const result = await boundedStartup(
    () =>
      new Promise((resolve) => {
        complete = resolve;
      }),
    10,
  );
  complete(demoSnapshot);
  await new Promise((resolve) => setTimeout(resolve, 10));
  assert.equal(result.snapshot, emptySnapshot);
});
test("reader failures degrade into an unavailable collection", async () => {
  const result = await boundedStartup(async () => {
    throw new Error("Permission denied");
  }, 20);
  assert.equal(result.snapshot.mode, "unavailable");
  assert.equal(result.snapshot.games.length, 0);
});
test("native collector starts once and publishes the snapshot with the current name", async () => {
  globalThis.__trofyPreview = false;
  let starts = 0, polls = 0;
  globalThis.__trofyReadOnly = {
    readStartup: () => { starts++; return { name: "ExampleUser", pending: true }; },
    pollStartup: () => { polls++; return { ...emptySnapshot, mode: "live", games: [demoSnapshot.games[0]] }; },
  };
  const result = await readStartup();
  assert.equal(starts, 1);
  assert.equal(polls, 1);
  assert.equal(result.profile, "ExampleUser");
  assert.equal(result.mode, "live");
  assert.equal(result.games.length, 1);
});
test("a missing display name does not discard available native statistics", async () => {
  globalThis.__trofyPreview = false;
  globalThis.__trofyReadOnly = {
    readStartup: () => ({ pending: true }),
    pollStartup: () => ({ ...emptySnapshot, mode: "live", games: [demoSnapshot.games[0]] }),
  };
  const result = await readStartup();
  assert.equal(result.profile, "Jogador");
  assert.equal(result.mode, "live");
  assert.equal(result.games.length, 1);
});

test("disk frame is usable while the same startup request refreshes",async()=>{
  globalThis.__trofyPreview=false;
  let polls=0;
  let publish!: (snapshot:typeof emptySnapshot)=>void;
  const refreshed=new Promise<typeof emptySnapshot>(resolve=>{publish=resolve;});
  const stop=subscribeStartupRefresh(publish);
  globalThis.__trofyReadOnly={
    readStartup:()=>({pending:true,name:"Local"}),
    pollStartup:()=>++polls===1?{...demoSnapshot,mode:"live",refreshPending:true}:emptySnapshot,
  };
  try {
    const first=await readStartup();
    assert.equal(first.fromCache,true);
    assert.equal(polls,1);
    const fallback=await refreshed;
    assert.equal(fallback.mode,"live");
    assert.equal(fallback.profile,"Local");
    assert.deepEqual(fallback.games,first.games);
  } finally {stop();}
});
