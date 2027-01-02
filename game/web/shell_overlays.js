import {
  MAX_DECK_CODE_LENGTH,
  getEls,
  announceAria,
  getFocusableElements,
  syncBackgroundAriaHidden,
  showTransferToast,
  utf8ByteLength
} from "./shell_dom.js";

const ROTATE_DISMISSED_KEY = "manaclub_rotate_dismissed";
const EDGE_SWIPE_GUARD_PX = 18;
const STOP_PROP_EVENTS = [
  "keydown",
  "keyup",
  "keypress",
  "pointerdown",
  "mousedown",
  "touchstart",
  "wheel"
];

let initialized = false;
let gestureGuardsInitialized = false;
let flushAndReloadFn = null;
let onOverlayToggleFn = null;
let lastOverlayStateKey = "";

let canvasEl = null;
let statusLineEl = null;
let mainEl = null;
let topNoticesEl = null;
let dropOverlayEl = null;
let modalBackdropEl = null;
let modalEl = null;
let modalTitleEl = null;
let modalHintEl = null;
let modalTextareaEl = null;
let modalCopyEl = null;
let modalPasteEl = null;
let modalCancelEl = null;
let modalSubmitEl = null;
let rotateOverlayEl = null;
let rotateDismissEl = null;
let contextLostOverlayEl = null;
let contextLostReloadEl = null;
let swToastEl = null;
let audioToastEl = null;
let storageBannerEl = null;
let transferToastEl = null;

let activeModalSubmit = null;
let activeModalReadOnly = false;
let modalSessionId = 0;
let visualViewportBound = false;

const rotateMediaQuery = (typeof window.matchMedia === "function")
  ? window.matchMedia("(orientation: landscape) and (pointer: coarse)")
  : null;
let rotateOverlayActive = false;
let rotatePrevFocus = null;

let contextLostOverlayActive = false;
let contextLostPrevFocus = null;

function resolveElements() {
  const els = (typeof getEls === "function" ? getEls() : null) || {};
  canvasEl = els.canvas || document.getElementById("canvas");
  statusLineEl = els.statusLine || els.status || document.getElementById("status");
  mainEl = els.mainEl || els.main || document.querySelector("main");
  topNoticesEl = els.topNotices || document.getElementById("mc-top-notices");
  dropOverlayEl = els.dropOverlay || document.getElementById("mc-drop-overlay");
  modalBackdropEl = els.modalBackdrop || document.getElementById("mc-modal-backdrop");
  modalEl = els.modal || document.getElementById("mc-modal");
  modalTitleEl = els.modalTitle || document.getElementById("mc-modal-title");
  modalHintEl = els.modalHint || document.getElementById("mc-modal-hint");
  modalTextareaEl = els.modalTextarea || document.getElementById("mc-modal-textarea");
  modalCopyEl = els.modalCopy || document.getElementById("mc-modal-copy");
  modalPasteEl = els.modalPaste || document.getElementById("mc-modal-paste");
  modalCancelEl = els.modalCancel || document.getElementById("mc-modal-cancel");
  modalSubmitEl = els.modalSubmit || document.getElementById("mc-modal-submit");
  rotateOverlayEl = els.rotateOverlay || document.getElementById("mc-rotate-overlay");
  rotateDismissEl = els.rotateDismiss || document.getElementById("mc-rotate-dismiss");
  contextLostOverlayEl = els.contextLostOverlay || document.getElementById("mc-context-lost-overlay");
  contextLostReloadEl = els.contextLostReload || document.getElementById("mc-context-lost-reload");
  swToastEl = els.swToast || document.getElementById("mc-sw-toast");
  audioToastEl = els.audioToast || document.getElementById("mc-audio-toast");
  storageBannerEl = els.storageBanner || document.getElementById("mc-storage-banner");
  transferToastEl = els.transferToast || document.getElementById("mc-transfer-toast");
}

function focusElSafely(el) {
  if (!el || typeof el.focus !== "function") {
    return;
  }
  try {
    el.focus({ preventScroll: true });
  } catch (_err) {
    el.focus();
  }
}

function focusCanvas() {
  const boot = window.__mcShellBoot;
  if (boot && typeof boot.focusCanvas === "function") {
    boot.focusCanvas();
    return;
  }
  const target = canvasEl || document.getElementById("canvas");
  if (!target || document.activeElement === target) {
    return;
  }
  focusElSafely(target);
}

function stopPropagation(event) {
  event.stopPropagation();
}

function isErrorStatusTarget(target) {
  return Boolean(
    statusLineEl &&
    statusLineEl.classList.contains("error") &&
    target &&
    typeof statusLineEl.contains === "function" &&
    statusLineEl.contains(target)
  );
}

function getModalFocusableElements() {
  return getFocusableElements(modalEl);
}

function getPhysicalOrientation() {
  const so = window.screen && window.screen.orientation;
  if (so && typeof so.type === "string") {
    if (so.type.indexOf("portrait") === 0) {
      return "portrait";
    }
    if (so.type.indexOf("landscape") === 0) {
      return "landscape";
    }
  }
  if (typeof window.orientation === "number") {
    if (window.orientation === 0 || window.orientation === 180) {
      return "portrait";
    }
    if (window.orientation === 90 || window.orientation === -90) {
      return "landscape";
    }
  }
  return "";
}

export function isModalOpen() {
  const backdrop = modalBackdropEl || document.getElementById("mc-modal-backdrop");
  return Boolean(backdrop && !backdrop.hidden);
}

export function isContextLostOverlayActive() {
  return Boolean(contextLostOverlayActive);
}

export function isRotateOverlayActive() {
  const overlay = rotateOverlayEl || document.getElementById("mc-rotate-overlay");
  if (!overlay || overlay.hidden || overlay.classList.contains("dismissed")) {
    return false;
  }
  if (!rotateMediaQuery || !rotateMediaQuery.matches) {
    return false;
  }
  const physical = getPhysicalOrientation();
  if (physical === "portrait") {
    return false;
  }
  if (physical === "" && isModalOpen()) {
    return false;
  }
  return true;
}

function notifyOverlayToggle() {
  const modalOpen = isModalOpen();
  const rotateActive = isRotateOverlayActive();
  const contextLostActive = isContextLostOverlayActive();
  const key = `${modalOpen ? 1 : 0}:${rotateActive ? 1 : 0}:${contextLostActive ? 1 : 0}`;
  if (key === lastOverlayStateKey) {
    return;
  }
  lastOverlayStateKey = key;
  if (typeof onOverlayToggleFn === "function") {
    try {
      onOverlayToggleFn({
        isModalOpen: modalOpen,
        isRotateOverlayActive: rotateActive,
        isContextLostOverlayActive: contextLostActive
      });
    } catch (err) {
      console.warn("onOverlayToggle callback failed:", err);
    }
  }
}

function syncAllOverlayAriaHidden() {
  if (contextLostOverlayActive && contextLostOverlayEl &&
      typeof contextLostOverlayEl.removeAttribute === "function") {
    contextLostOverlayEl.removeAttribute("aria-hidden");
  }
  syncBackgroundAriaHidden({
    isContextLostOverlayActive: contextLostOverlayActive,
    isRotateOverlayActive: rotateOverlayActive,
    isModalOpen: isModalOpen()
  });
}

function focusTopmostOverlayOrCanvas() {
  if (contextLostOverlayActive) {
    focusContextLostOverlay();
    return;
  }
  if (isRotateOverlayActive()) {
    focusElSafely(rotateDismissEl);
    return;
  }
  if (isModalOpen() && modalEl) {
    const focusables = getModalFocusableElements();
    if (focusables.length > 0) {
      focusElSafely(focusables[0]);
    } else {
      focusElSafely(modalEl);
    }
    return;
  }
  focusCanvas();
}

function focusContextLostOverlay() {
  if (contextLostReloadEl && !contextLostReloadEl.disabled) {
    focusElSafely(contextLostReloadEl);
    return;
  }
  const focusables = getFocusableElements(contextLostOverlayEl);
  if (focusables.length > 0) {
    focusElSafely(focusables[0]);
    return;
  }
  if (contextLostOverlayEl) {
    focusElSafely(contextLostOverlayEl);
  }
}

function restoreFocusAfterRotateOverlay(forceRestore) {
  if (contextLostOverlayActive) {
    rotatePrevFocus = null;
    focusContextLostOverlay();
    return;
  }
  const active = document.activeElement;
  const insideOverlay = Boolean(rotateOverlayEl && rotateOverlayEl.contains(active));
  const shouldRestore = forceRestore || insideOverlay || !active || active === document.body;
  if (!shouldRestore) {
    rotatePrevFocus = null;
    return;
  }
  if (isModalOpen() && modalEl) {
    const focusables = getModalFocusableElements();
    if (rotatePrevFocus && modalEl.contains(rotatePrevFocus) &&
        focusables.indexOf(rotatePrevFocus) !== -1 &&
        typeof rotatePrevFocus.focus === "function") {
      focusElSafely(rotatePrevFocus);
    } else if (focusables.length > 0) {
      focusElSafely(focusables[0]);
    } else {
      focusElSafely(modalEl);
    }
  } else {
    focusCanvas();
  }
  rotatePrevFocus = null;
}

function syncRotateOverlayState() {
  const active = isRotateOverlayActive();
  if (rotateOverlayEl) {
    rotateOverlayEl.classList.toggle("mc-rotate-active", active);
  }
  if (active && !rotateOverlayActive) {
    rotateOverlayActive = true;
    const prev = document.activeElement;
    if (prev && prev !== document.body && (!rotateOverlayEl || !rotateOverlayEl.contains(prev))) {
      rotatePrevFocus = prev;
    }
    syncAllOverlayAriaHidden();
    if (!contextLostOverlayActive) {
      focusElSafely(rotateDismissEl);
    }
  } else if (!active && rotateOverlayActive) {
    rotateOverlayActive = false;
    syncAllOverlayAriaHidden();
    restoreFocusAfterRotateOverlay(false);
  } else {
    syncAllOverlayAriaHidden();
  }
  notifyOverlayToggle();
}

function dismissRotateOverlay() {
  if (!rotateOverlayEl) {
    return;
  }
  rotateOverlayEl.classList.remove("mc-rotate-active");
  rotateOverlayEl.classList.add("dismissed");
  rotateOverlayEl.hidden = true;
  try {
    window.sessionStorage.setItem(ROTATE_DISMISSED_KEY, "1");
  } catch (_err) {
    // Ignore storage errors.
  }
  const wasActive = rotateOverlayActive;
  rotateOverlayActive = false;
  syncAllOverlayAriaHidden();
  restoreFocusAfterRotateOverlay(wasActive || true);
  notifyOverlayToggle();
}

export function showContextLostOverlay() {
  if (!canvasEl) {
    resolveElements();
  }
  const alreadyActive = contextLostOverlayActive;
  contextLostOverlayActive = true;

  if (!alreadyActive) {
    const prev = document.activeElement;
    if (prev && prev !== document.body &&
        (!contextLostOverlayEl || !contextLostOverlayEl.contains(prev))) {
      contextLostPrevFocus = prev;
    }
  }

  if (contextLostOverlayEl) {
    contextLostOverlayEl.hidden = false;
    contextLostOverlayEl.classList.add("mc-context-lost-active");
  }

  syncAllOverlayAriaHidden();
  focusContextLostOverlay();

  if (!alreadyActive) {
    announceAria("Graphics context lost. Attempting to recover, or tap Reload to continue.", true);
  }
  notifyOverlayToggle();
}

export function hideContextLostOverlay() {
  if (!contextLostOverlayActive &&
      (!contextLostOverlayEl || contextLostOverlayEl.hidden)) {
    return;
  }
  contextLostOverlayActive = false;

  if (contextLostOverlayEl) {
    contextLostOverlayEl.classList.remove("mc-context-lost-active");
    contextLostOverlayEl.hidden = true;
  }

  if (contextLostReloadEl) {
    contextLostReloadEl.disabled = false;
    contextLostReloadEl.textContent = "Reload";
  }

  syncAllOverlayAriaHidden();
  syncRotateOverlayState();

  if (isRotateOverlayActive()) {
    focusElSafely(rotateDismissEl);
  } else if (isModalOpen() && modalEl) {
    const focusables = getModalFocusableElements();
    if (contextLostPrevFocus && modalEl.contains(contextLostPrevFocus) &&
        focusables.indexOf(contextLostPrevFocus) !== -1) {
      focusElSafely(contextLostPrevFocus);
    } else if (focusables.length > 0) {
      focusElSafely(focusables[0]);
    } else {
      focusElSafely(modalEl);
    }
  } else {
    focusCanvas();
  }
  contextLostPrevFocus = null;

  announceAria("Graphics context restored.", false);
  notifyOverlayToggle();
}

function syncModalViewport() {
  if (!isModalOpen() || !modalBackdropEl || !modalEl || !window.visualViewport) {
    return;
  }
  const vv = window.visualViewport;
  const height = Math.max(120, Math.round(vv.height));
  const offsetTop = Math.max(0, Math.round(vv.offsetTop));
  let padY = 32;
  if (typeof window.getComputedStyle === "function") {
    const cs = window.getComputedStyle(modalBackdropEl);
    const padTop = parseFloat(cs.paddingTop);
    const padBottom = parseFloat(cs.paddingBottom);
    if (isFinite(padTop) && isFinite(padBottom)) {
      padY = Math.ceil(padTop + padBottom);
    }
  }
  modalBackdropEl.style.top = offsetTop + "px";
  modalBackdropEl.style.height = height + "px";
  modalBackdropEl.style.bottom = "auto";
  const isZoomed = (typeof vv.scale === "number" && vv.scale > 1.01) ||
    Math.abs(vv.offsetLeft) > 0.5;
  if (isZoomed) {
    const width = Math.max(120, Math.round(vv.width));
    const offsetLeft = Math.max(0, Math.round(vv.offsetLeft));
    modalBackdropEl.style.left = offsetLeft + "px";
    modalBackdropEl.style.right = "auto";
    modalBackdropEl.style.width = width + "px";
  } else {
    modalBackdropEl.style.left = "";
    modalBackdropEl.style.right = "";
    modalBackdropEl.style.width = "";
  }
  modalEl.style.maxHeight = Math.max(80, height - padY) + "px";
}

function resetModalViewport() {
  if (modalBackdropEl) {
    modalBackdropEl.style.left = "";
    modalBackdropEl.style.right = "";
    modalBackdropEl.style.width = "";
    modalBackdropEl.style.top = "";
    modalBackdropEl.style.height = "";
    modalBackdropEl.style.bottom = "";
  }
  if (modalEl) {
    modalEl.style.maxHeight = "";
  }
}

function bindVisualViewport() {
  if (visualViewportBound || !window.visualViewport) {
    return;
  }
  window.visualViewport.addEventListener("resize", syncModalViewport);
  window.visualViewport.addEventListener("scroll", syncModalViewport);
  visualViewportBound = true;
}

function unbindVisualViewport() {
  if (!visualViewportBound || !window.visualViewport) {
    return;
  }
  window.visualViewport.removeEventListener("resize", syncModalViewport);
  window.visualViewport.removeEventListener("scroll", syncModalViewport);
  visualViewportBound = false;
}

export function closeTextModal() {
  if (!modalBackdropEl) {
    resolveElements();
  }
  modalSessionId += 1;
  unbindVisualViewport();
  resetModalViewport();
  if (modalBackdropEl) {
    modalBackdropEl.hidden = true;
  }
  activeModalSubmit = null;
  activeModalReadOnly = false;
  if (modalHintEl) {
    modalHintEl.hidden = true;
    modalHintEl.textContent = "";
  }
  if (modalTextareaEl) {
    modalTextareaEl.removeAttribute("aria-describedby");
    modalTextareaEl.readOnly = false;
  }
  syncRotateOverlayState();
  focusTopmostOverlayOrCanvas();
  notifyOverlayToggle();
}

export function openTextModal(optionsOrTitle, initialTextArg, extraOptions) {
  if (!modalBackdropEl || !modalEl || !modalTextareaEl) {
    resolveElements();
  }
  if (!modalBackdropEl || !modalEl || !modalTextareaEl) {
    return;
  }
  let opts;
  if (typeof optionsOrTitle === "string") {
    opts = Object.assign({}, extraOptions, {
      title: optionsOrTitle,
      initialText: initialTextArg
    });
  } else {
    opts = optionsOrTitle || {};
  }

  modalSessionId += 1;
  const session = modalSessionId;
  const readOnly = Boolean(opts.readOnly);
  const initialText = opts.initialText !== undefined
    ? opts.initialText
    : (opts.value !== undefined ? opts.value : "");
  activeModalReadOnly = readOnly;
  activeModalSubmit = typeof opts.onSubmit === "function" ? opts.onSubmit : null;

  if (modalTitleEl) {
    modalTitleEl.textContent = opts.title
      ? String(opts.title)
      : (readOnly ? "Copy Text" : "Paste Text");
  }
  if (modalHintEl) {
    if (opts.hint) {
      modalHintEl.textContent = String(opts.hint);
      modalHintEl.hidden = false;
      modalTextareaEl.setAttribute("aria-describedby", "mc-modal-hint");
    } else {
      modalHintEl.textContent = "";
      modalHintEl.hidden = true;
      modalTextareaEl.removeAttribute("aria-describedby");
    }
  }
  modalTextareaEl.value = initialText ? String(initialText) : "";
  modalTextareaEl.readOnly = readOnly;
  if (modalCopyEl) {
    modalCopyEl.hidden = false;
  }
  if (modalPasteEl) {
    modalPasteEl.hidden = readOnly;
  }
  if (modalCancelEl) {
    modalCancelEl.textContent = readOnly ? "Close" : "Cancel";
  }
  if (modalSubmitEl) {
    modalSubmitEl.textContent = opts.submitLabel
      ? String(opts.submitLabel)
      : (readOnly ? "Select All" : "Import");
    modalSubmitEl.hidden = !readOnly && !activeModalSubmit;
  }
  modalBackdropEl.hidden = false;
  syncRotateOverlayState();
  bindVisualViewport();
  syncModalViewport();
  notifyOverlayToggle();

  if (isContextLostOverlayActive()) {
    contextLostPrevFocus = modalTextareaEl;
    return;
  }
  if (isRotateOverlayActive()) {
    rotatePrevFocus = modalTextareaEl;
    return;
  }

  window.setTimeout(function () {
    if (session !== modalSessionId || !isModalOpen() ||
        isRotateOverlayActive() || isContextLostOverlayActive()) {
      return;
    }
    focusElSafely(modalTextareaEl);
    if (readOnly || modalTextareaEl.value.length > 0) {
      try {
        modalTextareaEl.select();
        modalTextareaEl.setSelectionRange(0, modalTextareaEl.value.length);
      } catch (_err) {
        // Selection fallback ignored on unsupported controls.
      }
    }
    syncModalViewport();
  }, 0);
}

export function setupGestureGuards() {
  if (gestureGuardsInitialized) {
    return;
  }
  gestureGuardsInitialized = true;
  resolveElements();

  if (modalEl) {
    STOP_PROP_EVENTS.forEach(function (name) {
      modalEl.addEventListener(name, stopPropagation);
    });
  }

  // Mobile gesture, selection, drag, and edge-swipe guards.
  document.addEventListener("gesturestart", function (event) {
    if (!isModalOpen()) {
      event.preventDefault();
    }
  }, { passive: false });
  document.addEventListener("gesturechange", function (event) {
    if (!isModalOpen()) {
      event.preventDefault();
    }
  }, { passive: false });
  document.addEventListener("dragstart", function (event) {
    if (!isModalOpen() && !isErrorStatusTarget(event.target)) {
      event.preventDefault();
    }
  });
  document.addEventListener("selectstart", function (event) {
    if (!isModalOpen() && !isErrorStatusTarget(event.target)) {
      event.preventDefault();
    }
  });
  if (canvasEl) {
    canvasEl.addEventListener("touchstart", function (event) {
      if (isModalOpen() || !event.touches || event.touches.length === 0) {
        return;
      }
      const vw = window.innerWidth || document.documentElement.clientWidth || 0;
      for (let i = 0; i < event.touches.length; i += 1) {
        const x = event.touches[i].clientX;
        if (x <= EDGE_SWIPE_GUARD_PX || (vw > 0 && x >= vw - EDGE_SWIPE_GUARD_PX)) {
          event.preventDefault();
          return;
        }
      }
    }, { passive: false });
  }
}

function bindModalEvents() {
  if (!modalEl || !modalBackdropEl || !modalTextareaEl) {
    return;
  }

  if (modalCopyEl) {
    modalCopyEl.addEventListener("click", function () {
      const session = modalSessionId;
      const text = modalTextareaEl.value;
      function fallbackSelect() {
        if (session !== modalSessionId || !isModalOpen()) {
          return;
        }
        if (!isRotateOverlayActive() && !isContextLostOverlayActive()) {
          focusElSafely(modalTextareaEl);
        }
        try {
          modalTextareaEl.select();
          modalTextareaEl.setSelectionRange(0, modalTextareaEl.value.length);
        } catch (_err) {
          // Ignore selection errors.
        }
        if (modalHintEl) {
          modalHintEl.textContent = "Clipboard blocked. Select and copy the code above.";
          modalHintEl.hidden = false;
          modalTextareaEl.setAttribute("aria-describedby", "mc-modal-hint");
        }
      }
      if (navigator.clipboard && window.isSecureContext &&
          typeof navigator.clipboard.writeText === "function") {
        try {
          navigator.clipboard.writeText(text).then(function () {
            if (session !== modalSessionId || !isModalOpen()) {
              return;
            }
            showTransferToast("Copied to clipboard.", false);
          }, fallbackSelect);
          return;
        } catch (_err) {
          fallbackSelect();
          return;
        }
      }
      fallbackSelect();
    });
  }

  if (modalPasteEl) {
    modalPasteEl.addEventListener("click", function () {
      if (activeModalReadOnly) {
        return;
      }
      const session = modalSessionId;
      function fallbackHint() {
        if (session !== modalSessionId || !isModalOpen() || activeModalReadOnly) {
          return;
        }
        if (!isRotateOverlayActive() && !isContextLostOverlayActive()) {
          focusElSafely(modalTextareaEl);
        }
        if (modalHintEl) {
          modalHintEl.textContent = "Clipboard blocked. Long-press inside the box to paste.";
          modalHintEl.hidden = false;
          modalTextareaEl.setAttribute("aria-describedby", "mc-modal-hint");
        }
      }
      if (navigator.clipboard && window.isSecureContext &&
          typeof navigator.clipboard.readText === "function") {
        try {
          navigator.clipboard.readText().then(function (pasted) {
            if (session !== modalSessionId || !isModalOpen() || activeModalReadOnly) {
              return;
            }
            const text = typeof pasted === "string" ? pasted : "";
            if (text.length > MAX_DECK_CODE_LENGTH || utf8ByteLength(text) > MAX_DECK_CODE_LENGTH) {
              showTransferToast("Pasted text is too large (max 8 KB).", true);
              return;
            }
            modalTextareaEl.value = text;
            if (!isRotateOverlayActive() && !isContextLostOverlayActive()) {
              focusElSafely(modalTextareaEl);
            }
            showTransferToast("Pasted from clipboard.", false);
          }, fallbackHint);
          return;
        } catch (_err) {
          fallbackHint();
          return;
        }
      }
      fallbackHint();
    });
  }

  if (modalCancelEl) {
    modalCancelEl.addEventListener("click", closeTextModal);
  }
  if (modalSubmitEl) {
    modalSubmitEl.addEventListener("click", function () {
      if (activeModalReadOnly) {
        focusElSafely(modalTextareaEl);
        try {
          modalTextareaEl.select();
          modalTextareaEl.setSelectionRange(0, modalTextareaEl.value.length);
        } catch (_err) {
          // Ignore selection errors.
        }
        return;
      }
      const value = modalTextareaEl.value;
      if (value.length > MAX_DECK_CODE_LENGTH || utf8ByteLength(value) > MAX_DECK_CODE_LENGTH) {
        showTransferToast("Pasted text is too large (max 8 KB).", true);
        return;
      }
      const cb = activeModalSubmit;
      closeTextModal();
      if (cb) {
        cb(value);
      }
    });
  }
  modalBackdropEl.addEventListener("click", function (event) {
    if (event.target === modalBackdropEl) {
      closeTextModal();
    }
  });

  document.addEventListener("keydown", function (event) {
    if (isContextLostOverlayActive() || isRotateOverlayActive() || !isModalOpen() || event.isComposing) {
      return;
    }
    if (event.key === "Escape") {
      event.preventDefault();
      event.stopPropagation();
      closeTextModal();
      return;
    }
    if (event.key !== "Tab") {
      return;
    }
    const focusables = getModalFocusableElements();
    if (focusables.length === 0) {
      event.preventDefault();
      event.stopPropagation();
      focusElSafely(modalEl);
      return;
    }
    const first = focusables[0];
    const last = focusables[focusables.length - 1];
    const active = document.activeElement;
    const inside = Boolean(modalEl && modalEl.contains(active));
    const idx = inside ? focusables.indexOf(active) : -1;
    if (event.shiftKey) {
      if (!inside || idx <= 0) {
        event.preventDefault();
        event.stopPropagation();
        last.focus();
      }
    } else if (!inside || idx === -1 || idx >= focusables.length - 1) {
      event.preventDefault();
      event.stopPropagation();
      first.focus();
    }
  }, true);

  document.addEventListener("focusin", function (event) {
    if (isContextLostOverlayActive() || isRotateOverlayActive() || !isModalOpen() ||
        !modalEl || modalEl.contains(event.target)) {
      return;
    }
    const focusables = getModalFocusableElements();
    if (focusables.length > 0) {
      if (document.activeElement !== focusables[0]) {
        focusables[0].focus();
      }
    } else if (document.activeElement !== modalEl) {
      focusElSafely(modalEl);
    }
  }, true);
}

function bindRotateEvents() {
  if (!rotateOverlayEl || !rotateDismissEl) {
    return;
  }
  try {
    if (window.sessionStorage.getItem(ROTATE_DISMISSED_KEY) === "1") {
      rotateOverlayEl.classList.add("dismissed");
      rotateOverlayEl.hidden = true;
    }
  } catch (_err) {
    // Ignore storage errors (e.g. restricted browsing modes).
  }
  STOP_PROP_EVENTS.forEach(function (name) {
    rotateOverlayEl.addEventListener(name, stopPropagation);
  });
  rotateDismissEl.addEventListener("click", dismissRotateOverlay);
  if (rotateMediaQuery) {
    if (typeof rotateMediaQuery.addEventListener === "function") {
      rotateMediaQuery.addEventListener("change", syncRotateOverlayState);
    } else if (typeof rotateMediaQuery.addListener === "function") {
      rotateMediaQuery.addListener(syncRotateOverlayState);
    }
  }
  window.addEventListener("resize", syncRotateOverlayState);
  window.addEventListener("orientationchange", syncRotateOverlayState);
  if (window.screen && window.screen.orientation &&
      typeof window.screen.orientation.addEventListener === "function") {
    window.screen.orientation.addEventListener("change", syncRotateOverlayState);
  }
  document.addEventListener("keydown", function (event) {
    if (isContextLostOverlayActive() || !isRotateOverlayActive()) {
      return;
    }
    event.stopPropagation();
    if (event.isComposing) {
      return;
    }
    if (event.key === "Escape") {
      event.preventDefault();
      dismissRotateOverlay();
      return;
    }
    if (event.key === "Tab") {
      const focusables = getFocusableElements(rotateOverlayEl);
      if (focusables.length === 0) {
        event.preventDefault();
        return;
      }
      const active = document.activeElement;
      const idx = focusables.indexOf(active);
      if (focusables.length === 1 || idx === -1) {
        event.preventDefault();
        focusables[0].focus();
      } else if (event.shiftKey && idx === 0) {
        event.preventDefault();
        focusables[focusables.length - 1].focus();
      } else if (!event.shiftKey && idx === focusables.length - 1) {
        event.preventDefault();
        focusables[0].focus();
      }
    }
  }, true);
  ["keyup", "keypress"].forEach(function (name) {
    document.addEventListener(name, function (event) {
      if (!isContextLostOverlayActive() && isRotateOverlayActive()) {
        event.stopPropagation();
      }
    }, true);
  });
  document.addEventListener("focusin", function (event) {
    if (isContextLostOverlayActive() || !isRotateOverlayActive() ||
        rotateOverlayEl.contains(event.target)) {
      return;
    }
    if (document.activeElement !== rotateDismissEl) {
      focusElSafely(rotateDismissEl);
    }
  }, true);
  syncRotateOverlayState();
}

function bindContextLostEvents() {
  if (contextLostOverlayEl) {
    STOP_PROP_EVENTS.forEach(function (name) {
      contextLostOverlayEl.addEventListener(name, stopPropagation);
    });
  }

  if (contextLostReloadEl) {
    contextLostReloadEl.addEventListener("click", function () {
      contextLostReloadEl.disabled = true;
      contextLostReloadEl.textContent = "Reloading...";
      if (typeof flushAndReloadFn === "function") {
        flushAndReloadFn();
      } else {
        window.location.reload();
      }
    });
  }

  document.addEventListener("keydown", function (event) {
    if (!isContextLostOverlayActive()) {
      return;
    }
    event.stopPropagation();
    if (event.isComposing || event.key !== "Tab") {
      return;
    }
    const focusables = getFocusableElements(contextLostOverlayEl);
    if (focusables.length === 0) {
      event.preventDefault();
      if (contextLostOverlayEl) {
        focusElSafely(contextLostOverlayEl);
      }
      return;
    }
    const active = document.activeElement;
    const idx = focusables.indexOf(active);
    if (focusables.length === 1 || idx === -1) {
      event.preventDefault();
      focusables[0].focus();
    } else if (event.shiftKey && idx === 0) {
      event.preventDefault();
      focusables[focusables.length - 1].focus();
    } else if (!event.shiftKey && idx === focusables.length - 1) {
      event.preventDefault();
      focusables[0].focus();
    }
  }, true);

  ["keyup", "keypress"].forEach(function (name) {
    document.addEventListener(name, function (event) {
      if (isContextLostOverlayActive()) {
        event.stopPropagation();
      }
    }, true);
  });

  document.addEventListener("focusin", function (event) {
    if (!isContextLostOverlayActive()) {
      return;
    }
    if (contextLostOverlayEl && contextLostOverlayEl.contains(event.target)) {
      return;
    }
    focusContextLostOverlay();
  }, true);

  // Call preventDefault() idempotently so WebGL restoration is permitted and
  // show recovery UI immediately even on paused/background tabs. Do NOT dismiss
  // on bare DOM "webglcontextrestored" — wait for Module.onContextRestored to
  // signal that Labrador has finished rebuilding textures.
  if (canvasEl) {
    canvasEl.addEventListener("webglcontextlost", function (event) {
      if (event && typeof event.preventDefault === "function") {
        event.preventDefault();
      }
      showContextLostOverlay();
    });
  }

  const handlers = {
    onLost: function () {
      showContextLostOverlay();
    },
    onRestored: function () {
      hideContextLostOverlay();
    }
  };
  const boot = window.__mcShellBoot;
  if (boot && typeof boot.setContextHandlers === "function") {
    boot.setContextHandlers(handlers);
  } else {
    window.__mcContextHandlers = handlers;
  }
  if (window.__mcContextLostPending) {
    window.__mcContextLostPending = false;
    showContextLostOverlay();
  }
}

export function initOverlays(options) {
  const opts = options || {};
  if (typeof opts.flushAndReload === "function") {
    flushAndReloadFn = opts.flushAndReload;
  }
  if (typeof opts.onOverlayToggle === "function") {
    onOverlayToggleFn = opts.onOverlayToggle;
  }
  if (initialized) {
    return;
  }
  initialized = true;
  resolveElements();
  setupGestureGuards();
  bindRotateEvents();
  bindModalEvents();
  bindContextLostEvents();
  notifyOverlayToggle();
}
