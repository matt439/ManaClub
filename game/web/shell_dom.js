export const MAX_SAVE_JSON_BYTES = 1024 * 1024;
export const MAX_DECK_CODE_LENGTH = 8192;
export const MAX_DECK_CODE_BYTES = MAX_DECK_CODE_LENGTH;
export const MAX_ZIP_BYTES = 24 * 1024 * 1024;
export const MAX_ZIP_ARCHIVE_BYTES = MAX_ZIP_BYTES;
export const MAX_ZIP_ENTRIES = 1024;
export const MAX_ZIP_ENTRY_BYTES = 8 * 1024 * 1024;
export const MAX_ZIP_TOTAL_BYTES = 32 * 1024 * 1024;
export const MAX_ZIP_PATH_BYTES = 240;
export const MAX_ZIP_PATH_SEGMENTS = 16;
export const MAX_ZIP_COMPRESSION_RATIO = 200;
export const RATIO_CHECK_MIN_UNCOMPRESSED_BYTES = 65536;
export const MAX_ZIP_QUEUE_LEN = 8;
export const EXPORT_REVOKE_DELAY_MS = 30000;
export const IDBFS_SYNC_TIMEOUT_MS = 2500;
export const SW_UPDATE_THROTTLE_MS = 60 * 1000;
export const STORAGE_DISMISSED_KEY = "manaclub_storage_banner_dismissed";
export const ROTATE_DISMISSED_KEY = "manaclub_rotate_dismissed";
export const SW_CHANNEL_NAME = "manaclub-sw-updates";
export const EDGE_SWIPE_GUARD_PX = 18;
export const OPTIONAL_AUDIO_WARM_DELAY_MS = 250;
export const MAX_ARIA_TEXT_CHARS = 512;
export const MAX_TOAST_TEXT_CHARS = 180;
export const MAX_ZIP_LABEL_CHARS = 64;
export const ARIA_REANNOUNCE_DELAY_MS = 25;
export const ARIA_REPEAT_SUPPRESS_MS = 250;
export const ARIA_POLITE_MIN_INTERVAL_MS = 180;
export const ARIA_ASSERTIVE_MIN_INTERVAL_MS = 120;
export const SW_RELOAD_FALLBACK_MS = 4000;

export const CONTROL_AND_BIDI_RE = /[\u0000-\u001f\u007f-\u009f\u061c\u200e\u200f\u202a-\u202e\u2066-\u2069]+/g;
export const MODAL_FOCUSABLE_SELECTOR = [
  "button:not([disabled])",
  "textarea:not([disabled])",
  "input:not([disabled]):not([type=\"hidden\"])",
  "select:not([disabled])",
  "a[href]",
  "[tabindex]:not([tabindex=\"-1\"])"
].join(",");

const EL_SPECS = [
  ["mainEl", () => document.querySelector("main")],
  ["canvas", () => document.getElementById("canvas")],
  ["statusLine", () => document.getElementById("status")],
  ["statusText", () => document.getElementById("status-text")],
  ["statusProgress", () => document.getElementById("status-progress")],
  ["statusPct", () => document.getElementById("status-pct")],
  ["statusOfflineBadge", () => document.getElementById("status-offline-badge")],
  ["statusRetry", () => document.getElementById("status-retry")],
  ["topNotices", () => document.getElementById("mc-top-notices")],
  ["ariaPolite", () => document.getElementById("mc-aria-polite")],
  ["ariaAssertive", () => document.getElementById("mc-aria-assertive")],
  ["fileInput", () => document.getElementById("mc-file-input")],
  ["zipInput", () => document.getElementById("mc-zip-input")],
  ["dropOverlay", () => document.getElementById("mc-drop-overlay")],
  ["modalBackdrop", () => document.getElementById("mc-modal-backdrop")],
  ["modal", () => document.getElementById("mc-modal")],
  ["modalTitle", () => document.getElementById("mc-modal-title")],
  ["modalHint", () => document.getElementById("mc-modal-hint")],
  ["modalTextarea", () => document.getElementById("mc-modal-textarea")],
  ["modalCopy", () => document.getElementById("mc-modal-copy")],
  ["modalPaste", () => document.getElementById("mc-modal-paste")],
  ["modalCancel", () => document.getElementById("mc-modal-cancel")],
  ["modalSubmit", () => document.getElementById("mc-modal-submit")],
  ["rotateOverlay", () => document.getElementById("mc-rotate-overlay")],
  ["rotateDismiss", () => document.getElementById("mc-rotate-dismiss")],
  ["contextLostOverlay", () => document.getElementById("mc-context-lost-overlay")],
  ["contextLostTitle", () => document.getElementById("mc-context-lost-title")],
  ["contextLostText", () => document.getElementById("mc-context-lost-text")],
  ["contextLostReload", () => document.getElementById("mc-context-lost-reload")],
  ["swToast", () => document.getElementById("mc-sw-toast")],
  ["audioToast", () => document.getElementById("mc-audio-toast")],
  ["transferToast", () => document.getElementById("mc-transfer-toast")],
  ["storageBanner", () => document.getElementById("mc-storage-banner")],
  ["storageBannerText", () => document.getElementById("mc-storage-banner-text")],
  ["storageDismiss", () => document.getElementById("mc-storage-dismiss")]
];

let cachedEls = null;
let transferToastPromoted = false;
let transferToastBound = false;
let transferToastTimer = null;
let cachedTextEncoder = null;

const savedAriaHidden = (typeof WeakMap === "function") ? new WeakMap() : null;

const overlayQueries = {
  isModalOpen: () => false,
  isRotateOverlayActive: () => false,
  isContextLostOverlayActive: () => false,
  onTransferToastDismissFocus: null
};

const ariaChannels = {
  polite: {
    node: null,
    timer: null,
    lastText: "",
    lastAt: -Infinity,
    pendingText: "",
    minSpacingMs: ARIA_POLITE_MIN_INTERVAL_MS
  },
  assertive: {
    node: null,
    timer: null,
    lastText: "",
    lastAt: -Infinity,
    pendingText: "",
    minSpacingMs: ARIA_ASSERTIVE_MIN_INTERVAL_MS
  }
};

export function getBoot() {
  if (typeof window !== "undefined" && window.__mcShellBoot) {
    return window.__mcShellBoot;
  }
  return null;
}

export function getModule() {
  if (typeof window !== "undefined" && window.Module) {
    return window.Module;
  }
  if (typeof globalThis !== "undefined" && globalThis.Module) {
    return globalThis.Module;
  }
  return null;
}

export function getFS() {
  if (typeof FS !== "undefined" && FS) {
    return FS;
  }
  if (typeof globalThis !== "undefined" && globalThis.FS) {
    return globalThis.FS;
  }
  const mod = getModule();
  return (mod && mod.FS) ? mod.FS : null;
}

export function getIDBFS() {
  if (typeof IDBFS !== "undefined" && IDBFS) {
    return IDBFS;
  }
  if (typeof globalThis !== "undefined" && globalThis.IDBFS) {
    return globalThis.IDBFS;
  }
  const mod = getModule();
  return (mod && mod.IDBFS) ? mod.IDBFS : null;
}

function promoteTransferToast(els) {
  if (transferToastPromoted || !els.transferToast || !els.topNotices) {
    return;
  }
  if (els.transferToast.parentNode === els.topNotices && els.topNotices.parentNode) {
    // Move #mc-transfer-toast out of #mc-top-notices's z-index:40 stacking context
    // so it stays visible and clickable above #mc-modal-backdrop (z-index:50).
    els.topNotices.parentNode.insertBefore(els.transferToast, els.topNotices.nextSibling);
    transferToastPromoted = true;
  }
}

export function getEls() {
  if (!cachedEls) {
    cachedEls = {};
  }
  for (let i = 0; i < EL_SPECS.length; i += 1) {
    const key = EL_SPECS[i][0];
    if (!cachedEls[key]) {
      cachedEls[key] = EL_SPECS[i][1]();
    }
  }
  promoteTransferToast(cachedEls);
  if (!ariaChannels.polite.node && cachedEls.ariaPolite) {
    ariaChannels.polite.node = cachedEls.ariaPolite;
  }
  if (!ariaChannels.assertive.node && cachedEls.ariaAssertive) {
    ariaChannels.assertive.node = cachedEls.ariaAssertive;
  }
  return cachedEls;
}

export function setOverlayQueries(queries) {
  if (!queries || typeof queries !== "object") {
    return;
  }
  if (typeof queries.isModalOpen === "function") {
    overlayQueries.isModalOpen = queries.isModalOpen;
  }
  if (typeof queries.isRotateOverlayActive === "function") {
    overlayQueries.isRotateOverlayActive = queries.isRotateOverlayActive;
  }
  if (typeof queries.isContextLostOverlayActive === "function") {
    overlayQueries.isContextLostOverlayActive = queries.isContextLostOverlayActive;
  }
  if (typeof queries.onTransferToastDismissFocus === "function") {
    overlayQueries.onTransferToastDismissFocus = queries.onTransferToastDismissFocus;
  }
}

export function focusCanvas() {
  const boot = getBoot();
  if (boot && typeof boot.focusCanvas === "function") {
    boot.focusCanvas();
    return;
  }
  const canvas = getEls().canvas;
  if (!canvas || document.activeElement === canvas) {
    return;
  }
  try {
    canvas.focus({ preventScroll: true });
  } catch (_err) {
    try {
      canvas.focus();
    } catch (_fallbackErr) {
      // Ignore focus errors when detached or restricted.
    }
  }
}

export function initDom() {
  const els = getEls();
  if (els.transferToast && !transferToastBound) {
    transferToastBound = true;
    els.transferToast.addEventListener("click", () => {
      hideTransferToast();
      if (typeof overlayQueries.onTransferToastDismissFocus === "function") {
        overlayQueries.onTransferToastDismissFocus();
        return;
      }
      if (overlayQueries.isContextLostOverlayActive()) {
        if (els.contextLostReload && typeof els.contextLostReload.focus === "function") {
          els.contextLostReload.focus();
        }
      } else if (overlayQueries.isRotateOverlayActive()) {
        if (els.rotateDismiss && typeof els.rotateDismiss.focus === "function") {
          els.rotateDismiss.focus();
        }
      } else if (!overlayQueries.isModalOpen()) {
        focusCanvas();
      }
    });
  }
  return els;
}

export function monotonicNowMs() {
  if (typeof performance !== "undefined" && typeof performance.now === "function") {
    return performance.now();
  }
  return Date.now();
}

export function sanitizeDisplayText(text, maxChars) {
  if (text === undefined || text === null) {
    return "";
  }
  const limit = (typeof maxChars === "number" && maxChars > 0) ? maxChars : MAX_ARIA_TEXT_CHARS;
  let cleaned = String(text)
    .replace(CONTROL_AND_BIDI_RE, " ")
    .replace(/\s+/g, " ")
    .trim();
  if (cleaned.length > limit) {
    let cut = limit;
    const code = cleaned.charCodeAt(cut - 1);
    if (code >= 0xd800 && code <= 0xdbff) {
      cut -= 1;
    }
    cleaned = cleaned.slice(0, cut).trim();
  }
  return cleaned;
}

export function formatZipEntryLabel(rawName) {
  return sanitizeDisplayText(rawName, MAX_ZIP_LABEL_CHARS) || "(invalid)";
}

export function normalizeAriaText(text) {
  return sanitizeDisplayText(text, MAX_ARIA_TEXT_CHARS);
}

export function sanitizeDownloadFilename(rawName) {
  let name = (typeof rawName === "string") ? rawName : "";
  name = name.replace(/\\/g, "/");
  const slashIdx = name.lastIndexOf("/");
  if (slashIdx >= 0) {
    name = name.slice(slashIdx + 1);
  }
  name = name.replace(/[\u0000-\u001f\u007f<>:"|?*]/g, "_").trim();
  name = name.replace(/^[.\s]+/, "").replace(/[.\s]+$/, "");
  if (!name || name === "." || name === "..") {
    return "manaclub_save.json";
  }
  const dotIdx = name.indexOf(".");
  const stem = (dotIdx >= 0 ? name.slice(0, dotIdx) : name).toUpperCase();
  if (/^(CON|PRN|AUX|NUL|CONIN\$|CONOUT\$|COM[1-9]|LPT[1-9])$/.test(stem)) {
    name = "save_" + name;
  }
  if (name.length > 120) {
    const ext = /\.json$/i.test(name) ? ".json" : "";
    name = name.slice(0, 120 - ext.length).replace(/[.\s]+$/, "") + ext;
  }
  if (!/\.json$/i.test(name)) {
    name += ".json";
  }
  return name || "manaclub_save.json";
}

export function utf8ByteLength(str) {
  if (typeof TextEncoder === "function") {
    if (!cachedTextEncoder) {
      cachedTextEncoder = new TextEncoder();
    }
    return cachedTextEncoder.encode(str).length;
  }
  let bytes = 0;
  for (let i = 0; i < str.length; i += 1) {
    const code = str.charCodeAt(i);
    if (code < 0x80) {
      bytes += 1;
    } else if (code < 0x800) {
      bytes += 2;
    } else if (code >= 0xd800 && code <= 0xdbff && i + 1 < str.length) {
      const next = str.charCodeAt(i + 1);
      if (next >= 0xdc00 && next <= 0xdfff) {
        bytes += 4;
        i += 1;
      } else {
        bytes += 3;
      }
    } else {
      bytes += 3;
    }
  }
  return bytes;
}

function emitAriaMessage(ch, msg) {
  if (!ch.node || !msg) {
    return;
  }
  ch.lastText = msg;
  ch.lastAt = monotonicNowMs();
  if (ch.node.textContent === msg) {
    ch.node.textContent = "";
    ch.timer = window.setTimeout(() => {
      ch.timer = null;
      if (ch.pendingText) {
        const next = ch.pendingText;
        ch.pendingText = "";
        emitAriaMessage(ch, next);
        return;
      }
      if (ch.node && ch.lastText === msg) {
        ch.node.textContent = msg;
      }
    }, ARIA_REANNOUNCE_DELAY_MS);
  } else {
    ch.node.textContent = msg;
  }
}

export function announceAria(text, assertive) {
  const els = getEls();
  ariaChannels.polite.node = els.ariaPolite;
  ariaChannels.assertive.node = els.ariaAssertive;
  const msg = normalizeAriaText(text);
  if (!msg) {
    return false;
  }
  const ch = assertive ? ariaChannels.assertive : ariaChannels.polite;
  if (!ch.node) {
    return false;
  }
  const now = monotonicNowMs();
  if (msg === ch.lastText && (now - ch.lastAt) < ARIA_REPEAT_SUPPRESS_MS) {
    return false;
  }
  const elapsed = now - ch.lastAt;
  if (elapsed < ch.minSpacingMs) {
    ch.pendingText = msg;
    if (ch.timer === null) {
      ch.timer = window.setTimeout(() => {
        ch.timer = null;
        const queued = ch.pendingText;
        ch.pendingText = "";
        if (queued) {
          emitAriaMessage(ch, queued);
        }
      }, Math.max(0, Math.ceil(ch.minSpacingMs - elapsed)));
    }
    return false;
  }
  if (ch.timer !== null) {
    window.clearTimeout(ch.timer);
    ch.timer = null;
  }
  ch.pendingText = "";
  emitAriaMessage(ch, msg);
  return true;
}

export function getFocusableElements(container) {
  if (!container || typeof container.querySelectorAll !== "function") {
    return [];
  }
  const nodes = container.querySelectorAll(MODAL_FOCUSABLE_SELECTOR);
  const result = [];
  for (let i = 0; i < nodes.length; i += 1) {
    const el = nodes[i];
    if (!el || el.hidden || el.disabled) {
      continue;
    }
    if (el.getAttribute && el.getAttribute("aria-hidden") === "true") {
      continue;
    }
    if (typeof el.closest === "function" && el.closest("[hidden]")) {
      continue;
    }
    if (typeof window.getComputedStyle === "function") {
      const style = window.getComputedStyle(el);
      if (style.display === "none" || style.visibility === "hidden") {
        continue;
      }
    }
    result.push(el);
  }
  return result;
}

export function setManagedAriaHidden(el, hide) {
  if (!el || typeof el.setAttribute !== "function") {
    return;
  }
  if (hide) {
    if (savedAriaHidden) {
      if (!savedAriaHidden.has(el)) {
        savedAriaHidden.set(el, el.getAttribute("aria-hidden"));
      }
    } else if (!el.__mcAriaHiddenSaved) {
      el.__mcAriaHiddenSaved = true;
      el.__mcAriaHiddenPrev = el.getAttribute("aria-hidden");
    }
    el.setAttribute("aria-hidden", "true");
  } else {
    const hasSaved = savedAriaHidden ? savedAriaHidden.has(el) : Boolean(el.__mcAriaHiddenSaved);
    if (!hasSaved) {
      return;
    }
    const prev = savedAriaHidden ? savedAriaHidden.get(el) : el.__mcAriaHiddenPrev;
    if (savedAriaHidden) {
      savedAriaHidden.delete(el);
    } else {
      el.__mcAriaHiddenSaved = false;
      delete el.__mcAriaHiddenPrev;
    }
    if (prev === null || prev === undefined) {
      el.removeAttribute("aria-hidden");
    } else {
      el.setAttribute("aria-hidden", prev);
    }
  }
}

export function syncBackgroundAriaHidden(overrides) {
  const els = getEls();
  const contextLostActive = (overrides && typeof overrides.isContextLostOverlayActive === "boolean")
    ? overrides.isContextLostOverlayActive
    : Boolean(overlayQueries.isContextLostOverlayActive());
  const rotateActive = (overrides && typeof overrides.isRotateOverlayActive === "boolean")
    ? overrides.isRotateOverlayActive
    : Boolean(overlayQueries.isRotateOverlayActive());
  const modalActive = (overrides && typeof overrides.isModalOpen === "boolean")
    ? overrides.isModalOpen
    : Boolean(overlayQueries.isModalOpen());
  const transferVisible = Boolean(els.transferToast && !els.transferToast.hidden);
  const transferInsideTopNotices = Boolean(
    els.topNotices && els.transferToast && els.topNotices.contains(els.transferToast)
  );
  const blocking = contextLostActive || rotateActive || modalActive;
  setManagedAriaHidden(els.mainEl, blocking);
  setManagedAriaHidden(els.dropOverlay, blocking);
  setManagedAriaHidden(els.modalBackdrop, contextLostActive || rotateActive);
  setManagedAriaHidden(els.rotateOverlay, contextLostActive || (modalActive && !rotateActive));
  setManagedAriaHidden(els.contextLostOverlay, false);
  setManagedAriaHidden(els.swToast, blocking);
  setManagedAriaHidden(els.audioToast, blocking);
  setManagedAriaHidden(els.storageBanner, blocking);
  setManagedAriaHidden(els.topNotices, contextLostActive || rotateActive ||
    (modalActive && !(transferInsideTopNotices && transferVisible)));
  if (!transferInsideTopNotices) {
    setManagedAriaHidden(els.transferToast, contextLostActive || rotateActive);
  }
}

export function hideTransferToast() {
  const els = getEls();
  if (transferToastTimer !== null) {
    window.clearTimeout(transferToastTimer);
    transferToastTimer = null;
  }
  if (els.transferToast) {
    els.transferToast.hidden = true;
    els.transferToast.classList.remove("ok");
  }
  syncBackgroundAriaHidden();
}

/**
 * Show a temporary transfer/action toast at the top of the viewport.
 * @param {string} message
 * @param {boolean} [isError=false] - true for error styling + assertive ARIA announcement.
 * @param {number|{durationMs?:number, skipAnnounce?:boolean}} [durationMs] - custom timeout or options.
 */
export function showTransferToast(message, isError = false, durationMs) {
  const els = getEls();
  if (!els.transferToast) {
    return;
  }
  if (transferToastTimer !== null) {
    window.clearTimeout(transferToastTimer);
    transferToastTimer = null;
  }
  const errorFlag = Boolean(isError);
  let skipAnnounce = false;
  let timeout = errorFlag ? 4200 : 2600;
  if (typeof durationMs === "number" && isFinite(durationMs) && durationMs > 0) {
    timeout = durationMs;
  } else if (durationMs && typeof durationMs === "object") {
    skipAnnounce = Boolean(durationMs.skipAnnounce);
    if (typeof durationMs.durationMs === "number" && isFinite(durationMs.durationMs) && durationMs.durationMs > 0) {
      timeout = durationMs.durationMs;
    }
  }
  const cleanMsg = sanitizeDisplayText(message || "Transfer failed.", MAX_TOAST_TEXT_CHARS) ||
    "Transfer failed.";
  els.transferToast.classList.toggle("ok", !errorFlag);
  els.transferToast.textContent = cleanMsg;
  els.transferToast.hidden = false;
  syncBackgroundAriaHidden();
  if (!skipAnnounce) {
    announceAria(cleanMsg, errorFlag);
  }
  transferToastTimer = window.setTimeout(() => {
    els.transferToast.hidden = true;
    els.transferToast.classList.remove("ok");
    transferToastTimer = null;
    syncBackgroundAriaHidden();
  }, timeout);
}

export function isErrorStatusTarget(target) {
  const statusLine = getEls().statusLine;
  return Boolean(
    statusLine &&
    statusLine.classList.contains("error") &&
    target &&
    typeof statusLine.contains === "function" &&
    statusLine.contains(target)
  );
}

export function isIos() {
  if (typeof navigator === "undefined") {
    return false;
  }
  const ua = navigator.userAgent || "";
  return Boolean(
    /iP(hone|ad|od)/.test(ua) ||
    (/Macintosh/.test(ua) && navigator.maxTouchPoints > 1)
  );
}

export function isWebKit() {
  if (typeof navigator === "undefined") {
    return false;
  }
  const ua = navigator.userAgent || "";
  const isAppleVendor = navigator.vendor === "Apple Computer, Inc.";
  const isSafari = /Safari/.test(ua) &&
    !/Chrome|Chromium|CriOS|FxiOS|EdgiOS|OPiOS|Android/.test(ua);
  return Boolean(isIos() || isAppleVendor || isSafari);
}

export function isStandalonePwa() {
  let standaloneMedia = false;
  try {
    standaloneMedia = Boolean(window.matchMedia &&
      window.matchMedia("(display-mode: standalone)").matches);
  } catch (_err) {
    standaloneMedia = false;
  }
  const iosStandalone = Boolean(typeof navigator !== "undefined" &&
    navigator.standalone === true);
  return standaloneMedia || iosStandalone;
}

export function isNonStandaloneWebKit() {
  return isWebKit() && !isStandalonePwa();
}

export function raceWithTimeout(promise, timeoutMs) {
  return new Promise((resolve) => {
    let settled = false;
    const timer = window.setTimeout(() => {
      if (!settled) {
        settled = true;
        resolve();
      }
    }, Math.max(0, timeoutMs));
    Promise.resolve(promise).then(() => {
      if (!settled) {
        settled = true;
        window.clearTimeout(timer);
        resolve();
      }
    }, () => {
      if (!settled) {
        settled = true;
        window.clearTimeout(timer);
        resolve();
      }
    });
  });
}

export function ensureFsDir(absPath) {
  const fs = getFS();
  if (!fs) {
    throw new Error("Filesystem is not initialized.");
  }
  const parts = absPath.split("/").filter(Boolean);
  let cur = "";
  for (let i = 0; i < parts.length; i += 1) {
    cur += "/" + parts[i];
    try {
      const st = fs.stat(cur);
      if (!fs.isDir(st.mode)) {
        throw new Error("Path exists and is not a directory: " + cur);
      }
    } catch (err) {
      if (err && err.message && err.message.indexOf("not a directory") !== -1) {
        throw err;
      }
      fs.mkdir(cur);
    }
  }
}

export function rmTreeFs(absPath) {
  const fs = getFS();
  if (!fs) {
    return;
  }
  try {
    const st = fs.lstat(absPath);
    if (fs.isDir(st.mode)) {
      const entries = fs.readdir(absPath);
      for (let i = 0; i < entries.length; i += 1) {
        const name = entries[i];
        if (name === "." || name === "..") {
          continue;
        }
        rmTreeFs(absPath + "/" + name);
      }
      fs.rmdir(absPath);
    } else {
      fs.unlink(absPath);
    }
  } catch (_err) {
    // Best-effort cleanup of staged directory.
  }
}
