"use strict";

var canvas = document.getElementById("canvas");
var statusLine = document.getElementById("status");
var statusText = document.getElementById("status-text");
var statusProgress = document.getElementById("status-progress");
var statusPct = document.getElementById("status-pct");
var statusOfflineBadge = document.getElementById("status-offline-badge");
var statusRetry = document.getElementById("status-retry");
var onRuntimeInitializedHooks = [];

canvas.addEventListener("contextmenu", function (event) { event.preventDefault(); });
statusRetry.addEventListener("click", function () {
  window.location.reload();
});

function focusCanvas() {
  if (document.activeElement === canvas) { return; }
  try {
    canvas.focus({ preventScroll: true });
  } catch (_err) {
    canvas.focus();
  }
}
canvas.addEventListener("pointerdown", focusCanvas, { passive: true, once: true });
canvas.addEventListener("touchstart", focusCanvas, { passive: true, once: true });

var loading = true;
var lastStatusText = "";
var maxRunDependencies = 0;

function updateOfflineBadge() {
  if (!statusOfflineBadge) { return; }
  var swActive = Boolean(
    typeof navigator !== "undefined" &&
    "serviceWorker" in navigator &&
    navigator.serviceWorker.controller
  );
  statusOfflineBadge.hidden = !swActive;
}

function setSplashProgress(percent, label) {
  if (!statusProgress) { return; }
  var clamped = Math.max(0, Math.min(100, Math.round(percent)));
  statusProgress.value = clamped;
  statusProgress.setAttribute("aria-valuenow", String(clamped));
  statusProgress.setAttribute("aria-valuetext", label || (clamped + "%"));
  if (statusPct) {
    statusPct.textContent = clamped + "%";
  }
}

function showStatus(text, isError) {
  statusLine.className = isError ? "error" : "";
  statusLine.setAttribute("role", isError ? "alert" : "status");
  statusLine.setAttribute("aria-live", isError ? "assertive" : "polite");
  statusText.textContent = text;
  statusRetry.hidden = !isError;
  statusLine.hidden = false;
}

function applyBootPhase(text) {
  if (!loading) { return; }
  var msg = (text === undefined || text === null) ? "" : String(text);
  if (msg === lastStatusText) { return; }
  lastStatusText = msg;

  var progressMatch = msg.match(/\(\s*(\d+(?:\.\d+)?)\s*\/\s*(\d+)\s*\)/);
  if (progressMatch) {
    var loaded = parseFloat(progressMatch[1]);
    var total = parseFloat(progressMatch[2]);
    if (total > 0 && isFinite(loaded) && isFinite(total)) {
      var downloadPct = Math.max(0, Math.min(100, Math.round((loaded / total) * 100)));
      var barPct = Math.min(82, Math.round(downloadPct * 0.82));
      setSplashProgress(barPct, "Downloading assets (" + downloadPct + "%)");
      showStatus("Downloading assets...", false);
      return;
    }
  }

  var lower = msg.toLowerCase();
  if (lower.indexOf("download") !== -1) {
    showStatus("Downloading assets...", false);
  } else if (lower.indexOf("prepar") !== -1 || lower.indexOf("compil") !== -1) {
    if (statusProgress && statusProgress.value < 88) {
      setSplashProgress(88, "Preparing WebAssembly...");
    }
    showStatus("Preparing WebAssembly...", false);
  } else if (lower.indexOf("running") !== -1 || lower.indexOf("start") !== -1 || lower.indexOf("complete") !== -1) {
    setSplashProgress(96, "Starting...");
    showStatus("Starting...", false);
  } else if (msg === "") {
    setSplashProgress(98, "Starting...");
    showStatus("Starting...", false);
  } else {
    showStatus(msg, false);
  }
}

function loadFailed() {
  if (!loading) { return; }
  loading = false;
  showStatus("Failed to load ManaClub. Check your connection and reload.", true);
}

updateOfflineBadge();
setSplashProgress(0, "Downloading assets...");

var Module = {
  canvas: canvas,
  setStatus: function (text) {
    applyBootPhase(text);
  },
  monitorRunDependencies: function (left) {
    if (!loading) { return; }
    var count = Number(left);
    if (!isFinite(count) || count < 0) { return; }
    if (count > maxRunDependencies) {
      maxRunDependencies = count;
    }
    if (count > 0 && maxRunDependencies > 0) {
      var doneRatio = (maxRunDependencies - count) / maxRunDependencies;
      var pct = Math.max(82, Math.min(96, Math.round(82 + doneRatio * 14)));
      setSplashProgress(pct, "Preparing WebAssembly...");
      showStatus("Preparing WebAssembly...", false);
    } else if (maxRunDependencies > 0) {
      setSplashProgress(98, "Starting...");
      showStatus("Starting...", false);
    }
  },
  onRuntimeInitialized: function () {
    loading = false;
    setSplashProgress(100, "Ready");
    statusText.textContent = "";
    statusRetry.hidden = true;
    statusLine.className = "";
    statusLine.hidden = true;
    focusCanvas();
    for (var i = 0; i < onRuntimeInitializedHooks.length; i += 1) {
      try {
        onRuntimeInitializedHooks[i]();
      } catch (err) {
        console.warn("Runtime init hook failed:", err);
      }
    }
  },
  onQuit: function () {
    loading = false;
    showStatus("Closed. Reload the page to play again.", false);
  },
  onError: function (message) {
    loading = false;
    showStatus(message ? String(message) : "An unexpected error occurred. Reload to try again.", true);
  },
  onAbort: function (message) {
    loading = false;
    showStatus(
      message
        ? "ManaClub stopped unexpectedly: " + String(message)
        : "Failed to load ManaClub. Check your connection and reload.",
      true
    );
  }
};

window.addEventListener("unhandledrejection", loadFailed);
window.addEventListener("error", function (event) {
  if (event.target === window || event.target.tagName === "SCRIPT") { loadFailed(); }
}, true);

(function () {
  var MAX_SAVE_JSON_BYTES = 1024 * 1024;
  var MAX_DECK_CODE_BYTES = 8192;
  var EXPORT_REVOKE_DELAY_MS = 30000;
  var IDBFS_SYNC_TIMEOUT_MS = 2500;
  var SW_UPDATE_THROTTLE_MS = 60 * 1000;
  var STORAGE_DISMISSED_KEY = "manaclub_storage_banner_dismissed";
  var ROTATE_DISMISSED_KEY = "manaclub_rotate_dismissed";
  var SW_CHANNEL_NAME = "manaclub-sw-updates";
  var EDGE_SWIPE_GUARD_PX = 18;
  var OPTIONAL_AUDIO_WARM_DELAY_MS = 250;
  var MAX_ARIA_TEXT_CHARS = 512;
  var ARIA_REANNOUNCE_DELAY_MS = 25;
  var ARIA_REPEAT_SUPPRESS_MS = 250;
  var MODAL_FOCUSABLE_SELECTOR = [
    "button:not([disabled])",
    "textarea:not([disabled])",
    "input:not([disabled]):not([type=\"hidden\"])",
    "select:not([disabled])",
    "a[href]",
    "[tabindex]:not([tabindex=\"-1\"])"
  ].join(",");

  var mainEl = document.querySelector("main");
  var ariaPolite = document.getElementById("mc-aria-polite");
  var ariaAssertive = document.getElementById("mc-aria-assertive");
  var fileInput = document.getElementById("mc-file-input");
  var modalBackdrop = document.getElementById("mc-modal-backdrop");
  var modal = document.getElementById("mc-modal");
  var modalTitle = document.getElementById("mc-modal-title");
  var modalHint = document.getElementById("mc-modal-hint");
  var modalTextarea = document.getElementById("mc-modal-textarea");
  var modalCopy = document.getElementById("mc-modal-copy");
  var modalPaste = document.getElementById("mc-modal-paste");
  var modalCancel = document.getElementById("mc-modal-cancel");
  var modalSubmit = document.getElementById("mc-modal-submit");
  var rotateOverlay = document.getElementById("mc-rotate-overlay");
  var rotateDismiss = document.getElementById("mc-rotate-dismiss");
  var swToast = document.getElementById("mc-sw-toast");
  var audioToast = document.getElementById("mc-audio-toast");
  var transferToast = document.getElementById("mc-transfer-toast");
  var storageBanner = document.getElementById("mc-storage-banner");
  var storageDismiss = document.getElementById("mc-storage-dismiss");

  var activeModalSubmit = null;
  var activeModalReadOnly = false;
  var activeFileHandler = null;
  var activeCancelHandler = null;
  var transferToastTimer = null;
  var storageBannerDismissed = false;
  var storagePersistAttempted = false;
  var storagePersisted = null;
  var storageLowQuota = false;
  var shellIdbfsFlush = null;
  var visualViewportBound = false;
  var runtimeInitialized = false;
  var optionalAudioWarmed = false;
  var ariaChannels = {
    polite: { node: ariaPolite, timer: null, lastText: "", lastAt: 0 },
    assertive: { node: ariaAssertive, timer: null, lastText: "", lastAt: 0 }
  };

  function normalizeAriaText(text) {
    if (text === undefined || text === null) {
      return "";
    }
    var cleaned = String(text)
      .replace(/[\u0000-\u001f\u007f]+/g, " ")
      .replace(/\s+/g, " ")
      .trim();
    if (cleaned.length > MAX_ARIA_TEXT_CHARS) {
      var cut = MAX_ARIA_TEXT_CHARS;
      var code = cleaned.charCodeAt(cut - 1);
      if (code >= 0xd800 && code <= 0xdbff) {
        cut -= 1;
      }
      cleaned = cleaned.slice(0, cut).trim();
    }
    return cleaned;
  }

  function announceAria(text, assertive) {
    var msg = normalizeAriaText(text);
    if (!msg) {
      return false;
    }
    var ch = assertive ? ariaChannels.assertive : ariaChannels.polite;
    if (!ch.node) {
      return false;
    }
    var now = Date.now();
    if (msg === ch.lastText && (now - ch.lastAt) < ARIA_REPEAT_SUPPRESS_MS) {
      return false;
    }
    if (ch.timer !== null) {
      window.clearTimeout(ch.timer);
      ch.timer = null;
    }
    ch.lastText = msg;
    ch.lastAt = now;
    if (ch.node.textContent === msg) {
      ch.node.textContent = "";
      ch.timer = window.setTimeout(function () {
        ch.timer = null;
        if (ch.node && ch.lastText === msg) {
          ch.node.textContent = msg;
        }
      }, ARIA_REANNOUNCE_DELAY_MS);
    } else {
      ch.node.textContent = msg;
    }
    return true;
  }

  function getModalFocusableElements() {
    if (!modal || typeof modal.querySelectorAll !== "function") {
      return [];
    }
    var nodes = modal.querySelectorAll(MODAL_FOCUSABLE_SELECTOR);
    var result = [];
    for (var i = 0; i < nodes.length; i += 1) {
      var el = nodes[i];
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
        var style = window.getComputedStyle(el);
        if (style.display === "none" || style.visibility === "hidden") {
          continue;
        }
      }
      result.push(el);
    }
    return result;
  }

  function isModalOpen() {
    return Boolean(modalBackdrop && !modalBackdrop.hidden);
  }

  function isErrorStatusTarget(target) {
    return Boolean(
      statusLine &&
      statusLine.classList.contains("error") &&
      target &&
      typeof statusLine.contains === "function" &&
      statusLine.contains(target)
    );
  }

  function stopPropagation(event) {
    event.stopPropagation();
  }
  ["keydown", "keyup", "keypress", "pointerdown", "mousedown", "touchstart", "wheel"].forEach(function (name) {
    modal.addEventListener(name, stopPropagation);
  });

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
  canvas.addEventListener("touchstart", function (event) {
    if (isModalOpen() || !event.touches || event.touches.length === 0) {
      return;
    }
    var vw = window.innerWidth || document.documentElement.clientWidth || 0;
    for (var i = 0; i < event.touches.length; i += 1) {
      var x = event.touches[i].clientX;
      if (x <= EDGE_SWIPE_GUARD_PX || (vw > 0 && x >= vw - EDGE_SWIPE_GUARD_PX)) {
        event.preventDefault();
        return;
      }
    }
  }, { passive: false });

  // Session-dismissible mobile landscape guard.
  if (rotateOverlay && rotateDismiss) {
    try {
      if (window.sessionStorage.getItem(ROTATE_DISMISSED_KEY) === "1") {
        rotateOverlay.classList.add("dismissed");
        rotateOverlay.hidden = true;
      }
    } catch (_err) {
      // Ignore storage errors (e.g. restricted browsing modes).
    }
    ["keydown", "keyup", "keypress", "pointerdown", "mousedown", "touchstart", "wheel"].forEach(function (name) {
      rotateOverlay.addEventListener(name, stopPropagation);
    });
    rotateDismiss.addEventListener("click", function () {
      rotateOverlay.classList.add("dismissed");
      rotateOverlay.hidden = true;
      try {
        window.sessionStorage.setItem(ROTATE_DISMISSED_KEY, "1");
      } catch (_err) {
        // Ignore storage errors.
      }
      focusCanvas();
    });
  }

  function syncModalViewport() {
    if (!isModalOpen() || !window.visualViewport) {
      return;
    }
    var vv = window.visualViewport;
    var height = Math.max(120, Math.round(vv.height));
    var offsetTop = Math.max(0, Math.round(vv.offsetTop));
    modalBackdrop.style.top = offsetTop + "px";
    modalBackdrop.style.height = height + "px";
    modalBackdrop.style.bottom = "auto";
    modal.style.maxHeight = Math.max(120, height - 24) + "px";
  }

  function resetModalViewport() {
    modalBackdrop.style.top = "";
    modalBackdrop.style.height = "";
    modalBackdrop.style.bottom = "";
    modal.style.maxHeight = "";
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

  function utf8ByteLength(str) {
    if (typeof TextEncoder === "function") {
      return new TextEncoder().encode(str).length;
    }
    var bytes = 0;
    for (var i = 0; i < str.length; i += 1) {
      var code = str.charCodeAt(i);
      if (code < 0x80) {
        bytes += 1;
      } else if (code < 0x800) {
        bytes += 2;
      } else if (code >= 0xd800 && code <= 0xdbff && i + 1 < str.length) {
        var next = str.charCodeAt(i + 1);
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

  function showTransferToast(message, isSuccess) {
    if (transferToastTimer !== null) {
      window.clearTimeout(transferToastTimer);
      transferToastTimer = null;
    }
    transferToast.classList.toggle("ok", Boolean(isSuccess));
    transferToast.textContent = String(message || "Transfer failed.");
    transferToast.hidden = false;
    transferToastTimer = window.setTimeout(function () {
      transferToast.hidden = true;
      transferToast.classList.remove("ok");
      transferToastTimer = null;
    }, isSuccess ? 2600 : 4200);
  }

  transferToast.addEventListener("click", function () {
    if (transferToastTimer !== null) {
      window.clearTimeout(transferToastTimer);
      transferToastTimer = null;
    }
    transferToast.hidden = true;
    transferToast.classList.remove("ok");
    focusCanvas();
  });

  function sanitizeDownloadFilename(rawName) {
    var name = (typeof rawName === "string") ? rawName : "";
    name = name.replace(/\\/g, "/");
    var slashIdx = name.lastIndexOf("/");
    if (slashIdx >= 0) {
      name = name.slice(slashIdx + 1);
    }
    name = name.replace(/[\u0000-\u001f\u007f<>:"|?*]/g, "_").trim();
    name = name.replace(/^[.\s]+/, "").replace(/[.\s]+$/, "");
    if (!name || name === "." || name === "..") {
      return "manaclub_save.json";
    }
    var dotIdx = name.indexOf(".");
    var stem = (dotIdx >= 0 ? name.slice(0, dotIdx) : name).toUpperCase();
    if (/^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])$/.test(stem)) {
      name = "save_" + name;
    }
    if (name.length > 120) {
      var ext = /\.json$/i.test(name) ? ".json" : "";
      name = name.slice(0, 120 - ext.length).replace(/[.\s]+$/, "") + ext;
    }
    if (!/\.json$/i.test(name)) {
      name += ".json";
    }
    return name || "manaclub_save.json";
  }

  function isWebKitBrowser() {
    if (typeof navigator === "undefined") {
      return false;
    }
    var ua = navigator.userAgent || "";
    var isAppleVendor = navigator.vendor === "Apple Computer, Inc.";
    var isIOS = /iP(hone|ad|od)/.test(ua) ||
      (/Macintosh/.test(ua) && navigator.maxTouchPoints > 1);
    var isSafari = /Safari/.test(ua) &&
      !/Chrome|Chromium|CriOS|FxiOS|EdgiOS|OPiOS|Android/.test(ua);
    return Boolean(isIOS || isAppleVendor || isSafari);
  }

  function isStandaloneDisplay() {
    var standaloneMedia = false;
    try {
      standaloneMedia = Boolean(window.matchMedia &&
        window.matchMedia("(display-mode: standalone)").matches);
    } catch (_err) {
      standaloneMedia = false;
    }
    var iosStandalone = Boolean(typeof navigator !== "undefined" &&
      navigator.standalone === true);
    return standaloneMedia || iosStandalone;
  }

  function isNonStandaloneWebKit() {
    return isWebKitBrowser() && !isStandaloneDisplay();
  }

  try {
    storageBannerDismissed = window.localStorage.getItem(STORAGE_DISMISSED_KEY) === "1";
  } catch (_err) {
    storageBannerDismissed = false;
  }

  function updateStorageBanner() {
    var nonStandaloneWebKit = isNonStandaloneWebKit();
    var shouldWarn = (nonStandaloneWebKit && storagePersisted !== true) ||
      storagePersisted === false ||
      storageLowQuota;
    if (storageBannerDismissed || !shouldWarn) {
      storageBanner.hidden = true;
      return;
    }
    var textEl = document.getElementById("mc-storage-banner-text");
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

  function checkStorageEstimate() {
    if (!navigator.storage || typeof navigator.storage.estimate !== "function") {
      return Promise.resolve();
    }
    return navigator.storage.estimate().then(function (est) {
      if (est && typeof est.quota === "number" && est.quota > 0) {
        var usage = typeof est.usage === "number" ? est.usage : 0;
        var remaining = est.quota - usage;
        storageLowQuota = (est.quota < 20 * 1024 * 1024) || (remaining < 5 * 1024 * 1024);
        updateStorageBanner();
      }
    }).catch(function () {});
  }

  storageDismiss.addEventListener("click", function () {
    storageBannerDismissed = true;
    storageBanner.hidden = true;
    try {
      window.localStorage.setItem(STORAGE_DISMISSED_KEY, "1");
    } catch (_err) {
      // Ignore storage errors (e.g. Safari private browsing).
    }
    focusCanvas();
  });

  function requestStoragePersistence() {
    if (!navigator.storage) {
      updateStorageBanner();
      return Promise.resolve(false);
    }
    checkStorageEstimate();
    if (storagePersisted === true) {
      return Promise.resolve(true);
    }
    if (storagePersistAttempted) {
      return Promise.resolve(Boolean(storagePersisted));
    }
    storagePersistAttempted = true;
    var checkPromise = (typeof navigator.storage.persisted === "function")
      ? navigator.storage.persisted().catch(function () { return false; })
      : Promise.resolve(false);
    return checkPromise.then(function (alreadyPersisted) {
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
      return navigator.storage.persist().then(function (granted) {
        storagePersisted = Boolean(granted);
        updateStorageBanner();
        return storagePersisted;
      }, function () {
        storagePersisted = false;
        updateStorageBanner();
        return false;
      });
    });
  }

  updateStorageBanner();
  requestStoragePersistence();
  onRuntimeInitializedHooks.push(function () {
    runtimeInitialized = true;
    updateStorageBanner();
    if (!storagePersisted) {
      storagePersistAttempted = false;
      requestStoragePersistence();
    }
  });

  function hasIdbfsSaveMount() {
    try {
      if (typeof FS === "undefined" || typeof IDBFS === "undefined" ||
          typeof FS.analyzePath !== "function") {
        return false;
      }
      var analysis = FS.analyzePath("/save");
      var node = analysis && analysis.object;
      return Boolean(node && node.mount && node.mount.type === IDBFS);
    } catch (_err) {
      return false;
    }
  }

  function raceWithTimeout(promise, timeoutMs) {
    return new Promise(function (resolve) {
      var settled = false;
      var timer = window.setTimeout(function () {
        if (!settled) {
          settled = true;
          resolve();
        }
      }, Math.max(0, timeoutMs));
      Promise.resolve(promise).then(function () {
        if (!settled) {
          settled = true;
          window.clearTimeout(timer);
          resolve();
        }
      }, function () {
        if (!settled) {
          settled = true;
          window.clearTimeout(timer);
          resolve();
        }
      });
    });
  }

  function awaitPendingIdbfsSync(timeoutMs) {
    var limit = typeof timeoutMs === "number" ? timeoutMs : IDBFS_SYNC_TIMEOUT_MS;
    var deadline = Date.now() + limit;

    function step() {
      var remaining = deadline - Date.now();
      if (remaining <= 0) {
        return Promise.resolve();
      }
      var syncRef = globalThis.__labradorIdbfsSync;
      if (syncRef && typeof syncRef.then === "function") {
        return raceWithTimeout(syncRef, remaining);
      }
      if (syncRef && typeof syncRef === "object" &&
          syncRef.promise && typeof syncRef.promise.then === "function") {
        var seenPromise = syncRef.promise;
        return raceWithTimeout(seenPromise, remaining).then(function () {
          var nextRef = globalThis.__labradorIdbfsSync;
          if (nextRef && (nextRef.inFlight ||
              (nextRef.promise && nextRef.promise !== seenPromise))) {
            return step();
          }
        });
      }
      if (shellIdbfsFlush) {
        return raceWithTimeout(shellIdbfsFlush, remaining).then(step);
      }
      if (syncRef && typeof syncRef === "object" &&
          (syncRef.inFlight || syncRef.pending)) {
        return new Promise(function (resolve) {
          window.setTimeout(resolve, Math.min(25, remaining));
        }).then(step);
      }
      return Promise.resolve();
    }

    return step();
  }

  function flushIdbfsDefensively() {
    if (!hasIdbfsSaveMount()) {
      return Promise.resolve();
    }
    var syncState = globalThis.__labradorIdbfsSync;
    if (syncState && typeof syncState === "object" && syncState.inFlight) {
      syncState.pending = true;
      return awaitPendingIdbfsSync(IDBFS_SYNC_TIMEOUT_MS);
    }
    if (shellIdbfsFlush) {
      return shellIdbfsFlush;
    }
    var rawFlush = new Promise(function (resolve) {
      var finished = false;
      function done() {
        if (finished) {
          return;
        }
        finished = true;
        resolve();
      }
      try {
        FS.syncfs(false, function (err) {
          if (err) {
            console.error("Defensive IDBFS flush failed:", err);
          }
          done();
        });
      } catch (err) {
        console.error("Defensive IDBFS flush threw:", err);
        done();
      }
    });
    var wrappedFlush = rawFlush.then(function () {
      if (shellIdbfsFlush === wrappedFlush) {
        shellIdbfsFlush = null;
      }
      if (globalThis.__labradorIdbfsSync &&
          typeof globalThis.__labradorIdbfsSync === "object" &&
          globalThis.__labradorIdbfsSync.promise === wrappedFlush) {
        globalThis.__labradorIdbfsSync.promise = null;
      }
    });
    shellIdbfsFlush = wrappedFlush;
    if (syncState && typeof syncState === "object" && !syncState.promise) {
      syncState.promise = wrappedFlush;
    }
    return wrappedFlush;
  }

  function flushAndReload() {
    awaitPendingIdbfsSync(IDBFS_SYNC_TIMEOUT_MS).then(function () {
      var syncState = globalThis.__labradorIdbfsSync;
      if (syncState && typeof syncState === "object" && syncState.inFlight) {
        return;
      }
      return raceWithTimeout(flushIdbfsDefensively(), 1500);
    }).then(function () {
      window.location.reload();
    });
  }

  var trackedAudioContexts = (typeof WeakSet === "function") ? new WeakSet() : null;
  var shellPausedContexts = (typeof WeakSet === "function") ? new WeakSet() : null;
  var audioRetryTimer = null;

  function getLiveAudioDevices() {
    var audioApi = Module && Module.labradorAudio;
    if (!audioApi || !Array.isArray(audioApi.devices)) {
      return [];
    }
    var list = [];
    for (var i = 0; i < audioApi.devices.length; i += 1) {
      var dev = audioApi.devices[i];
      if (dev && !dev.closing && dev.context && dev.context.state !== "closed") {
        list.push(dev);
      }
    }
    return list;
  }

  function setFocusMuted(muted) {
    if (Module && typeof Module._manaclub_set_focus_muted === "function") {
      try {
        Module._manaclub_set_focus_muted(muted ? 1 : 0);
      } catch (_err) {
        // Ignore bridge call errors during teardown.
      }
    }
  }

  function pauseAudioForLifecycle() {
    setFocusMuted(true);
    var devices = getLiveAudioDevices();
    for (var i = 0; i < devices.length; i += 1) {
      var dev = devices[i];
      if (dev.suspended || dev.suspend_pending) {
        continue;
      }
      var ctx = dev.context;
      if (ctx && ctx.state === "running" && typeof ctx.suspend === "function") {
        if (shellPausedContexts) {
          shellPausedContexts.add(ctx);
        }
        try {
          var res = ctx.suspend();
          if (res && typeof res.catch === "function") {
            res.catch(function () {});
          }
        } catch (_err) {
          // Ignore suspend failures during page teardown.
        }
      }
    }
    audioToast.hidden = true;
  }

  function updateAudioToast() {
    var visible = document.visibilityState !== "hidden";
    if (!visible) {
      audioToast.hidden = true;
      return;
    }
    var devices = getLiveAudioDevices();
    var needsResume = false;
    for (var i = 0; i < devices.length; i += 1) {
      var dev = devices[i];
      if (dev.suspended) {
        continue;
      }
      var state = dev.context.state;
      if (state === "interrupted" || state === "suspended") {
        if (dev.resume_pending && typeof dev.resume_pending.then === "function") {
          dev.resume_pending.then(updateAudioToast, updateAudioToast);
          return;
        }
        needsResume = true;
        break;
      }
    }
    audioToast.hidden = !needsResume;
  }

  function hookAudioUnlockApi() {
    var audioApi = Module && Module.labradorAudio;
    if (!audioApi || typeof audioApi.unlock !== "function" || audioApi.__mcUnlockHooked) {
      return;
    }
    var origUnlock = audioApi.unlock;
    audioApi.__mcUnlockHooked = true;
    audioApi.unlock = function () {
      var result = origUnlock.apply(this, arguments);
      syncAudioMonitors();
      return result;
    };
  }

  function syncAudioMonitors() {
    hookAudioUnlockApi();
    var devices = getLiveAudioDevices();
    for (var i = 0; i < devices.length; i += 1) {
      var ctx = devices[i].context;
      if (ctx && typeof ctx.addEventListener === "function") {
        if (trackedAudioContexts) {
          if (!trackedAudioContexts.has(ctx)) {
            trackedAudioContexts.add(ctx);
            ctx.addEventListener("statechange", updateAudioToast);
          }
        } else if (!ctx.__mcStateListenerAttached) {
          ctx.__mcStateListenerAttached = true;
          ctx.addEventListener("statechange", updateAudioToast);
        }
      }
    }
    updateAudioToast();
  }

  function unlockPausedAudioDevices() {
    hookAudioUnlockApi();
    var audioApi = Module && Module.labradorAudio;
    if (!audioApi || typeof audioApi.unlock !== "function") {
      return;
    }
    var devices = getLiveAudioDevices();
    for (var i = 0; i < devices.length; i += 1) {
      var dev = devices[i];
      if (dev.suspended) {
        continue;
      }
      var state = dev.context.state;
      if (state === "interrupted" || state === "suspended") {
        if (shellPausedContexts) {
          shellPausedContexts.delete(dev.context);
        }
        try {
          audioApi.unlock(dev);
        } catch (err) {
          console.warn("Audio resume failed:", err);
        }
      }
    }
    if (audioRetryTimer !== null) {
      window.clearTimeout(audioRetryTimer);
    }
    audioRetryTimer = window.setTimeout(function () {
      audioRetryTimer = null;
      syncAudioMonitors();
    }, 150);
  }

  audioToast.addEventListener("click", function () {
    unlockPausedAudioDevices();
    focusCanvas();
  });
  window.addEventListener("touchend", unlockPausedAudioDevices, { passive: true });
  window.addEventListener("pointerup", unlockPausedAudioDevices, { passive: true });
  window.addEventListener("pointerdown", syncAudioMonitors, { passive: true });
  window.addEventListener("keydown", syncAudioMonitors, { passive: true });
  document.addEventListener("visibilitychange", function () {
    if (document.visibilityState === "hidden") {
      pauseAudioForLifecycle();
      flushIdbfsDefensively();
    } else {
      setFocusMuted(false);
      syncAudioMonitors();
    }
  });
  window.addEventListener("blur", function () {
    setFocusMuted(true);
  });
  window.addEventListener("focus", function () {
    if (document.visibilityState !== "hidden") {
      setFocusMuted(false);
      syncAudioMonitors();
    }
  });
  window.addEventListener("beforeunload", function () {
    flushIdbfsDefensively();
  });
  window.addEventListener("pagehide", function () {
    pauseAudioForLifecycle();
    flushIdbfsDefensively();
  });
  document.addEventListener("freeze", function () {
    pauseAudioForLifecycle();
    flushIdbfsDefensively();
  });
  document.addEventListener("resume", function () {
    syncAudioMonitors();
  });
  window.addEventListener("pageshow", function () {
    syncAudioMonitors();
  });
  onRuntimeInitializedHooks.push(syncAudioMonitors);

  function closeTextModal() {
    unbindVisualViewport();
    resetModalViewport();
    modalBackdrop.hidden = true;
    if (mainEl) {
      mainEl.removeAttribute("aria-hidden");
    }
    activeModalSubmit = null;
    activeModalReadOnly = false;
    modalHint.hidden = true;
    modalHint.textContent = "";
    modalTextarea.removeAttribute("aria-describedby");
    modalTextarea.readOnly = false;
    focusCanvas();
  }

  function openTextModal(title, initialText, options) {
    var opts = options || {};
    var readOnly = Boolean(opts.readOnly);
    activeModalReadOnly = readOnly;
    activeModalSubmit = typeof opts.onSubmit === "function" ? opts.onSubmit : null;

    modalTitle.textContent = title ? String(title) : (readOnly ? "Copy Text" : "Paste Text");
    if (opts.hint) {
      modalHint.textContent = String(opts.hint);
      modalHint.hidden = false;
      modalTextarea.setAttribute("aria-describedby", "mc-modal-hint");
    } else {
      modalHint.textContent = "";
      modalHint.hidden = true;
      modalTextarea.removeAttribute("aria-describedby");
    }
    modalTextarea.value = initialText ? String(initialText) : "";
    modalTextarea.readOnly = readOnly;
    if (modalCopy) {
      modalCopy.hidden = false;
    }
    if (modalPaste) {
      modalPaste.hidden = readOnly;
    }
    modalCancel.textContent = readOnly ? "Close" : "Cancel";
    modalSubmit.textContent = opts.submitLabel ? String(opts.submitLabel) : (readOnly ? "Select All" : "Import");
    modalSubmit.hidden = !readOnly && !activeModalSubmit;
    if (mainEl) {
      mainEl.setAttribute("aria-hidden", "true");
    }
    modalBackdrop.hidden = false;
    bindVisualViewport();
    syncModalViewport();

    window.setTimeout(function () {
      if (!isModalOpen()) { return; }
      modalTextarea.focus();
      if (readOnly || modalTextarea.value.length > 0) {
        try {
          modalTextarea.select();
          modalTextarea.setSelectionRange(0, modalTextarea.value.length);
        } catch (_err) {
          // Selection fallback ignored on unsupported controls.
        }
      }
      syncModalViewport();
    }, 0);
  }

  if (modalCopy) {
    modalCopy.addEventListener("click", function () {
      var text = modalTextarea.value;
      function fallbackSelect() {
        modalTextarea.focus();
        try {
          modalTextarea.select();
          modalTextarea.setSelectionRange(0, modalTextarea.value.length);
        } catch (_err) {
          // Ignore selection errors.
        }
        modalHint.textContent = "Clipboard blocked. Select and copy the code above.";
        modalHint.hidden = false;
        modalTextarea.setAttribute("aria-describedby", "mc-modal-hint");
      }
      if (navigator.clipboard && window.isSecureContext && typeof navigator.clipboard.writeText === "function") {
        try {
          navigator.clipboard.writeText(text).then(function () {
            showTransferToast("Copied to clipboard.", true);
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

  if (modalPaste) {
    modalPaste.addEventListener("click", function () {
      if (activeModalReadOnly) {
        return;
      }
      function fallbackHint() {
        modalTextarea.focus();
        modalHint.textContent = "Clipboard blocked. Long-press inside the box to paste.";
        modalHint.hidden = false;
        modalTextarea.setAttribute("aria-describedby", "mc-modal-hint");
      }
      if (navigator.clipboard && window.isSecureContext && typeof navigator.clipboard.readText === "function") {
        try {
          navigator.clipboard.readText().then(function (pasted) {
            var text = typeof pasted === "string" ? pasted : "";
            if (text.length > MAX_DECK_CODE_BYTES || utf8ByteLength(text) > MAX_DECK_CODE_BYTES) {
              showTransferToast("Pasted text is too large (max 8 KB).");
              return;
            }
            modalTextarea.value = text;
            modalTextarea.focus();
            showTransferToast("Pasted from clipboard.", true);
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

  modalCancel.addEventListener("click", closeTextModal);
  modalSubmit.addEventListener("click", function () {
    if (activeModalReadOnly) {
      modalTextarea.focus();
      try {
        modalTextarea.select();
        modalTextarea.setSelectionRange(0, modalTextarea.value.length);
      } catch (_err) {
        // Ignore selection errors.
      }
      return;
    }
    var value = modalTextarea.value;
    if (value.length > MAX_DECK_CODE_BYTES || utf8ByteLength(value) > MAX_DECK_CODE_BYTES) {
      showTransferToast("Pasted text is too large (max 8 KB).");
      return;
    }
    var cb = activeModalSubmit;
    closeTextModal();
    if (cb) {
      cb(value);
    }
  });
  modalBackdrop.addEventListener("click", function (event) {
    if (event.target === modalBackdrop) {
      closeTextModal();
    }
  });
  document.addEventListener("keydown", function (event) {
    if (!isModalOpen() || event.isComposing) {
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
    var focusables = getModalFocusableElements();
    if (focusables.length === 0) {
      event.preventDefault();
      event.stopPropagation();
      if (modal && typeof modal.focus === "function") {
        modal.focus();
      }
      return;
    }
    var first = focusables[0];
    var last = focusables[focusables.length - 1];
    var active = document.activeElement;
    var inside = Boolean(modal && modal.contains(active));
    var idx = inside ? focusables.indexOf(active) : -1;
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
    if (!isModalOpen() || !modal || modal.contains(event.target)) {
      return;
    }
    var focusables = getModalFocusableElements();
    if (focusables.length > 0) {
      if (document.activeElement !== focusables[0]) {
        focusables[0].focus();
      }
    } else if (typeof modal.focus === "function" && document.activeElement !== modal) {
      modal.focus();
    }
  }, true);

  function cleanupFileListeners() {
    if (activeFileHandler) {
      fileInput.removeEventListener("change", activeFileHandler);
      activeFileHandler = null;
    }
    if (activeCancelHandler) {
      fileInput.removeEventListener("cancel", activeCancelHandler);
      activeCancelHandler = null;
    }
  }

  function readFileAsText(file, onDone) {
    if (typeof file.text === "function") {
      file.text().then(onDone).catch(function (err) {
        console.error("Failed to read imported save file:", err);
        showTransferToast("Failed to read save file.");
      });
      return;
    }
    var reader = new FileReader();
    reader.onload = function () {
      if (typeof reader.result === "string") {
        onDone(reader.result);
      }
    };
    reader.onerror = function () {
      console.error("Failed to read imported save file:", reader.error);
      showTransferToast("Failed to read save file.");
    };
    reader.readAsText(file);
  }

  window.ManaClubBridge = {
    isNonStandaloneWebKit: isNonStandaloneWebKit,
    requestStoragePersistence: requestStoragePersistence,
    announce: announceAria,

    exportSaveJson: function (filename, jsonText) {
      if (!storagePersisted) {
        storagePersistAttempted = false;
        requestStoragePersistence();
      }
      var safeName = sanitizeDownloadFilename(filename);
      var payload = typeof jsonText === "string" ? jsonText : String(jsonText || "");
      var blob = new Blob([payload], { type: "application/json;charset=utf-8" });

      function triggerAnchorDownload() {
        var url = URL.createObjectURL(blob);
        var link = document.createElement("a");
        link.href = url;
        link.download = safeName;
        link.rel = "noopener";
        link.style.display = "none";
        document.body.appendChild(link);
        link.click();
        window.setTimeout(function () {
          URL.revokeObjectURL(url);
          if (link.parentNode) {
            link.parentNode.removeChild(link);
          }
        }, EXPORT_REVOKE_DELAY_MS);
      }

      if (typeof File === "function" &&
          typeof navigator !== "undefined" &&
          typeof navigator.share === "function" &&
          typeof navigator.canShare === "function") {
        try {
          var shareFile = new File([blob], safeName, { type: "application/json" });
          if (navigator.canShare({ files: [shareFile] })) {
            navigator.share({ files: [shareFile], title: safeName }).catch(function (err) {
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
      if (typeof onDone !== "function") {
        return false;
      }
      if (!storagePersisted) {
        storagePersistAttempted = false;
        requestStoragePersistence();
      }
      cleanupFileListeners();
      activeFileHandler = function () {
        cleanupFileListeners();
        var file = fileInput.files && fileInput.files[0];
        fileInput.value = "";
        if (!file) {
          focusCanvas();
          return;
        }
        if (file.size > MAX_SAVE_JSON_BYTES) {
          showTransferToast("Save file is too large (max 1 MB).");
          console.error("Rejected save import exceeding 1 MiB:", file.size);
          focusCanvas();
          return;
        }
        readFileAsText(file, function (text) {
          if (text.length > MAX_SAVE_JSON_BYTES || utf8ByteLength(text) > MAX_SAVE_JSON_BYTES) {
            showTransferToast("Save file is too large (max 1 MB).");
            console.error("Rejected decoded save import exceeding 1 MiB.");
            return;
          }
          onDone(text);
        });
      };
      activeCancelHandler = function () {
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
      var value = typeof text === "string" ? text : String(text || "");
      function openCopyFallback() {
        openTextModal("Copy Deck Code", value, {
          readOnly: true,
          hint: "Clipboard blocked. Tap Copy or select the code below.",
          submitLabel: "Select All"
        });
      }
      if (navigator.clipboard && window.isSecureContext && typeof navigator.clipboard.writeText === "function") {
        navigator.clipboard.writeText(value).catch(function () {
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
      openTextModal(title || "Import Deck Code", initialText || "", {
        readOnly: false,
        hint: "Tap Paste or paste your MC1:... deck code below and tap Import.",
        submitLabel: "Import",
        onSubmit: onDone
      });
      return true;
    }
  };

  if ("serviceWorker" in navigator &&
      (window.location.protocol === "https:" ||
       window.location.hostname === "localhost" ||
       window.location.hostname === "127.0.0.1")) {
    var waitingWorker = null;
    var swRegistration = null;
    var lastSwUpdateCheckMs = 0;
    var refreshing = false;
    var hadController = Boolean(navigator.serviceWorker.controller);
    var userTriggeredUpdate = false;
    var swReloadOnly = false;
    var swChannel = null;

    function warmOptionalAudio() {
      if (optionalAudioWarmed || !runtimeInitialized) {
        return;
      }
      var target = navigator.serviceWorker.controller ||
        (swRegistration && swRegistration.active);
      if (!target || typeof target.postMessage !== "function") {
        return;
      }
      optionalAudioWarmed = true;
      window.setTimeout(function () {
        var active = navigator.serviceWorker.controller ||
          (swRegistration && swRegistration.active);
        if (!active || typeof active.postMessage !== "function") {
          optionalAudioWarmed = false;
          return;
        }
        try {
          active.postMessage({ type: "WARM_OPTIONAL_AUDIO" });
        } catch (_err) {
          optionalAudioWarmed = false;
        }
      }, OPTIONAL_AUDIO_WARM_DELAY_MS);
    }

    onRuntimeInitializedHooks.push(warmOptionalAudio);

    function ensureSwChannel() {
      if (swChannel || typeof BroadcastChannel !== "function") {
        return swChannel;
      }
      try {
        swChannel = new BroadcastChannel(SW_CHANNEL_NAME);
        swChannel.addEventListener("message", function (event) {
          var data = event && event.data;
          if (data && data.type === "SW_RELOAD_INITIATED" && !refreshing) {
            waitingWorker = null;
            swReloadOnly = true;
            swToast.disabled = false;
            swToast.textContent = "Update active — Tap to reload";
            swToast.hidden = false;
          }
        });
      } catch (_err) {
        swChannel = null;
      }
      return swChannel;
    }

    function showUpdateToast(worker) {
      waitingWorker = worker;
      swReloadOnly = false;
      swToast.disabled = false;
      swToast.textContent = "Update available — Tap to reload";
      swToast.hidden = false;
    }

    function showUpdateActiveToast() {
      waitingWorker = null;
      swReloadOnly = true;
      swToast.disabled = false;
      swToast.textContent = "Update active — Tap to reload";
      swToast.hidden = false;
    }

    ensureSwChannel();

    window.addEventListener("pagehide", function (event) {
      if (swChannel && (!event || !event.persisted)) {
        try {
          swChannel.close();
        } catch (_err) {
          // Ignore close errors.
        }
        swChannel = null;
      }
    });

    window.addEventListener("pageshow", function () {
      ensureSwChannel();
    });

    swToast.addEventListener("click", function () {
      if (refreshing) {
        return;
      }
      if (swReloadOnly || !waitingWorker) {
        refreshing = true;
        swToast.disabled = true;
        swToast.textContent = "Reloading...";
        flushAndReload();
        return;
      }
      swToast.disabled = true;
      swToast.textContent = "Reloading...";
      userTriggeredUpdate = true;
      var channel = ensureSwChannel();
      if (channel) {
        try {
          channel.postMessage({ type: "SW_RELOAD_INITIATED", at: Date.now() });
        } catch (_err) {
          // Ignore broadcast errors.
        }
      }
      waitingWorker.postMessage({ type: "SKIP_WAITING" });
    });

    navigator.serviceWorker.addEventListener("controllerchange", function () {
      if (loading) {
        updateOfflineBadge();
      }
      warmOptionalAudio();
      if (!hadController) {
        hadController = true;
        return;
      }
      if (refreshing) {
        return;
      }
      if (!userTriggeredUpdate) {
        showUpdateActiveToast();
        return;
      }
      refreshing = true;
      flushAndReload();
    });

    document.addEventListener("visibilitychange", function () {
      if (document.visibilityState !== "visible" ||
          !swRegistration ||
          typeof swRegistration.update !== "function") {
        return;
      }
      var now = Date.now();
      if (now - lastSwUpdateCheckMs >= SW_UPDATE_THROTTLE_MS) {
        lastSwUpdateCheckMs = now;
        swRegistration.update().catch(function () {});
      }
    });

    window.addEventListener("load", function () {
      navigator.serviceWorker.register("./sw.js", { scope: "./", updateViaCache: "none" }).then(function (registration) {
        swRegistration = registration;
        lastSwUpdateCheckMs = Date.now();
        updateOfflineBadge();
        warmOptionalAudio();
        if (registration.waiting) {
          showUpdateToast(registration.waiting);
        }
        registration.addEventListener("updatefound", function () {
          var newWorker = registration.installing;
          if (!newWorker) {
            return;
          }
          newWorker.addEventListener("statechange", function () {
            if (newWorker.state === "installed" && navigator.serviceWorker.controller) {
              showUpdateToast(newWorker);
            }
          });
        });
      }).catch(function (err) {
        console.warn("Service worker registration skipped:", err);
      });
    });
  }
})();
