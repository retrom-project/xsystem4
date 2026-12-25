import test from "node:test";
import assert from "node:assert/strict";
import {buildRuntimeArgs, findBundledFontPath, normalizeTextHook} from "./text-hook.mjs";

test("normalizeTextHook accepts nullish, ArrayBuffer, and ArrayBufferView slices and rejects invalid values", () => {
  assert.equal(normalizeTextHook(null), null);
  assert.equal(normalizeTextHook(undefined), null);
  assert.equal(normalizeTextHook(new Uint8Array(0)), null);
  assert.equal(normalizeTextHook(new ArrayBuffer(0)), null);

  const backing = new Uint8Array([0x00, 0x52, 0x54, 0x58, 0x54, 0x54, 0x48, 0x4b, 0x31, 0xff]);
  const slice = backing.subarray(1, 9);
  const fromView = normalizeTextHook(slice);
  assert.ok(fromView instanceof Uint8Array);
  assert.deepEqual([...fromView], [0x52, 0x54, 0x58, 0x54, 0x54, 0x48, 0x4b, 0x31]);
  // Returns an owned copy
  backing[1] = 0x00;
  assert.equal(fromView[0], 0x52);

  const ab = new Uint8Array([1, 2, 3, 4]).buffer;
  const fromAb = normalizeTextHook(ab);
  assert.ok(fromAb instanceof Uint8Array);
  assert.deepEqual([...fromAb], [1, 2, 3, 4]);

  for (const bad of ["RTXTTHK1", 123, {}, [], true]) {
    assert.throws(() => normalizeTextHook(bad), /XSYSTEM4_TEXT_HOOK_INVALID/);
  }
});

test("findBundledFontPath discovers game-bundled TTF/OTF/TTC deterministically", () => {
  assert.equal(findBundledFontPath([]), null);
  assert.equal(findBundledFontPath([{path: "System40.ini"}, {path: "Rance7.ain"}]), null);
  assert.equal(
    findBundledFontPath([
      {path: "sub/deep/z.ttf"},
      {path: "fonts/GameFont.otf"},
      {path: "custom.ttc"},
    ]),
    "/game/custom.ttc",
  );
  assert.equal(
    findBundledFontPath([
      {path: "../escape.ttf"},
      {path: "fonts\\Ming.TTF"},
    ]),
    "/game/fonts/Ming.TTF",
  );
});

test("buildRuntimeArgs always passes --cjk-font and adds --font-gothic/--font-mincho only for bundled fonts", () => {
  assert.deepEqual(
    buildRuntimeArgs({encodingArg: "auto", bundledFontPath: null}),
    [
      "--save-format=rsm",
      "--save-folder=/save",
      "--cjk-font", "/fonts/font.ttf",
      "--encoding", "auto",
      "/game",
    ],
  );
  assert.deepEqual(
    buildRuntimeArgs({encodingArg: "sjis", bundledFontPath: "/game/default.ttf"}),
    [
      "--save-format=rsm",
      "--save-folder=/save",
      "--cjk-font", "/fonts/font.ttf",
      "--font-gothic", "/game/default.ttf",
      "--font-mincho", "/game/default.ttf",
      "--encoding", "sjis",
      "/game",
    ],
  );
});
