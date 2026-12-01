// Retrom additions: GPL-2.0-or-later.
// Inline transparent <input> for xsystem4 InputString HLL (IME composition + text entry, zero window.prompt).

export function createInputString(doc, canvas, getModule) {
  const input = doc.createElement("input");
  input.type = "text";
  input.id = "xsystem4-input-string";
  input.autocomplete = "off";
  input.spellcheck = false;
  input.style.cssText = [
    "position:fixed",
    "z-index:1000",
    "background:transparent",
    "color:transparent",
    "caret-color:transparent",
    "border:none",
    "outline:none",
    "padding:0",
    "margin:0",
    "pointer-events:none",
  ].join(";");

  let buffer = "";
  let pendingNativeInput = "";
  let compositing = false;
  let fontSize = 16;
  let fontWeight = 400;
  let posX = 0;
  let posY = 0;
  let active = false;
  let compositionTimer = null;

  const setNativeCompositing = (flag) => {
    compositing = flag;
    const mod = getModule();
    if (mod && typeof mod._retrom_set_ime_compositing === "function") {
      mod._retrom_set_ime_compositing(flag ? 1 : 0);
    }
  };

  const getWindowSize = () => {
    const mod = getModule();
    if (!mod || typeof mod._gfx_get_window_size !== "function") {
      return {w: canvas.width || 800, h: canvas.height || 600};
    }
    const ptr = mod._gfx_get_window_size() >> 2;
    return {w: mod.HEAP32[ptr] || 800, h: mod.HEAP32[ptr + 1] || 600};
  };

  const updateLayout = () => {
    const rect = canvas.getBoundingClientRect();
    const logical = getWindowSize();
    const scaleX = logical.w > 0 ? rect.width / logical.w : 1;
    const scaleY = logical.h > 0 ? rect.height / logical.h : 1;
    const sizePx = Math.max(10, Math.round(fontSize * scaleY));
    input.style.fontSize = `${sizePx}px`;
    input.style.fontWeight = String(fontWeight);
    input.style.height = `${sizePx}px`;
    input.style.width = `${sizePx * 10}px`;
    input.style.left = `${Math.round(rect.left + posX * scaleX)}px`;
    input.style.top = `${Math.round(rect.top + posY * scaleY)}px`;
  };

  input.addEventListener("compositionstart", () => {
    if (compositionTimer !== null) {
      clearTimeout(compositionTimer);
      compositionTimer = null;
    }
    setNativeCompositing(true);
  });

  input.addEventListener("compositionend", (e) => {
    buffer += e.data ?? "";
    input.value = "";
    compositionTimer = setTimeout(() => {
      compositionTimer = null;
      setNativeCompositing(false);
    }, 10);
  });

  input.addEventListener("input", (e) => {
    if (e.isComposing) return;
    if (input.value) {
      const text = input.value;
      buffer += text;
      pendingNativeInput += text;
      input.value = "";
    }
  });

  input.addEventListener("keydown", (e) => {
    if (e.key === "Backspace" && !compositing && buffer.length > 0) {
      buffer = buffer.slice(0, -1);
    }
  });

  return {
    GetResultString() {
      return buffer;
    },
    SetResultString(s) {
      buffer = String(s ?? "");
    },
    SetFont(size, _name, weight) {
      fontSize = size || 16;
      fontWeight = weight || 400;
      if (active) updateLayout();
    },
    SetPos(x, y) {
      posX = x || 0;
      posY = y || 0;
      if (active) updateLayout();
    },
    Begin() {
      buffer = "";
      pendingNativeInput = "";
      input.value = "";
    },
    End() {
      buffer = "";
      pendingNativeInput = "";
      input.value = "";
      this.CloseIME();
    },
    OpenIME() {
      active = true;
      updateLayout();
      if (!input.isConnected) {
        doc.body.append(input);
      }
      input.focus({preventScroll: true});
    },
    CloseIME() {
      active = false;
      setNativeCompositing(false);
      if (input.isConnected) {
        input.remove();
      }
      canvas.focus({preventScroll: true});
    },
    addText(text) {
      if (!text) return;
      if (pendingNativeInput.startsWith(text)) {
        pendingNativeInput = pendingNativeInput.slice(text.length);
        return;
      }
      pendingNativeInput = "";
      buffer += text;
    },
    isCompositing() {
      return compositing;
    },
    dispose() {
      if (compositionTimer !== null) {
        clearTimeout(compositionTimer);
        compositionTimer = null;
      }
      active = false;
      setNativeCompositing(false);
      if (input.isConnected) {
        input.remove();
      }
    },
  };
}
