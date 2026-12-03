import test from "node:test";
import assert from "node:assert/strict";
import {SaveStore, savePath} from "./save-store.mjs";

test("savePath normalizes ASCII case and rejects traversal and control chars", () => {
  assert.equal(savePath("SaveData001.rsm"), "savedata001.rsm");
  assert.equal(savePath("sub/戦国ランス_Sys.ASD"), "sub/戦国ランス_sys.asd");
  for (const bad of ["", "../a.rsm", "a/../b.rsm", "a\\b.rsm", "C:a.rsm", "/abs.rsm"]) {
    assert.throws(() => savePath(bad), /XSYSTEM4_SAVE_PATH_INVALID/);
  }
});

test("SaveStore tracks standard and quick saves, ignores MsgSkip alone, and round-trips", () => {
  const scope = "a".repeat(64);
  const store = new SaveStore(scope);
  assert.deepEqual(store.status(), {progress: false, revision: "0", changed: false});

  // MsgSkip, system settings, and tiny global/flag files alone do not count as progress
  store.write("MsgSkip.asd", new Uint8Array(2048).fill(1));
  store.write("戦国ランス_Sys.ASD", new Uint8Array(1024).fill(2));
  store.write("大番長g.asd", new Uint8Array(121).fill(3));
  assert.equal(store.status().progress, false);
  assert.throws(() => store.export(), /XSYSTEM4_NO_SAVE/);

  // Standard save (.rsm) immediately marks progress & changed
  const slot1 = new Uint8Array(1024);
  slot1.set([0x52, 0x53, 0x4d, 0x01, 0x02, 0x03, 0x04]);
  store.write("save001.rsm", slot1);
  assert.equal(store.status().progress, true);
  assert.equal(store.status().changed, true);

  // Quick save (.asd) updates revision and round-trips alongside standard save & global flags
  const qsave = new Uint8Array(1024);
  qsave.set([0x41, 0x53, 0x44, 0x09, 0x08, 0x07]);
  store.write("QSave.asd", qsave);
  const exported = store.export();
  assert.equal(exported.snapshot.format, "xsystem4-save-files");
  assert.equal(exported.snapshot.files.length, 5);

  store.acknowledge(exported.revision);
  assert.equal(store.status().changed, false);

  const restored = new SaveStore(scope, exported.snapshot);
  assert.equal(restored.status().progress, true);
  assert.equal(restored.status().changed, false);
  assert.equal(restored.entries().length, 5);
  assert.deepEqual(
    restored.entries().find(e => e.path === "qsave.asd")?.bytes,
    qsave,
  );
});
