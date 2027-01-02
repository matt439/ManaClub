// ManaClub web bridge: defines window.ManaClubBridge, handles save import/export,
// clipboard/modal transfer helpers, drag-and-drop #mc-drop-overlay, #mc-zip-input,
// pack ZIP queue (cap 8 with cleanup + IDBFS flush on eviction), and lazy-loads
// ./shell_zip.js ONLY on first ZIP pick or drop.

import {
  getEls,
  utf8ByteLength,
  announceAria as defaultAnnounceAria,
  showTransferToast as defaultShowTransferToast,
  isWebKit,
  isStandalonePwa,
  getFS
} from "./shell_dom.js";

const MAX_SAVE_JSON_BYTES = 1024 * 1024;
const MAX_ZIP_QUEUE_LEN = 8;
const EXPORT_REVOKE_DELAY_MS = 30000;
const MAX_TOAST_TEXT_CHARS = 180;
const HAPTIC_MIN_MS = 10;
const HAPTIC_MAX_MS = 200;
const HAPTIC_COOLDOWN_MS = 80;
const CONTROL_AND_BIDI_RE = /[\u0000-\u001f\u007f-\u009f\u061c\u200e\u200f\u202a-\u202e\u2066-\u2069]+/g;

let bridgeInitialized = false;
let pendingPackZipQueue = [];
let activeFileHandler = null;
let activeCancelHandler = null;
let dragDepth = 0;
let zipModulePromise = null;
let localZipImportInFlight = false;
let lastVibrateAtMs = 0;

function sanitizeDisplayText(text, maxChars) {
  if (text === undefined || text === null) {
    return "";
  }
  const limit = (typeof maxChars === "number" && maxChars > 0) ? maxChars : MAX_TOAST_TEXT_CHARS;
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

function sanitizeDownloadFilename(rawName) {
  let name = typeof rawName === "string" ? rawName : "";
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
  let stem = dotIdx >= 0 ? name.slice(0, dotIdx) : name;
  while (stem.length > 0 && stem.charCodeAt(stem.length - 1) === 0x20) {
    stem = stem.slice(0, -1);
  }
  if (/^(CON|PRN|AUX|NUL|CONIN\$|CONOUT\$|COM[1-9]|LPT[1-9])$/.test(stem.toUpperCase())) {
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

function defaultRmTreeFs(absPath) {
  const FS = getFS();
  if (!FS || typeof FS.lstat !== "function") {
    return;
  }
  try {
    const st = FS.lstat(absPath);
    if (FS.isDir(st.mode)) {
      const entries = FS.readdir(absPath);
      for (let i = 0; i < entries.length; i += 1) {
        const name = entries[i];
        if (name === "." || name === "..") {
          continue;
        }
        defaultRmTreeFs(absPath + "/" + name);
      }
      FS.rmdir(absPath);
    } else {
      FS.unlink(absPath);
    }
  } catch (_err) {
    // Best-effort cleanup of staged directory.
  }
}

function readFileAsText(file, onDone, onError) {
  if (typeof file.text === "function") {
    file.text().then(onDone).catch((err) => {
      console.error("Failed to read imported save file:", err);
      onError("Failed to read save file.");
    });
    return;
  }
  const reader = new FileReader();
  reader.onload = () => {
    if (typeof reader.result === "string") {
      onDone(reader.result);
    }
  };
  reader.onerror = () => {
    console.error("Failed to read imported save file:", reader.error);
    onError("Failed to read save file.");
  };
  reader.readAsText(file);
}

function eventHasFiles(event) {
  const dt = event && event.dataTransfer;
  if (!dt || !dt.types) {
    return false;
  }
  for (let i = 0; i < dt.types.length; i += 1) {
    if (dt.types[i] === "Files") {
      return true;
    }
  }
  return false;
}

function loadZipModule() {
  if (!zipModulePromise) {
    zipModulePromise = import("./shell_zip.js").catch((err) => {
      zipModulePromise = null;
      throw err;
    });
  }
  return zipModulePromise;
}

export function getActiveStagedDirs() {
  const dirs = [];
  for (let i = 0; i < pendingPackZipQueue.length; i += 1) {
    const evt = pendingPackZipQueue[i];
    if (evt && evt.stagedDir) {
      dirs.push(evt.stagedDir);
    }
  }
  return dirs;
}

export function initBridge(deps = {}) {
  if (bridgeInitialized) {
    return window.ManaClubBridge;
  }
  bridgeInitialized = true;

  const els = getEls();
  const fileInput = els.fileInput || document.getElementById("mc-file-input");
  const zipInput = els.zipInput || document.getElementById("mc-zip-input");
  const dropOverlay = els.dropOverlay || document.getElementById("mc-drop-overlay");
  const modalBackdrop = els.modalBackdrop || document.getElementById("mc-modal-backdrop");

  const openTextModal = typeof deps.openTextModal === "function"
    ? deps.openTextModal
    : () => {};
  const announceAria = typeof deps.announceAria === "function"
    ? deps.announceAria
    : defaultAnnounceAria;
  const showTransferToast = typeof deps.showTransferToast === "function"
    ? deps.showTransferToast
    : defaultShowTransferToast;
  const flushIdbfsDefensively = typeof deps.flushIdbfsDefensively === "function"
    ? deps.flushIdbfsDefensively
    : () => Promise.resolve();
  const setZipImportInFlight = typeof deps.setZipImportInFlight === "function"
    ? deps.setZipImportInFlight
    : (v) => {
        localZipImportInFlight = Boolean(v);
      };
  const isZipImportInFlight = typeof deps.isZipImportInFlight === "function"
    ? deps.isZipImportInFlight
    : () => localZipImportInFlight;
  const rmTreeFs = typeof deps.rmTreeFs === "function"
    ? deps.rmTreeFs
    : defaultRmTreeFs;
  const isModalOpen = typeof deps.isModalOpen === "function"
    ? deps.isModalOpen
    : () => Boolean(modalBackdrop && !modalBackdrop.hidden);
  const isRotateOverlayActive = typeof deps.isRotateOverlayActive === "function"
    ? deps.isRotateOverlayActive
    : () => false;
  const isNonStandaloneWebKitFn = typeof deps.isNonStandaloneWebKit === "function"
    ? deps.isNonStandaloneWebKit
    : () => isWebKit() && !isStandalonePwa();
  const requestStoragePersistenceFn = typeof deps.requestStoragePersistence === "function"
    ? deps.requestStoragePersistence
    : (typeof deps.requestPersistentStorageIfNeeded === "function"
      ? deps.requestPersistentStorageIfNeeded
      : () => Promise.resolve(false));
  const getStorageStatus = typeof deps.getStorageStatus === "function"
    ? deps.getStorageStatus
    : () => null;
  const focusCanvas = typeof deps.focusCanvas === "function"
    ? deps.focusCanvas
    : () => {
        if (window.__mcShellBoot && typeof window.__mcShellBoot.focusCanvas === "function") {
          window.__mcShellBoot.focusCanvas();
          return;
        }
        const c = els.canvas || document.getElementById("canvas");
        if (c && document.activeElement !== c) {
          try {
            c.focus({ preventScroll: true });
          } catch (_err) {
            c.focus();
          }
        }
      };

  let runtimeReady = false;
  if (window.__mcShellBoot && typeof window.__mcShellBoot.onRuntimeInitialized === "function") {
    window.__mcShellBoot.onRuntimeInitialized(() => {
      runtimeReady = true;
    });
  } else {
    const fs = getFS();
    runtimeReady = Boolean(fs && typeof fs.writeFile === "function");
  }

  // Expose active-staged-dir check so orphan cleanup in shell_idbfs.js never removes queued imports.
  globalThis.__mcIsActiveStagedDir = (absPath) => {
    for (let i = 0; i < pendingPackZipQueue.length; i += 1) {
      if (pendingPackZipQueue[i] && pendingPackZipQueue[i].stagedDir === absPath) {
        return true;
      }
    }
    return false;
  };

  function requestPersistenceIfNeeded() {
    const status = getStorageStatus();
    if (status && status.persisted === true) {
      return Promise.resolve(true);
    }
    return requestStoragePersistenceFn();
  }

  function enqueuePackZipEvent(evt) {
    if (pendingPackZipQueue.length >= MAX_ZIP_QUEUE_LEN) {
      const dropped = pendingPackZipQueue.shift();
      if (dropped && dropped.stagedDir) {
        rmTreeFs(dropped.stagedDir);
        Promise.resolve(flushIdbfsDefensively("zip_eviction")).catch(() => {});
      }
    }
    pendingPackZipQueue.push(evt);
  }

  function reportPackZipError(message) {
    const msg = sanitizeDisplayText(message || "Pack ZIP import failed.", MAX_TOAST_TEXT_CHARS) ||
      "Pack ZIP import failed.";
    enqueuePackZipEvent({ ok: false, error: msg, announced: true });
    showTransferToast(msg, true);
  }

  function cleanupFileListeners() {
    if (!fileInput) {
      return;
    }
    if (activeFileHandler) {
      fileInput.removeEventListener("change", activeFileHandler);
      activeFileHandler = null;
    }
    if (activeCancelHandler) {
      fileInput.removeEventListener("cancel", activeCancelHandler);
      activeCancelHandler = null;
    }
  }

  function hideDropOverlay() {
    dragDepth = 0;
    if (dropOverlay) {
      dropOverlay.hidden = true;
    }
  }

  function dispatchPackZipFile(file) {
    if (!file) {
      return;
    }
    if (isZipImportInFlight()) {
      showTransferToast("Pack import already in progress.", true);
      return;
    }
    const FS = getFS();
    if (!runtimeReady && (!FS || typeof FS.writeFile !== "function")) {
      reportPackZipError("Wait for ManaClub to finish loading before importing a pack.");
      return;
    }

    loadZipModule()
      .then((zipMod) => {
        return zipMod.handlePackZipFile(file, {
          enqueuePackZipEvent,
          setZipImportInFlight,
          isZipImportInFlight,
          flushIdbfsDefensively,
          announceAria,
          showTransferToast,
          rmTreeFs,
          FS: getFS(),
          onDone: () => {
            if (!isModalOpen() && !isRotateOverlayActive()) {
              focusCanvas();
            }
          }
        });
      })
      .catch((err) => {
        reportPackZipError(
          "Failed to load ZIP importer: " + (err && err.message ? err.message : String(err))
        );
        if (!isModalOpen() && !isRotateOverlayActive()) {
          focusCanvas();
        }
      });
  }

  if (zipInput) {
    zipInput.addEventListener("change", () => {
      const file = zipInput.files && zipInput.files[0];
      zipInput.value = "";
      if (file) {
        dispatchPackZipFile(file);
      } else {
        focusCanvas();
      }
    });
    zipInput.addEventListener("cancel", () => {
      zipInput.value = "";
      focusCanvas();
    });
  }

  window.addEventListener("dragenter", (event) => {
    if (!eventHasFiles(event)) {
      return;
    }
    event.preventDefault();
    if (isModalOpen()) {
      return;
    }
    dragDepth += 1;
    if (dropOverlay) {
      dropOverlay.hidden = false;
    }
  });
  window.addEventListener("dragover", (event) => {
    if (!eventHasFiles(event)) {
      return;
    }
    event.preventDefault();
    if (event.dataTransfer) {
      event.dataTransfer.dropEffect = isModalOpen() ? "none" : "copy";
    }
  });
  window.addEventListener("dragleave", (event) => {
    if (dragDepth > 0) {
      dragDepth -= 1;
    }
    if (dragDepth === 0 || !event.relatedTarget) {
      hideDropOverlay();
    }
  });
  window.addEventListener("drop", (event) => {
    if (!eventHasFiles(event)) {
      hideDropOverlay();
      return;
    }
    event.preventDefault();
    hideDropOverlay();
    if (isModalOpen()) {
      return;
    }
    const files = event.dataTransfer && event.dataTransfer.files;
    if (!files || files.length === 0) {
      return;
    }
    if (files.length > 1) {
      reportPackZipError("Drop a single .zip pack archive at a time.");
      return;
    }
    dispatchPackZipFile(files[0]);
  });
  function stopVibrate() {
    if (typeof navigator === "undefined" || typeof navigator.vibrate !== "function") {
      return;
    }
    if (navigator.userActivation && !navigator.userActivation.hasBeenActive) {
      return;
    }
    if (lastVibrateAtMs === 0) {
      return;
    }
    try {
      navigator.vibrate(0);
    } catch (_err) {
      // Ignore blocked or unsupported vibration cancellation.
    }
  }

  function vibrate(durationMs, intensity) {
    if (typeof navigator === "undefined" || typeof navigator.vibrate !== "function") {
      return false;
    }
    if (typeof document !== "undefined" && document.hidden) {
      return false;
    }
    if (navigator.userActivation && !navigator.userActivation.hasBeenActive) {
      return false;
    }
    const rawMs = Number(durationMs);
    if (!Number.isFinite(rawMs) || rawMs <= 0) {
      return false;
    }
    const rawIntensity = (intensity === undefined) ? 0.5 : Number(intensity);
    if (!Number.isFinite(rawIntensity) || rawIntensity <= 0) {
      return false;
    }
    const now = Date.now();
    if (now - lastVibrateAtMs < HAPTIC_COOLDOWN_MS) {
      return false;
    }
    const clampedMs = Math.max(HAPTIC_MIN_MS, Math.min(HAPTIC_MAX_MS, Math.round(rawMs)));
    lastVibrateAtMs = now;
    try {
      return Boolean(navigator.vibrate(clampedMs));
    } catch (_err) {
      return false;
    }
  }

  window.addEventListener("blur", () => {
    hideDropOverlay();
    stopVibrate();
  });
  document.addEventListener("visibilitychange", () => {
    if (document.hidden) {
      stopVibrate();
    }
  });

  window.ManaClubBridge = {
    isNonStandaloneWebKit: isNonStandaloneWebKitFn,
    requestStoragePersistence: requestStoragePersistenceFn,
    announce: announceAria,
    vibrate: vibrate,
    stopVibrate: stopVibrate,

    requestImportPackZip: function () {
      if (!zipInput) {
        return false;
      }
      requestPersistenceIfNeeded();
      zipInput.value = "";
      zipInput.click();
      return true;
    },

    pollPackZipImport: function () {
      return pendingPackZipQueue.length > 0 ? pendingPackZipQueue.shift() : null;
    },

    exportSaveJson: function (filename, jsonText) {
      requestPersistenceIfNeeded();
      const safeName = sanitizeDownloadFilename(filename);
      const payload = typeof jsonText === "string" ? jsonText : String(jsonText || "");
      const blob = new Blob([payload], { type: "application/json;charset=utf-8" });

      const triggerAnchorDownload = () => {
        const url = URL.createObjectURL(blob);
        const link = document.createElement("a");
        link.href = url;
        link.download = safeName;
        link.rel = "noopener";
        link.hidden = true;
        document.body.appendChild(link);
        link.click();
        window.setTimeout(() => {
          URL.revokeObjectURL(url);
          if (link.parentNode) {
            link.parentNode.removeChild(link);
          }
        }, EXPORT_REVOKE_DELAY_MS);
      };

      if (typeof File === "function" &&
          typeof navigator !== "undefined" &&
          typeof navigator.share === "function" &&
          typeof navigator.canShare === "function") {
        try {
          const shareFile = new File([blob], safeName, { type: "application/json" });
          if (navigator.canShare({ files: [shareFile] })) {
            navigator.share({ files: [shareFile], title: safeName }).catch((err) => {
              if (err && err.name === "AbortError") {
                return;
              }
              triggerAnchorDownload();
            });
            return true;
          }
        } catch (_err) {
          // Fall through to anchor download.
        }
      }
      triggerAnchorDownload();
      return true;
    },

    requestImportSaveJson: function (onDone) {
      if (typeof onDone !== "function" || !fileInput) {
        return false;
      }
      requestPersistenceIfNeeded();
      cleanupFileListeners();
      activeFileHandler = () => {
        cleanupFileListeners();
        const file = fileInput.files && fileInput.files[0];
        fileInput.value = "";
        if (!file) {
          focusCanvas();
          return;
        }
        if (file.size > MAX_SAVE_JSON_BYTES) {
          showTransferToast("Save file is too large (max 1 MB).", true);
          console.error("Rejected save import exceeding 1 MiB:", file.size);
          focusCanvas();
          return;
        }
        readFileAsText(
          file,
          (text) => {
            if (text.length > MAX_SAVE_JSON_BYTES || utf8ByteLength(text) > MAX_SAVE_JSON_BYTES) {
              showTransferToast("Save file is too large (max 1 MB).", true);
              console.error("Rejected decoded save import exceeding 1 MiB.");
              return;
            }
            onDone(text);
          },
          (errMsg) => {
            showTransferToast(errMsg, true);
          }
        );
      };
      activeCancelHandler = () => {
        cleanupFileListeners();
        fileInput.value = "";
        focusCanvas();
      };
      fileInput.value = "";
      fileInput.addEventListener("change", activeFileHandler);
      fileInput.addEventListener("cancel", activeCancelHandler);
      fileInput.click();
      return true;
    },

    copyText: function (text) {
      const value = typeof text === "string" ? text : String(text || "");
      const openCopyFallback = () => {
        openTextModal({
          title: "Copy Deck Code",
          initialText: value,
          readOnly: true,
          hint: "Clipboard blocked. Tap Copy or select the code below.",
          submitLabel: "Select All"
        });
      };
      if (navigator.clipboard && window.isSecureContext &&
          typeof navigator.clipboard.writeText === "function") {
        navigator.clipboard.writeText(value).catch(() => {
          openCopyFallback();
        });
        return true;
      }
      openCopyFallback();
      return true;
    },

    requestPasteText: function (title, initialText, onDone) {
      if (typeof onDone !== "function") {
        return false;
      }
      openTextModal({
        title: title || "Import Deck Code",
        initialText: initialText || "",
        readOnly: false,
        hint: "Tap Paste or paste your MC1:... deck code below and tap Import.",
        submitLabel: "Import",
        onSubmit: onDone
      });
      return true;
    }
  };

  return window.ManaClubBridge;
}
