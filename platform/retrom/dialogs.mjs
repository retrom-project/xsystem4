// Retrom additions: GPL-2.0-or-later.
// Custom in-page <dialog> modal replacing all SDL_Show*MessageBox / window.alert / confirm / prompt calls.

const KIND_BUTTONS = {
  0: [{label: "OK", value: 1}],
  1: [{label: "OK", value: 1}, {label: "Cancel", value: 0}],
  2: [{label: "Continue", value: 0}, {label: "Stop", value: 1}],
  3: [{label: "OK", value: 0}],
};

export function createDialogController(doc, resolveNative) {
  let activeDialog = null;
  let activeResolve = null;

  const dismissActive = (value) => {
    const dialog = activeDialog;
    const finish = activeResolve;
    activeDialog = null;
    activeResolve = null;
    if (dialog) {
      try {
        if (dialog.open) dialog.close();
      } catch {}
      dialog.remove();
    }
    if (finish) {
      finish(value);
    }
  };

  const show = (kind, titleText, messageText) => {
    dismissActive(0);

    const buttons = KIND_BUTTONS[kind] || KIND_BUTTONS[0];
    const cancelValue = buttons[buttons.length - 1].value;

    const dialog = doc.createElement("dialog");
    dialog.dataset.xsystem4Dialog = String(kind);
    dialog.style.cssText = [
      "max-width:min(90vw,34rem)",
      "max-height:85vh",
      "overflow:auto",
      "background:#171923",
      "color:#f3f4f6",
      "border:1px solid #4b5563",
      "border-radius:10px",
      "padding:20px 24px",
      "font:15px/1.5 system-ui,sans-serif",
      "box-shadow:0 20px 50px rgba(0,0,0,0.6)",
    ].join(";");

    const heading = doc.createElement("h2");
    heading.textContent = titleText || "xsystem4";
    heading.style.cssText = "margin:0 0 12px 0;font-size:17px;font-weight:600;color:#fff";

    const body = doc.createElement("p");
    body.textContent = messageText || "";
    body.style.cssText = "margin:0 0 18px 0;white-space:pre-wrap;word-break:break-word";

    const actions = doc.createElement("div");
    actions.style.cssText = "display:flex;justify-content:flex-end;gap:10px";

    activeDialog = dialog;
    activeResolve = (val) => {
      resolveNative(val);
    };

    dialog.addEventListener("cancel", (event) => {
      event.preventDefault();
      dismissActive(cancelValue);
    });

    for (let i = 0; i < buttons.length; i++) {
      const spec = buttons[i];
      const btn = doc.createElement("button");
      btn.type = "button";
      btn.textContent = spec.label;
      btn.dataset.dialogValue = String(spec.value);
      btn.style.cssText = [
        "padding:8px 18px",
        "border-radius:6px",
        i === 0 ? "background:#2563eb;color:#fff;border:1px solid #3b82f6"
                : "background:#2d3142;color:#e5e7eb;border:1px solid #4b5563",
        "font:inherit",
        "cursor:pointer",
      ].join(";");
      btn.addEventListener("click", () => dismissActive(spec.value));
      actions.append(btn);
    }

    dialog.append(heading, body, actions);
    doc.body.append(dialog);
    if (typeof dialog.showModal === "function") {
      dialog.showModal();
    } else {
      dialog.setAttribute("open", "");
    }
    const firstBtn = actions.querySelector("button");
    if (firstBtn) firstBtn.focus();
  };

  const dispose = () => {
    dismissActive(0);
  };

  return {show, dispose};
}
