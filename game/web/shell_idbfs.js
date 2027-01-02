import {
  IDBFS_SYNC_TIMEOUT_MS,
  getEls,
  monotonicNowMs,
  announceAria,
  syncBackgroundAriaHidden,
  isWebKit,
  isStandalonePwa,
  getModule,
  getFS,
} from "./shell_dom.js";

const STORAGE_DISMISSED_KEY = "manaclub_storage_banner_dismissed";
const CONTROL_AND_BIDI_RE = /[\u0000-\u001f\u007f-\u009f\u061c\u200e\u200f\u202a-\u202e\u2066-\u2069]+/g;
const SYNC_POLL_INTERVAL_MS = 25;
const SYNC_RETRY_DELAY_MS = 50;
const RELOAD_FLUSH_TIMEOUT_MS = 1500;
const LOW_QUOTA_TOTAL_BYTES = 20 * 1024 * 1024;
const LOW_QUOTA_REMAINING_BYTES = 5 * 1024 * 1024;
const MAX_ERROR_DETAIL_CHARS = 80;
const MAX_BANNER_TEXT_CHARS = 240;

let initialized = false;
let runtimeInitialized = false;
let zipImportInFlight = false;
let storageBannerDismissed = false;
let storageSyncError = "";
let storageLoadError = "";
let storageErrorDismissed = false;
let storageBannerOverride = null;
let storagePersistAttempted = false;
let storagePersisted = null;
let storageLowQuota = false;
let storageEstimateQuota = null;
let storageEstimateUsage = null;
let shellIdbfsFlush = null;
let syncRetryTimer = null;
let reloadStarted = false;
let deferredFlushPending = false;
let lastDeferredFlushReason = "";
let activeStagedDirChecker = null;
let onBeforeReloadCallback = null;
let dismissBound = false;

function getStorageBannerEl() {
  const els = typeof getEls === "function" ? getEls() : null;
  return (els && els.storageBanner) || document.getElementById("mc-storage-banner");
}

function getStorageBannerTextEl() {
  const els = typeof getEls === "function" ? getEls() : null;
  return (els && els.storageBannerText) || document.getElementById("mc-storage-banner-text");
}

function getStorageDismissEl() {
  const els = typeof getEls === "function" ? getEls() : null;
  return (els && els.storageDismiss) || document.getElementById("mc-storage-dismiss");
}

function resolveFS() {
  if (typeof getFS === "function") {
    const fs = getFS();
    if (fs) {
      return fs;
    }
  }
  return typeof globalThis.FS !== "undefined" ? globalThis.FS : null;
}

function resolveModule() {
  if (typeof getModule === "function") {
    const mod = getModule();
    if (mod) {
      return mod;
    }
  }
  return typeof globalThis.Module !== "undefined" ? globalThis.Module : null;
}

function resolveIDBFS() {
  return typeof globalThis.IDBFS !== "undefined" ? globalThis.IDBFS : null;
}

function focusCanvasSafe() {
  const boot = globalThis.__mcShellBoot;
  if (boot && typeof boot.focusCanvas === "function") {
    boot.focusCanvas();
    return;
  }
  const canvas = document.getElementById("canvas");
  if (!canvas || document.activeElement === canvas) {
    return;
  }
  try {
    canvas.focus({ preventScroll: true });
  } catch (_err) {
    canvas.focus();
  }
}

function sanitizeText(text, maxChars) {
  if (text === undefined || text === null) {
    return "";
  }
  let cleaned = String(text)
    .replace(CONTROL_AND_BIDI_RE, " ")
    .replace(/\s+/g, " ")
    .trim();
  if (cleaned.length > maxChars) {
    let cut = maxChars;
    const code = cleaned.charCodeAt(cut - 1);
    if (code >= 0xd800 && code <= 0xdbff) {
      cut -= 1;
    }
    cleaned = cleaned.slice(0, cut).trim();
  }
  return cleaned;
}

function isNonStandaloneWebKit() {
  return Boolean(isWebKit() && !isStandalonePwa());
}

function extractErrorParts(err) {
  const name = (err && typeof err === "object" && err.name) ? String(err.name) : "";
  const rawMsg = (err && typeof err === "object" && err.message !== undefined)
    ? String(err.message)
    : String(err || "unknown error");
  return { name, rawMsg };
}

function formatSaveSyncError(err) {
  const { name, rawMsg } = extractErrorParts(err);
  const isQuota = name === "QuotaExceededError" ||
    /quota/i.test(name) ||
    /quota/i.test(rawMsg);
  if (isQuota) {
    return "Save sync failed: browser storage is full. Export a backup in Settings before reloading.";
  }
  const detail = sanitizeText(rawMsg || name || "storage error", MAX_ERROR_DETAIL_CHARS) ||
    "storage error";
  return `Save sync failed (${detail}). Export a backup in Settings before reloading.`;
}

function formatLoadSyncError(err) {
  const { name, rawMsg } = extractErrorParts(err);
  const detail = sanitizeText(rawMsg || name || "storage error", MAX_ERROR_DETAIL_CHARS) ||
    "storage error";
  return `Save load failed (${detail}). Existing saves may be unavailable until you reload.`;
}

function reportSaveSyncError(err) {
  const msg = formatSaveSyncError(err);
  const alreadyShown = (storageSyncError === msg && !storageErrorDismissed && !storageBannerOverride);
  storageSyncError = msg;
  storageErrorDismissed = false;
  updateStorageBanner();
  syncBackgroundAriaHidden();
  if (!alreadyShown) {
    announceAria(msg, true);
  }
}

function reportLoadSyncError(err) {
  const msg = formatLoadSyncError(err);
  const alreadyShown = (storageLoadError === msg && !storageErrorDismissed && !storageBannerOverride);
  storageLoadError = msg;
  storageErrorDismissed = false;
  updateStorageBanner();
  syncBackgroundAriaHidden();
  if (!alreadyShown) {
    announceAria(msg, true);
  }
}

function clearSaveSyncError() {
  if (!storageSyncError) {
    return;
  }
  storageSyncError = "";
  if (!storageLoadError) {
    storageErrorDismissed = false;
  }
  updateStorageBanner();
  syncBackgroundAriaHidden();
}

function clearLoadSyncError() {
  if (!storageLoadError) {
    return;
  }
  storageLoadError = "";
  if (!storageSyncError) {
    storageErrorDismissed = false;
  }
  updateStorageBanner();
  syncBackgroundAriaHidden();
}

function handleObservedSyncfsResult(isPopulate, err) {
  if (err) {
    if (isPopulate) {
      reportLoadSyncError(err);
    } else {
      reportSaveSyncError(err);
    }
    return;
  }
  if (isPopulate) {
    // Only clear load errors on successful populate; never clear a write error.
    clearLoadSyncError();
  } else {
    clearSaveSyncError();
  }
}

function consumeEarlyIdbfsErrors() {
  const boot = globalThis.__mcShellBoot;
  let records = [];
  if (boot && typeof boot.getEarlyIdbfsErrors === "function") {
    const raw = boot.getEarlyIdbfsErrors();
    if (Array.isArray(raw)) {
      records = raw.slice();
    } else if (raw && typeof raw === "object") {
      records = [raw];
    }
  } else if (globalThis.__mcEarlyIdbfsError && typeof globalThis.__mcEarlyIdbfsError === "object") {
    records = [globalThis.__mcEarlyIdbfsError];
  }
  for (let i = 0; i < records.length; i += 1) {
    const rec = records[i];
    if (rec && rec.err) {
      handleObservedSyncfsResult(Boolean(rec.populate), rec.err);
    }
  }
  if (records.length > 0 && boot && typeof boot.clearEarlyIdbfsError === "function") {
    boot.clearEarlyIdbfsError();
  }
}

function installIdbfsSyncFailureObserver() {
  globalThis.__mcIdbfsObserverCallback = function (populate, err) {
    handleObservedSyncfsResult(Boolean(populate), err);
  };
  consumeEarlyIdbfsErrors();

  const fs = resolveFS();
  if (!fs || typeof fs.syncfs !== "function" || fs.__mcSyncfsWrapped) {
    return;
  }
  const origSyncfs = fs.syncfs;
  fs.__mcSyncfsWrapped = true;
  fs.syncfs = function (populate, callback) {
    let cbIdx = -1;
    let isPopulate = false;
    if (typeof populate === "function") {
      cbIdx = 0;
      isPopulate = false;
    } else if (typeof callback === "function") {
      cbIdx = 1;
      isPopulate = Boolean(populate);
    }
    if (cbIdx < 0) {
      return origSyncfs.apply(this, arguments);
    }
    const args = Array.prototype.slice.call(arguments);
    const origCallback = args[cbIdx];
    args[cbIdx] = function (err) {
      handleObservedSyncfsResult(isPopulate, err);
      return origCallback.apply(this, arguments);
    };
    try {
      return origSyncfs.apply(this, args);
    } catch (err) {
      handleObservedSyncfsResult(isPopulate, err);
      throw err;
    }
  };
}

function updateStorageBanner() {
  const storageBanner = getStorageBannerEl();
  if (!storageBanner) {
    return;
  }
  const textEl = getStorageBannerTextEl();

  if (storageBannerOverride) {
    if (textEl) {
      textEl.textContent = storageBannerOverride.text;
    }
    storageBanner.classList.toggle("error", Boolean(storageBannerOverride.isError));
    storageBanner.hidden = false;
    return;
  }

  const activeError = storageSyncError || storageLoadError;
  if (activeError) {
    if (storageErrorDismissed) {
      storageBanner.hidden = true;
      storageBanner.classList.remove("error");
      return;
    }
    if (textEl) {
      textEl.textContent = activeError;
    }
    storageBanner.classList.add("error");
    storageBanner.hidden = false;
    return;
  }

  storageBanner.classList.remove("error");
  const nonStandaloneWebKit = isNonStandaloneWebKit();
  const shouldWarn = (nonStandaloneWebKit && storagePersisted !== true) ||
    storagePersisted === false ||
    storageLowQuota;
  if (storageBannerDismissed || !shouldWarn) {
    storageBanner.hidden = true;
    return;
  }
  if (textEl) {
    if (storageLowQuota) {
      textEl.textContent = "Low browser storage space. Export a save backup from Settings to avoid losing progress.";
    } else if (nonStandaloneWebKit) {
      textEl.textContent = "Safari may clear saves after 7 days. Add to Home Screen or export a backup.";
    } else {
      textEl.textContent = "Browser storage is not persistent. Export a save backup from Settings regularly.";
    }
  }
  storageBanner.hidden = false;
}

export function showStorageBanner(text, isError) {
  const cleanText = sanitizeText(text, MAX_BANNER_TEXT_CHARS);
  if (!cleanText) {
    return;
  }
  const errorFlag = Boolean(isError);
  const changed = !storageBannerOverride ||
    storageBannerOverride.text !== cleanText ||
    storageBannerOverride.isError !== errorFlag;
  storageBannerOverride = { text: cleanText, isError: errorFlag };
  updateStorageBanner();
  syncBackgroundAriaHidden();
  if (changed) {
    announceAria(cleanText, errorFlag);
  }
}

export function hideStorageBanner() {
  if (storageBannerOverride) {
    storageBannerOverride = null;
  } else if (storageSyncError || storageLoadError) {
    storageErrorDismissed = true;
  }
  updateStorageBanner();
  syncBackgroundAriaHidden();
}

function checkStorageEstimate() {
  if (!navigator.storage || typeof navigator.storage.estimate !== "function") {
    return Promise.resolve();
  }
  return navigator.storage.estimate().then((est) => {
    if (est && typeof est.quota === "number" && est.quota > 0) {
      const usage = typeof est.usage === "number" ? est.usage : 0;
      const remaining = est.quota - usage;
      storageEstimateQuota = est.quota;
      storageEstimateUsage = usage;
      storageLowQuota = (est.quota < LOW_QUOTA_TOTAL_BYTES) ||
        (remaining < LOW_QUOTA_REMAINING_BYTES);
      updateStorageBanner();
    }
  }).catch(() => {});
}

function bindStorageDismiss() {
  if (dismissBound) {
    return;
  }
  const storageDismiss = getStorageDismissEl();
  if (!storageDismiss) {
    return;
  }
  dismissBound = true;
  storageDismiss.addEventListener("click", () => {
    if (storageBannerOverride) {
      storageBannerOverride = null;
      updateStorageBanner();
      syncBackgroundAriaHidden();
      focusCanvasSafe();
      return;
    }
    if (storageSyncError || storageLoadError) {
      storageErrorDismissed = true;
      updateStorageBanner();
      syncBackgroundAriaHidden();
      focusCanvasSafe();
      return;
    }
    storageBannerDismissed = true;
    const storageBanner = getStorageBannerEl();
    if (storageBanner) {
      storageBanner.hidden = true;
    }
    try {
      window.localStorage.setItem(STORAGE_DISMISSED_KEY, "1");
    } catch (_err) {
      // Ignore storage errors (e.g. Safari private browsing).
    }
    syncBackgroundAriaHidden();
    focusCanvasSafe();
  });
}

export function requestPersistentStorageIfNeeded(force) {
  if (!navigator.storage) {
    updateStorageBanner();
    return Promise.resolve(false);
  }
  checkStorageEstimate();
  if (storagePersisted === true) {
    return Promise.resolve(true);
  }
  if (force) {
    storagePersistAttempted = false;
  }
  if (storagePersistAttempted) {
    return Promise.resolve(Boolean(storagePersisted));
  }
  storagePersistAttempted = true;
  const checkPromise = (typeof navigator.storage.persisted === "function")
    ? navigator.storage.persisted().catch(() => false)
    : Promise.resolve(false);
  return checkPromise.then((alreadyPersisted) => {
    if (alreadyPersisted) {
      storagePersisted = true;
      updateStorageBanner();
      return true;
    }
    if (typeof navigator.storage.persist !== "function") {
      storagePersisted = false;
      updateStorageBanner();
      return false;
    }
    return navigator.storage.persist().then((granted) => {
      storagePersisted = Boolean(granted);
      updateStorageBanner();
      return storagePersisted;
    }, () => {
      storagePersisted = false;
      updateStorageBanner();
      return false;
    });
  });
}

function hasIdbfsSaveMount() {
  try {
    const fs = resolveFS();
    const idbfs = resolveIDBFS();
    if (!fs || !idbfs || typeof fs.analyzePath !== "function") {
      return false;
    }
    const analysis = fs.analyzePath("/save");
    const node = analysis && analysis.object;
    return Boolean(node && node.mount && node.mount.type === idbfs);
  } catch (_err) {
    return false;
  }
}

function getActiveFsSyncRequests() {
  const fs = resolveFS();
  if (!fs || typeof fs.syncFSRequests !== "number") {
    return 0;
  }
  return fs.syncFSRequests > 0 ? fs.syncFSRequests : 0;
}

function raceWithTimeout(promise, timeoutMs) {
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

function waitDelay(ms) {
  return new Promise((resolve) => {
    window.setTimeout(resolve, Math.max(0, ms));
  });
}

export function awaitPendingIdbfsSync(timeoutMs) {
  const limit = typeof timeoutMs === "number" ? timeoutMs : IDBFS_SYNC_TIMEOUT_MS;
  const deadline = monotonicNowMs() + limit;
  const seenBareThenables = (typeof WeakSet === "function") ? new WeakSet() : null;

  function step() {
    const remaining = deadline - monotonicNowMs();
    if (remaining <= 0) {
      return Promise.resolve();
    }
    const syncRef = globalThis.__labradorIdbfsSync;
    if (syncRef && typeof syncRef.then === "function") {
      if (seenBareThenables && seenBareThenables.has(syncRef)) {
        if (getActiveFsSyncRequests() > 0) {
          return waitDelay(Math.min(SYNC_POLL_INTERVAL_MS, remaining)).then(step);
        }
        return Promise.resolve();
      }
      if (seenBareThenables) {
        seenBareThenables.add(syncRef);
      }
      return raceWithTimeout(syncRef, remaining).then(step);
    }
    if (syncRef && typeof syncRef === "object" &&
        syncRef.promise && typeof syncRef.promise.then === "function") {
      const seenPromise = syncRef.promise;
      return raceWithTimeout(seenPromise, remaining).then(() => {
        const nextRef = globalThis.__labradorIdbfsSync;
        if ((nextRef && (nextRef.inFlight || nextRef.pending ||
            (nextRef.promise && nextRef.promise !== seenPromise))) ||
            getActiveFsSyncRequests() > 0) {
          return step();
        }
        return undefined;
      });
    }
    if (shellIdbfsFlush) {
      return raceWithTimeout(shellIdbfsFlush, remaining).then(step);
    }
    if ((syncRef && typeof syncRef === "object" && (syncRef.inFlight || syncRef.pending)) ||
        getActiveFsSyncRequests() > 0) {
      return waitDelay(Math.min(SYNC_POLL_INTERVAL_MS, remaining)).then(step);
    }
    return Promise.resolve();
  }

  return step();
}

function drainIdbfsCallbacks(syncState, ok, message) {
  if (!syncState || !Array.isArray(syncState.callbacks) || syncState.callbacks.length === 0) {
    return;
  }
  if (typeof syncState.notify === "function") {
    try {
      syncState.notify(ok, message);
    } catch (err) {
      console.error("IDBFS sync notify failed:", err);
    }
    return;
  }
  const mod = resolveModule();
  let resolveFn = null;
  if (mod && typeof mod.getWasmTableEntry === "function") {
    resolveFn = mod.getWasmTableEntry;
  } else if (typeof globalThis.getWasmTableEntry === "function") {
    resolveFn = globalThis.getWasmTableEntry;
  } else if (mod && mod.wasmTable && typeof mod.wasmTable.get === "function") {
    resolveFn = (idx) => mod.wasmTable.get(idx);
  }
  if (!resolveFn) {
    // Leave callbacks intact for the next labrador_sync_idbfs_save() drain.
    console.warn("Deferring IDBFS callbacks: WASM table resolver unavailable.");
    return;
  }
  const pendingCallbacks = syncState.callbacks.splice(0, syncState.callbacks.length);
  const msg = message ? String(message) : "";
  const lenFn = (mod && typeof mod.lengthBytesUTF8 === "function")
    ? mod.lengthBytesUTF8
    : (typeof globalThis.lengthBytesUTF8 === "function" ? globalThis.lengthBytesUTF8 : null);
  const writeFn = (mod && typeof mod.stringToUTF8 === "function")
    ? mod.stringToUTF8
    : (typeof globalThis.stringToUTF8 === "function" ? globalThis.stringToUTF8 : null);
  const mallocFn = (mod && typeof mod._malloc === "function")
    ? mod._malloc
    : (typeof globalThis._malloc === "function" ? globalThis._malloc : null);
  const freeFn = (mod && typeof mod._free === "function")
    ? mod._free
    : (typeof globalThis._free === "function" ? globalThis._free : null);
  let ptr = 0;
  if (msg && lenFn && writeFn && mallocFn && freeFn) {
    const bytes = lenFn(msg) + 1;
    ptr = mallocFn(bytes);
    if (ptr) {
      writeFn(msg, ptr, bytes);
    }
  }
  try {
    for (let i = 0; i < pendingCallbacks.length; i += 1) {
      const fn = resolveFn(pendingCallbacks[i]);
      if (typeof fn === "function") {
        fn(ok ? 1 : 0, ptr || 0);
      }
    }
  } finally {
    if (ptr && freeFn) {
      freeFn(ptr);
    }
  }
}

function ensureSharedIdbfsSyncState() {
  let syncState = globalThis.__labradorIdbfsSync;
  if (!syncState || typeof syncState !== "object" || typeof syncState.then === "function") {
    syncState = {
      inFlight: false,
      pending: false,
      callbacks: [],
      promise: null,
    };
    globalThis.__labradorIdbfsSync = syncState;
  } else if (!Array.isArray(syncState.callbacks)) {
    syncState.callbacks = [];
  }
  return syncState;
}

function isExplicitZipCleanupReason(reason) {
  return reason === "zip_rollback" ||
    reason === "zip_cleanup" ||
    reason === "zip_eviction" ||
    reason === "orphan_cleanup";
}

function scheduleSyncRetry(reason) {
  if (syncRetryTimer !== null) {
    return;
  }
  syncRetryTimer = window.setTimeout(() => {
    syncRetryTimer = null;
    if (!runtimeInitialized || !hasIdbfsSaveMount()) {
      return;
    }
    if (zipImportInFlight) {
      deferredFlushPending = true;
      lastDeferredFlushReason = reason || lastDeferredFlushReason || "retry_after_zip";
      return;
    }
    const syncState = globalThis.__labradorIdbfsSync;
    if ((syncState && syncState.pending) || deferredFlushPending) {
      void flushIdbfsDefensively(reason || "retry_after_busy");
    }
  }, SYNC_RETRY_DELAY_MS);
}

export function isZipImportInFlight() {
  return zipImportInFlight;
}

export function setZipImportInFlight(inFlight) {
  const next = Boolean(inFlight);
  const wasInFlight = zipImportInFlight;
  zipImportInFlight = next;
  if (wasInFlight && !next && deferredFlushPending) {
    const reason = lastDeferredFlushReason || "deferred_after_zip";
    deferredFlushPending = false;
    lastDeferredFlushReason = "";
    void flushIdbfsDefensively(reason);
  }
}

export function flushIdbfsDefensively(reason) {
  const reasonLabel = reason ? String(reason) : "";
  if (!runtimeInitialized || !hasIdbfsSaveMount()) {
    return Promise.resolve();
  }
  if (zipImportInFlight && !isExplicitZipCleanupReason(reasonLabel)) {
    // Do not flush half-extracted unvalidated .incoming_ files into IndexedDB.
    deferredFlushPending = true;
    lastDeferredFlushReason = reasonLabel || "deferred_during_zip";
    return Promise.resolve();
  }
  const fs = resolveFS();
  if (!fs || typeof fs.syncfs !== "function") {
    return Promise.resolve();
  }

  const syncState = ensureSharedIdbfsSyncState();
  if (syncState.inFlight) {
    syncState.pending = true;
    return awaitPendingIdbfsSync(IDBFS_SYNC_TIMEOUT_MS);
  }
  if (shellIdbfsFlush) {
    syncState.pending = true;
    return shellIdbfsFlush;
  }

  if (isExplicitZipCleanupReason(reasonLabel)) {
    deferredFlushPending = false;
    lastDeferredFlushReason = "";
  }

  let syncDone = false;
  let wrappedFlush = null;
  const deadline = monotonicNowMs() + IDBFS_SYNC_TIMEOUT_MS;

  const rawFlush = new Promise((resolve) => {
    function finish(ok, message, preservePending) {
      if (syncDone) {
        return;
      }
      syncDone = true;
      syncState.inFlight = false;
      if (!preservePending) {
        syncState.pending = false;
      }
      if (wrappedFlush && shellIdbfsFlush === wrappedFlush) {
        shellIdbfsFlush = null;
      }
      if (wrappedFlush && syncState.promise === wrappedFlush) {
        syncState.promise = null;
      }
      if (!preservePending) {
        drainIdbfsCallbacks(syncState, ok, message);
      }
      resolve();
    }

    function waitForIdleAndRun(lastOk, lastMsg) {
      if (syncDone) {
        return;
      }
      if (zipImportInFlight && !isExplicitZipCleanupReason(reasonLabel)) {
        deferredFlushPending = true;
        lastDeferredFlushReason = reasonLabel || "deferred_during_zip";
        finish(lastOk, lastMsg, true);
        return;
      }
      if (syncState.inFlight) {
        // Another caller started a sync while we waited; keep pending true.
        syncState.pending = true;
        scheduleSyncRetry(reasonLabel || "retry_after_inflight");
        finish(lastOk, lastMsg, true);
        return;
      }
      const activeRequests = getActiveFsSyncRequests();
      if (activeRequests > 0) {
        const remaining = deadline - monotonicNowMs();
        if (remaining <= 0) {
          // Never drop pending when FS.syncFSRequests > 0; retry shortly.
          syncState.pending = true;
          scheduleSyncRetry(reasonLabel || "retry_after_busy");
          finish(lastOk, lastMsg, true);
          return;
        }
        syncState.pending = true;
        window.setTimeout(() => {
          waitForIdleAndRun(lastOk, lastMsg);
        }, Math.min(SYNC_POLL_INTERVAL_MS, remaining));
        return;
      }
      runSync();
    }

    function runSync() {
      syncState.inFlight = true;
      syncState.pending = false;
      try {
        fs.syncfs(false, (err) => {
          syncState.inFlight = false;
          const ok = !err;
          const msg = err ? String(err.message !== undefined ? err.message : err) : "";
          if (err) {
            console.error("Defensive IDBFS flush failed:", err);
            reportSaveSyncError(err);
          } else {
            clearSaveSyncError();
          }
          if (syncState.pending) {
            if (getActiveFsSyncRequests() > 0) {
              waitForIdleAndRun(ok, msg);
              return;
            }
            if (zipImportInFlight && !isExplicitZipCleanupReason(reasonLabel)) {
              deferredFlushPending = true;
              lastDeferredFlushReason = reasonLabel || "deferred_during_zip";
              finish(ok, msg, true);
              return;
            }
            runSync();
            return;
          }
          finish(ok, msg, false);
        });
      } catch (err) {
        syncState.inFlight = false;
        console.error("Defensive IDBFS flush threw:", err);
        reportSaveSyncError(err);
        finish(false, err ? String(err.message !== undefined ? err.message : err) : "IDBFS flush threw.", false);
      }
    }

    if (getActiveFsSyncRequests() > 0) {
      syncState.pending = true;
      waitForIdleAndRun(true, "");
    } else {
      runSync();
    }
  });

  if (!syncDone) {
    wrappedFlush = rawFlush;
    shellIdbfsFlush = wrappedFlush;
    syncState.promise = wrappedFlush;
  }
  return rawFlush;
}

export function flushAndReload() {
  if (typeof onBeforeReloadCallback === "function") {
    try {
      onBeforeReloadCallback();
    } catch (_err) {
      // Ignore pre-reload hook failures.
    }
  }
  if (reloadStarted) {
    return;
  }
  reloadStarted = true;
  if (!runtimeInitialized) {
    window.location.reload();
    return;
  }
  awaitPendingIdbfsSync(IDBFS_SYNC_TIMEOUT_MS).then(() => {
    const syncState = globalThis.__labradorIdbfsSync;
    if (syncState && typeof syncState === "object" && syncState.inFlight) {
      return undefined;
    }
    return raceWithTimeout(flushIdbfsDefensively("reload"), RELOAD_FLUSH_TIMEOUT_MS);
  }).then(() => {
    window.location.reload();
  });
}

export function rmTreeFs(absPath) {
  const fs = resolveFS();
  if (!fs || typeof fs.lstat !== "function" || !absPath) {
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
        rmTreeFs(`${absPath}/${name}`);
      }
      fs.rmdir(absPath);
    } else {
      fs.unlink(absPath);
    }
  } catch (_err) {
    // Best-effort cleanup of staged directory.
  }
}

export function cleanupOrphanPackStagingDirs(isActiveStagedDirFn) {
  if (zipImportInFlight) {
    return;
  }
  const fs = resolveFS();
  if (!fs || typeof fs.readdir !== "function" || typeof fs.lstat !== "function") {
    return;
  }
  const packsRoot = "/save/ManaClub/packs";
  let entries;
  try {
    const st = fs.stat(packsRoot);
    if (!fs.isDir(st.mode)) {
      return;
    }
    entries = fs.readdir(packsRoot);
  } catch (_err) {
    return;
  }
  const checker = typeof isActiveStagedDirFn === "function"
    ? isActiveStagedDirFn
    : activeStagedDirChecker;
  let removedAny = false;
  for (let i = 0; i < entries.length; i += 1) {
    const name = entries[i];
    if (name === "." || name === "..") {
      continue;
    }
    if (name.indexOf(".incoming_") !== 0 &&
        name.indexOf(".staging_") !== 0 &&
        name.indexOf(".old_") !== 0) {
      continue;
    }
    const fullPath = `${packsRoot}/${name}`;
    if (checker && checker(fullPath)) {
      continue;
    }
    rmTreeFs(fullPath);
    removedAny = true;
  }
  if (removedAny) {
    void flushIdbfsDefensively("orphan_cleanup");
  }
}

export function getStorageStatus() {
  return {
    runtimeInitialized,
    idbfsMounted: hasIdbfsSaveMount(),
    zipImportInFlight,
    persisted: storagePersisted,
    lowQuota: storageLowQuota,
    quotaBytes: storageEstimateQuota,
    usageBytes: storageEstimateUsage,
    bannerDismissed: storageBannerDismissed,
    hasLoadError: Boolean(storageLoadError),
    hasWriteError: Boolean(storageSyncError),
    loadError: storageLoadError,
    writeError: storageSyncError,
    syncRequests: getActiveFsSyncRequests(),
    deferredFlushPending,
  };
}

export function initIdbfs(options) {
  const opts = options || {};
  if (typeof opts.isActiveStagedDir === "function") {
    activeStagedDirChecker = opts.isActiveStagedDir;
  }
  if (typeof opts.onBeforeReload === "function") {
    onBeforeReloadCallback = opts.onBeforeReload;
  }
  bindStorageDismiss();

  if (initialized) {
    return;
  }
  initialized = true;

  try {
    storageBannerDismissed = window.localStorage.getItem(STORAGE_DISMISSED_KEY) === "1";
  } catch (_err) {
    storageBannerDismissed = false;
  }

  // Register observer callback and consume any early populate/write errors
  // captured by shell.js's preRun hook before idbfs_mount.js executed.
  installIdbfsSyncFailureObserver();
  updateStorageBanner();
  void requestPersistentStorageIfNeeded(false);

  const boot = globalThis.__mcShellBoot;
  if (boot && typeof boot.onPreRun === "function") {
    boot.onPreRun(() => {
      installIdbfsSyncFailureObserver();
    });
  }

  const onReady = () => {
    runtimeInitialized = true;
    installIdbfsSyncFailureObserver();
    updateStorageBanner();
    if (!storagePersisted) {
      void requestPersistentStorageIfNeeded(true);
    }
    cleanupOrphanPackStagingDirs();
  };

  if (boot && typeof boot.onRuntimeInitialized === "function") {
    boot.onRuntimeInitialized(onReady);
  }
}
