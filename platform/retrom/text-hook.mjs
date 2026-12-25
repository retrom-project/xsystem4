// Retrom additions: GPL-2.0-or-later.
// Helpers for RTXTTHK1 translation pack normalization and runtime font arguments.

export function normalizeTextHook(raw) {
  if (raw == null) return null;
  if (raw instanceof ArrayBuffer || Object.prototype.toString.call(raw) === "[object ArrayBuffer]") {
    if (raw.byteLength === 0) return null;
    return new Uint8Array(raw).slice();
  }
  if (ArrayBuffer.isView(raw)) {
    if (raw.byteLength === 0) return null;
    return new Uint8Array(raw.buffer, raw.byteOffset, raw.byteLength).slice();
  }
  throw new Error("XSYSTEM4_TEXT_HOOK_INVALID");
}

export function findBundledFontPath(files) {
  if (!Array.isArray(files)) return null;
  const candidates = files
    .filter(f => f && typeof f.path === "string" && /\.(?:ttf|otf|ttc)$/iu.test(f.path))
    .map(f => f.path.replace(/\\/g, "/").replace(/^\/+/, ""))
    .filter(p => p.length > 0 && !p.includes(".."))
    .sort((a, b) => {
      const aDepth = a.split("/").length;
      const bDepth = b.split("/").length;
      if (aDepth !== bDepth) return aDepth - bDepth;
      return a.localeCompare(b);
    });
  return candidates.length > 0 ? `/game/${candidates[0]}` : null;
}

export function buildRuntimeArgs({encodingArg, bundledFontPath = null}) {
  const args = [
    "--save-format=rsm",
    "--save-folder=/save",
    "--cjk-font", "/fonts/font.ttf",
  ];
  if (bundledFontPath) {
    args.push("--font-gothic", bundledFontPath, "--font-mincho", bundledFontPath);
  }
  args.push("--encoding", encodingArg || "auto", "/game");
  return args;
}
