// Retrom additions: GPL-2.0-or-later. Host-owned persistence for xsystem4 /save files.

export const maximum = 128 * 1024 * 1024;
export const systemSyncDelayMs = 30_000;
const nonProgressPattern = /(?:^|\/)(?:msgskip(?:flag)?\.(?:asd|sav)|key\d+\.dat|(?:[^/]*_)?sys(?:tem)?\.(?:asd|sav)|config\.(?:asd|sav|dat))$/iu;
const saveExtensionPattern = /\.(?:rsm|asd|sav|json|dat|qnt|bmp|png)$/iu;

export function savePath(path) {
  if (typeof path !== "string" || !path || path.length > 4096 || /[\\:\x00-\x1f]/.test(path) ||
      path.split("/").some(part => !part || part === "." || part === "..")) {
    throw new Error("XSYSTEM4_SAVE_PATH_INVALID");
  }
  // Retrom's file-save codec requires ASCII-lowercase paths; /save WASMFS is case-insensitive.
  return path.replace(/[A-Z]/g, ch => ch.toLowerCase());
}

function keyOf(path) {
  return path;
}

function isProgressFile(path, bytes) {
  // Real System 4 VM save slots (.rsm/.asd/.sav) serialize full VM globals/heap (>= 512 B);
  // tiny global/flag files (e.g. *g.asd ~120 B, slot headers ~57 B) ride along with real saves
  // without triggering bogus progress saves on dialogue clicks.
  if (!bytes || bytes.length < 512) return false;
  if (nonProgressPattern.test(path)) return false;
  return saveExtensionPattern.test(path);
}

function base64(bytes) {
  let value = "";
  for (let offset = 0; offset < bytes.length; offset += 8192) {
    value += String.fromCharCode(...bytes.subarray(offset, offset + 8192));
  }
  return btoa(value);
}

export class SaveStore {
  constructor(scope, snapshot = null) {
    this.scope = scope;
    this.files = new Map();       // lowerKey -> {path, bytes}
    this.encoded = new Map();     // lowerKey -> base64 string
    this.revision = 0;
    this.acknowledged = 0;
    this.savePoint = 0;
    this.acknowledgedSavePoint = 0;
    this.capturedSavePoint = 0;
    this.changedAt = 0;
    if (!snapshot) return;
    if (snapshot.format !== "xsystem4-save-files" || snapshot.version !== 1 || snapshot.scope !== scope ||
        !Array.isArray(snapshot.files) || JSON.stringify(snapshot).length > maximum) {
      throw new Error("XSYSTEM4_SAVE_INVALID");
    }
    for (const entry of snapshot.files) {
      const path = savePath(entry.path);
      const key = keyOf(path);
      if (this.files.has(key) || typeof entry.data !== "string") {
        throw new Error("XSYSTEM4_SAVE_INVALID");
      }
      const bytes = Uint8Array.from(atob(entry.data), char => char.charCodeAt(0));
      if (base64(bytes) !== entry.data) {
        throw new Error("XSYSTEM4_SAVE_INVALID");
      }
      this.files.set(key, {path, bytes});
      this.encoded.set(key, entry.data);
    }
    this.check();
  }

  entries() {
    return [...this.files.values()];
  }

  check() {
    let bytes = 0;
    for (const entry of this.files.values()) bytes += entry.bytes.length;
    if (this.files.size > 10000 || bytes > 64 * 1024 * 1024) {
      throw new Error("XSYSTEM4_SAVE_LIMIT");
    }
  }

  write(path, bytes) {
    const clean = savePath(path);
    const key = keyOf(clean);
    const previous = this.files.get(key);
    const copy = bytes.slice();
    if (previous && previous.path === clean && previous.bytes.length === copy.length &&
        previous.bytes.every((byte, index) => byte === copy[index])) {
      return;
    }
    this.files.set(key, {path: clean, bytes: copy});
    try {
      this.check();
    } catch (error) {
      if (previous) this.files.set(key, previous);
      else this.files.delete(key);
      throw error;
    }
    this.encoded.delete(key);
    this.revision += 1;
    if (!this.changedAt) {
      this.changedAt = Date.now();
    }
    if (isProgressFile(clean, copy)) {
      this.savePoint += 1;
    }
  }

  remove(path) {
    const clean = savePath(path);
    const key = keyOf(clean);
    if (this.files.delete(key)) {
      this.encoded.delete(key);
      this.revision += 1;
      if (!this.changedAt) {
        this.changedAt = Date.now();
      }
    }
  }

  status(now = Date.now(), immediate = false) {
    const progress = [...this.files.values()].some(({path, bytes}) => isProgressFile(path, bytes));
    const dirty = this.revision !== this.acknowledged;
    const hasNewSavePoint = this.savePoint !== this.acknowledgedSavePoint;
    const systemReady = this.changedAt > 0 && now - this.changedAt >= systemSyncDelayMs;
    return {
      progress,
      revision: String(this.revision),
      changed: dirty && (immediate || hasNewSavePoint || systemReady),
    };
  }

  acknowledge(revision) {
    if (String(this.revision) === revision) {
      this.acknowledged = this.revision;
      this.acknowledgedSavePoint = this.savePoint;
      this.changedAt = 0;
    }
  }

  export() {
    if (!this.status().progress) throw new Error("XSYSTEM4_NO_SAVE");
    const files = [...this.files.entries()]
      .sort(([a], [b]) => (a < b ? -1 : 1))
      .map(([key, {path, bytes}]) => {
        let data = this.encoded.get(key);
        if (data === undefined) {
          data = base64(bytes);
          this.encoded.set(key, data);
        }
        return {path, data};
      });
    let jsonLen = JSON.stringify({
      format: "xsystem4-save-files",
      version: 1,
      scope: this.scope,
      files: [],
    }).length;
    for (let i = 0; i < files.length; i++) {
      if (i > 0) jsonLen += 1;
      jsonLen += 19 + JSON.stringify(files[i].path).length + files[i].data.length;
    }
    if (jsonLen > maximum) throw new Error("XSYSTEM4_SAVE_LIMIT");
    const snapshot = {
      format: "xsystem4-save-files",
      version: 1,
      scope: this.scope,
      files,
    };
    const unchanged = this.savePoint === this.capturedSavePoint;
    this.capturedSavePoint = this.savePoint;
    return {
      snapshot,
      revision: String(this.revision),
      ...(unchanged ? {screenshot: "UNCHANGED"} : {}),
    };
  }
}
