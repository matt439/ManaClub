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
  if (statusText) {
    statusText.setAttribute("role", isError ? "alert" : "status");
    statusText.setAttribute("aria-live", isError ? "assertive" : "polite");
    statusText.textContent = text;
  }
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
  var MAX_ZIP_ARCHIVE_BYTES = 24 * 1024 * 1024;
  var MAX_ZIP_ENTRIES = 1024;
  var MAX_ZIP_ENTRY_BYTES = 8 * 1024 * 1024;
  var MAX_ZIP_TOTAL_BYTES = 32 * 1024 * 1024;
  var MAX_ZIP_PATH_BYTES = 240;
  var MAX_ZIP_PATH_SEGMENTS = 16;
  var MAX_ZIP_QUEUE_LEN = 8;
  var EXPORT_REVOKE_DELAY_MS = 30000;
  var IDBFS_SYNC_TIMEOUT_MS = 2500;
  var SW_UPDATE_THROTTLE_MS = 60 * 1000;
  var STORAGE_DISMISSED_KEY = "manaclub_storage_banner_dismissed";
  var ROTATE_DISMISSED_KEY = "manaclub_rotate_dismissed";
  var SW_CHANNEL_NAME = "manaclub-sw-updates";
  var EDGE_SWIPE_GUARD_PX = 18;
  var OPTIONAL_AUDIO_WARM_DELAY_MS = 250;
  var MAX_ARIA_TEXT_CHARS = 512;
  var MAX_TOAST_TEXT_CHARS = 180;
  var MAX_ZIP_LABEL_CHARS = 64;
  var ARIA_REANNOUNCE_DELAY_MS = 25;
  var ARIA_REPEAT_SUPPRESS_MS = 250;
  var ARIA_POLITE_MIN_INTERVAL_MS = 180;
  var ARIA_ASSERTIVE_MIN_INTERVAL_MS = 120;
  var SW_RELOAD_FALLBACK_MS = 4000;
  var CONTROL_AND_BIDI_RE = /[\u0000-\u001f\u007f-\u009f\u061c\u200e\u200f\u202a-\u202e\u2066-\u2069]+/g;
  var MODAL_FOCUSABLE_SELECTOR = [
    "button:not([disabled])",
    "textarea:not([disabled])",
    "input:not([disabled]):not([type=\"hidden\"])",
    "select:not([disabled])",
    "a[href]",
    "[tabindex]:not([tabindex=\"-1\"])"
  ].join(",");

  var mainEl = document.querySelector("main");
  var topNotices = document.getElementById("mc-top-notices");
  var ariaPolite = document.getElementById("mc-aria-polite");
  var ariaAssertive = document.getElementById("mc-aria-assertive");
  var fileInput = document.getElementById("mc-file-input");
  var zipInput = document.getElementById("mc-zip-input");
  var dropOverlay = document.getElementById("mc-drop-overlay");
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

  if (transferToast && topNotices && transferToast.parentNode === topNotices &&
      topNotices.parentNode) {
    // Move #mc-transfer-toast out of #mc-top-notices's z-index:40 stacking context
    // so it stays visible and clickable above #mc-modal-backdrop (z-index:50).
    topNotices.parentNode.insertBefore(transferToast, topNotices.nextSibling);
  }

  var activeModalSubmit = null;
  var activeModalReadOnly = false;
  var modalSessionId = 0;
  var activeFileHandler = null;
  var activeCancelHandler = null;
  var pendingPackZipQueue = [];
  var zipImportInFlight = false;
  var zipImportNonce = 0;
  var dragDepth = 0;
  var crc32Table = null;
  var transferToastTimer = null;
  var storageBannerDismissed = false;
  var storageSyncError = "";
  var storageSyncErrorDismissed = false;
  var storagePersistAttempted = false;
  var storagePersisted = null;
  var storageLowQuota = false;
  var shellIdbfsFlush = null;
  var reloadStarted = false;
  var swReloadFallbackTimer = null;
  var visualViewportBound = false;
  var runtimeInitialized = false;
  var pendingFocusMuted = null;
  var optionalAudioWarmed = false;
  var savedAriaHidden = (typeof WeakMap === "function") ? new WeakMap() : null;
  var rotateMediaQuery = (typeof window.matchMedia === "function")
    ? window.matchMedia("(orientation: landscape) and (pointer: coarse)")
    : null;
  var rotateOverlayActive = false;
  var rotatePrevFocus = null;
  var ariaChannels = {
    polite: {
      node: ariaPolite,
      timer: null,
      lastText: "",
      lastAt: -Infinity,
      pendingText: "",
      minSpacingMs: ARIA_POLITE_MIN_INTERVAL_MS
    },
    assertive: {
      node: ariaAssertive,
      timer: null,
      lastText: "",
      lastAt: -Infinity,
      pendingText: "",
      minSpacingMs: ARIA_ASSERTIVE_MIN_INTERVAL_MS
    }
  };

  function monotonicNowMs() {
    if (typeof performance !== "undefined" && typeof performance.now === "function") {
      return performance.now();
    }
    return Date.now();
  }

  function sanitizeDisplayText(text, maxChars) {
    if (text === undefined || text === null) {
      return "";
    }
    var limit = (typeof maxChars === "number" && maxChars > 0) ? maxChars : MAX_ARIA_TEXT_CHARS;
    var cleaned = String(text)
      .replace(CONTROL_AND_BIDI_RE, " ")
      .replace(/\s+/g, " ")
      .trim();
    if (cleaned.length > limit) {
      var cut = limit;
      var code = cleaned.charCodeAt(cut - 1);
      if (code >= 0xd800 && code <= 0xdbff) {
        cut -= 1;
      }
      cleaned = cleaned.slice(0, cut).trim();
    }
    return cleaned;
  }

  function formatZipEntryLabel(rawName) {
    return sanitizeDisplayText(rawName, MAX_ZIP_LABEL_CHARS) || "(invalid)";
  }

  function normalizeAriaText(text) {
    return sanitizeDisplayText(text, MAX_ARIA_TEXT_CHARS);
  }

  function emitAriaMessage(ch, msg) {
    if (!ch.node || !msg) {
      return;
    }
    ch.lastText = msg;
    ch.lastAt = monotonicNowMs();
    if (ch.node.textContent === msg) {
      ch.node.textContent = "";
      ch.timer = window.setTimeout(function () {
        ch.timer = null;
        if (ch.pendingText) {
          var next = ch.pendingText;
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

  function announceAria(text, assertive) {
    var msg = normalizeAriaText(text);
    if (!msg) {
      return false;
    }
    var ch = assertive ? ariaChannels.assertive : ariaChannels.polite;
    if (!ch.node) {
      return false;
    }
    var now = monotonicNowMs();
    if (msg === ch.lastText && (now - ch.lastAt) < ARIA_REPEAT_SUPPRESS_MS) {
      return false;
    }
    var elapsed = now - ch.lastAt;
    if (elapsed < ch.minSpacingMs) {
      ch.pendingText = msg;
      if (ch.timer === null) {
        ch.timer = window.setTimeout(function () {
          ch.timer = null;
          var queued = ch.pendingText;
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

  function getFocusableElements(container) {
    if (!container || typeof container.querySelectorAll !== "function") {
      return [];
    }
    var nodes = container.querySelectorAll(MODAL_FOCUSABLE_SELECTOR);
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

  function getModalFocusableElements() {
    return getFocusableElements(modal);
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

  function getPhysicalOrientation() {
    var so = window.screen && window.screen.orientation;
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

  function isRotateOverlayActive() {
    if (!rotateOverlay || rotateOverlay.hidden || rotateOverlay.classList.contains("dismissed")) {
      return false;
    }
    if (!rotateMediaQuery || !rotateMediaQuery.matches) {
      return false;
    }
    var physical = getPhysicalOrientation();
    if (physical === "portrait") {
      return false;
    }
    if (physical === "" && isModalOpen()) {
      return false;
    }
    return true;
  }

  function setManagedAriaHidden(el, hide) {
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
      var hasSaved = savedAriaHidden ? savedAriaHidden.has(el) : Boolean(el.__mcAriaHiddenSaved);
      if (!hasSaved) {
        return;
      }
      var prev = savedAriaHidden ? savedAriaHidden.get(el) : el.__mcAriaHiddenPrev;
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

  function syncBackgroundAriaHidden() {
    var rotateActive = isRotateOverlayActive();
    var modalActive = isModalOpen();
    var transferVisible = Boolean(transferToast && !transferToast.hidden);
    var transferInsideTopNotices = Boolean(
      topNotices && transferToast && topNotices.contains(transferToast)
    );
    setManagedAriaHidden(mainEl, rotateActive || modalActive);
    setManagedAriaHidden(dropOverlay, rotateActive || modalActive);
    setManagedAriaHidden(modalBackdrop, rotateActive);
    setManagedAriaHidden(rotateOverlay, modalActive && !rotateActive);
    setManagedAriaHidden(swToast, rotateActive || modalActive);
    setManagedAriaHidden(audioToast, rotateActive || modalActive);
    setManagedAriaHidden(storageBanner, rotateActive || modalActive);
    setManagedAriaHidden(topNotices, rotateActive ||
      (modalActive && !(transferInsideTopNotices && transferVisible)));
    if (!transferInsideTopNotices) {
      setManagedAriaHidden(transferToast, rotateActive);
    }
  }

  function restoreFocusAfterRotateOverlay(forceRestore) {
    var active = document.activeElement;
    var insideOverlay = Boolean(rotateOverlay && rotateOverlay.contains(active));
    var shouldRestore = forceRestore || insideOverlay || !active || active === document.body;
    if (!shouldRestore) {
      rotatePrevFocus = null;
      return;
    }
    if (isModalOpen() && modal) {
      var focusables = getModalFocusableElements();
      if (rotatePrevFocus && modal.contains(rotatePrevFocus) &&
          focusables.indexOf(rotatePrevFocus) !== -1 &&
          typeof rotatePrevFocus.focus === "function") {
        rotatePrevFocus.focus();
      } else if (focusables.length > 0) {
        focusables[0].focus();
      } else if (typeof modal.focus === "function") {
        modal.focus();
      }
    } else {
      focusCanvas();
    }
    rotatePrevFocus = null;
  }

  function syncRotateOverlayState() {
    var active = isRotateOverlayActive();
    if (rotateOverlay) {
      rotateOverlay.classList.toggle("mc-rotate-active", active);
    }
    if (active && !rotateOverlayActive) {
      rotateOverlayActive = true;
      var prev = document.activeElement;
      if (prev && prev !== document.body && (!rotateOverlay || !rotateOverlay.contains(prev))) {
        rotatePrevFocus = prev;
      }
      syncBackgroundAriaHidden();
      if (rotateDismiss && typeof rotateDismiss.focus === "function") {
        try {
          rotateDismiss.focus({ preventScroll: true });
        } catch (_err) {
          rotateDismiss.focus();
        }
      }
    } else if (!active && rotateOverlayActive) {
      rotateOverlayActive = false;
      syncBackgroundAriaHidden();
      restoreFocusAfterRotateOverlay(false);
    } else {
      syncBackgroundAriaHidden();
    }
  }

  function dismissRotateOverlay() {
    if (!rotateOverlay) {
      return;
    }
    rotateOverlay.classList.remove("mc-rotate-active");
    rotateOverlay.classList.add("dismissed");
    rotateOverlay.hidden = true;
    try {
      window.sessionStorage.setItem(ROTATE_DISMISSED_KEY, "1");
    } catch (_err) {
      // Ignore storage errors.
    }
    var wasActive = rotateOverlayActive;
    rotateOverlayActive = false;
    syncBackgroundAriaHidden();
    restoreFocusAfterRotateOverlay(wasActive || true);
  }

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
    rotateDismiss.addEventListener("click", dismissRotateOverlay);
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
      if (!isRotateOverlayActive()) {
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
        var focusables = getFocusableElements(rotateOverlay);
        if (focusables.length === 0) {
          event.preventDefault();
          return;
        }
        var active = document.activeElement;
        var idx = focusables.indexOf(active);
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
        if (isRotateOverlayActive()) {
          event.stopPropagation();
        }
      }, true);
    });
    document.addEventListener("focusin", function (event) {
      if (!isRotateOverlayActive() || rotateOverlay.contains(event.target)) {
        return;
      }
      if (document.activeElement !== rotateDismiss && typeof rotateDismiss.focus === "function") {
        rotateDismiss.focus();
      }
    }, true);
    syncRotateOverlayState();
  }

  function syncModalViewport() {
    if (!isModalOpen() || !window.visualViewport) {
      return;
    }
    var vv = window.visualViewport;
    var height = Math.max(120, Math.round(vv.height));
    var offsetTop = Math.max(0, Math.round(vv.offsetTop));
    var padY = 32;
    if (typeof window.getComputedStyle === "function") {
      var cs = window.getComputedStyle(modalBackdrop);
      var padTop = parseFloat(cs.paddingTop);
      var padBottom = parseFloat(cs.paddingBottom);
      if (isFinite(padTop) && isFinite(padBottom)) {
        padY = Math.ceil(padTop + padBottom);
      }
    }
    modalBackdrop.style.top = offsetTop + "px";
    modalBackdrop.style.height = height + "px";
    modalBackdrop.style.bottom = "auto";
    var isZoomed = (typeof vv.scale === "number" && vv.scale > 1.01) ||
      Math.abs(vv.offsetLeft) > 0.5;
    if (isZoomed) {
      var width = Math.max(120, Math.round(vv.width));
      var offsetLeft = Math.max(0, Math.round(vv.offsetLeft));
      modalBackdrop.style.left = offsetLeft + "px";
      modalBackdrop.style.right = "auto";
      modalBackdrop.style.width = width + "px";
    } else {
      modalBackdrop.style.left = "";
      modalBackdrop.style.right = "";
      modalBackdrop.style.width = "";
    }
    modal.style.maxHeight = Math.max(80, height - padY) + "px";
  }

  function resetModalViewport() {
    modalBackdrop.style.left = "";
    modalBackdrop.style.right = "";
    modalBackdrop.style.width = "";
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

  function showTransferToast(message, isSuccess, options) {
    if (transferToastTimer !== null) {
      window.clearTimeout(transferToastTimer);
      transferToastTimer = null;
    }
    var cleanMsg = sanitizeDisplayText(message || "Transfer failed.", MAX_TOAST_TEXT_CHARS) ||
      "Transfer failed.";
    transferToast.classList.toggle("ok", Boolean(isSuccess));
    transferToast.textContent = cleanMsg;
    transferToast.hidden = false;
    syncBackgroundAriaHidden();
    if (!options || !options.skipAnnounce) {
      announceAria(cleanMsg, !isSuccess);
    }
    transferToastTimer = window.setTimeout(function () {
      transferToast.hidden = true;
      transferToast.classList.remove("ok");
      transferToastTimer = null;
      syncBackgroundAriaHidden();
    }, isSuccess ? 2600 : 4200);
  }

  transferToast.addEventListener("click", function () {
    if (transferToastTimer !== null) {
      window.clearTimeout(transferToastTimer);
      transferToastTimer = null;
    }
    transferToast.hidden = true;
    transferToast.classList.remove("ok");
    syncBackgroundAriaHidden();
    if (isRotateOverlayActive()) {
      if (rotateDismiss && typeof rotateDismiss.focus === "function") {
        rotateDismiss.focus();
      }
    } else if (!isModalOpen()) {
      focusCanvas();
    }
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

  function formatSaveSyncError(err) {
    var name = (err && typeof err === "object" && err.name) ? String(err.name) : "";
    var rawMsg = (err && typeof err === "object" && err.message !== undefined)
      ? String(err.message)
      : String(err || "unknown error");
    var isQuota = name === "QuotaExceededError" ||
      /quota/i.test(name) ||
      /quota/i.test(rawMsg);
    if (isQuota) {
      return "Save sync failed: browser storage is full. Export a backup in Settings before reloading.";
    }
    var detail = sanitizeDisplayText(rawMsg || name || "storage error", 80) || "storage error";
    return "Save sync failed (" + detail + "). Export a backup in Settings before reloading.";
  }

  function reportSaveSyncError(err) {
    var msg = formatSaveSyncError(err);
    var alreadyShown = (storageSyncError === msg && !storageSyncErrorDismissed);
    storageSyncError = msg;
    storageSyncErrorDismissed = false;
    updateStorageBanner();
    syncBackgroundAriaHidden();
    if (!alreadyShown) {
      announceAria(msg, true);
    }
  }

  function clearSaveSyncError() {
    if (!storageSyncError && !storageSyncErrorDismissed) {
      return;
    }
    storageSyncError = "";
    storageSyncErrorDismissed = false;
    updateStorageBanner();
    syncBackgroundAriaHidden();
  }

  function installIdbfsSyncFailureObserver() {
    if (typeof FS === "undefined" || typeof FS.syncfs !== "function" || FS.__mcSyncfsWrapped) {
      return;
    }
    var origSyncfs = FS.syncfs;
    FS.__mcSyncfsWrapped = true;
    FS.syncfs = function (populate, callback) {
      var cbIdx = -1;
      if (typeof populate === "function") {
        cbIdx = 0;
      } else if (!populate && typeof callback === "function") {
        cbIdx = 1;
      }
      if (cbIdx < 0) {
        return origSyncfs.apply(this, arguments);
      }
      var args = Array.prototype.slice.call(arguments);
      var origCallback = args[cbIdx];
      args[cbIdx] = function (err) {
        if (err) {
          reportSaveSyncError(err);
        } else {
          clearSaveSyncError();
        }
        return origCallback.apply(this, arguments);
      };
      try {
        return origSyncfs.apply(this, args);
      } catch (err) {
        reportSaveSyncError(err);
        throw err;
      }
    };
  }

  function updateStorageBanner() {
    var textEl = document.getElementById("mc-storage-banner-text");
    if (storageSyncError) {
      if (storageSyncErrorDismissed) {
        storageBanner.hidden = true;
        storageBanner.classList.remove("error");
        return;
      }
      if (textEl) {
        textEl.textContent = storageSyncError;
      }
      storageBanner.classList.add("error");
      storageBanner.hidden = false;
      return;
    }
    storageBanner.classList.remove("error");
    var nonStandaloneWebKit = isNonStandaloneWebKit();
    var shouldWarn = (nonStandaloneWebKit && storagePersisted !== true) ||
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
    if (storageSyncError) {
      storageSyncErrorDismissed = true;
      updateStorageBanner();
      focusCanvas();
      return;
    }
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
    installIdbfsSyncFailureObserver();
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
    var deadline = monotonicNowMs() + limit;

    function step() {
      var remaining = deadline - monotonicNowMs();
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
    var resolveFn = null;
    if (Module && typeof Module.getWasmTableEntry === "function") {
      resolveFn = Module.getWasmTableEntry;
    } else if (typeof globalThis.getWasmTableEntry === "function") {
      resolveFn = globalThis.getWasmTableEntry;
    } else if (Module && Module.wasmTable && typeof Module.wasmTable.get === "function") {
      resolveFn = function (idx) {
        return Module.wasmTable.get(idx);
      };
    }
    if (!resolveFn) {
      // Leave callbacks intact for the next labrador_sync_idbfs_save() drain.
      console.warn("Deferring IDBFS callbacks: WASM table resolver unavailable.");
      return;
    }
    var pendingCallbacks = syncState.callbacks.splice(0, syncState.callbacks.length);
    var msg = message ? String(message) : "";
    var lenFn = (Module && typeof Module.lengthBytesUTF8 === "function")
      ? Module.lengthBytesUTF8
      : (typeof globalThis.lengthBytesUTF8 === "function" ? globalThis.lengthBytesUTF8 : null);
    var writeFn = (Module && typeof Module.stringToUTF8 === "function")
      ? Module.stringToUTF8
      : (typeof globalThis.stringToUTF8 === "function" ? globalThis.stringToUTF8 : null);
    var mallocFn = (Module && typeof Module._malloc === "function")
      ? Module._malloc
      : (typeof globalThis._malloc === "function" ? globalThis._malloc : null);
    var freeFn = (Module && typeof Module._free === "function")
      ? Module._free
      : (typeof globalThis._free === "function" ? globalThis._free : null);
    var ptr = 0;
    if (msg && lenFn && writeFn && mallocFn && freeFn) {
      var bytes = lenFn(msg) + 1;
      ptr = mallocFn(bytes);
      if (ptr) {
        writeFn(msg, ptr, bytes);
      }
    }
    try {
      for (var i = 0; i < pendingCallbacks.length; i += 1) {
        var fn = resolveFn(pendingCallbacks[i]);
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
    var syncState = globalThis.__labradorIdbfsSync;
    if (!syncState || typeof syncState !== "object" || typeof syncState.then === "function") {
      syncState = {
        inFlight: false,
        pending: false,
        callbacks: [],
        promise: null
      };
      globalThis.__labradorIdbfsSync = syncState;
    } else if (!Array.isArray(syncState.callbacks)) {
      syncState.callbacks = [];
    }
    return syncState;
  }

  function flushIdbfsDefensively() {
    if (!runtimeInitialized || !hasIdbfsSaveMount()) {
      return Promise.resolve();
    }
    var syncState = ensureSharedIdbfsSyncState();
    if (syncState.inFlight) {
      syncState.pending = true;
      return awaitPendingIdbfsSync(IDBFS_SYNC_TIMEOUT_MS);
    }
    if (typeof FS.syncFSRequests === "number" && FS.syncFSRequests > 0) {
      return Promise.resolve();
    }
    if (shellIdbfsFlush) {
      return shellIdbfsFlush;
    }
    var syncDone = false;
    var wrappedFlush = null;
    var rawFlush = new Promise(function (resolve) {
      function finish(ok, message) {
        if (syncDone) {
          return;
        }
        syncDone = true;
        syncState.inFlight = false;
        syncState.pending = false;
        if (wrappedFlush && shellIdbfsFlush === wrappedFlush) {
          shellIdbfsFlush = null;
        }
        if (wrappedFlush && syncState.promise === wrappedFlush) {
          syncState.promise = null;
        }
        drainIdbfsCallbacks(syncState, ok, message);
        resolve();
      }
      function runSync() {
        syncState.inFlight = true;
        syncState.pending = false;
        try {
          FS.syncfs(false, function (err) {
            var ok = !err;
            var msg = err ? String(err.message !== undefined ? err.message : err) : "";
            if (err) {
              console.error("Defensive IDBFS flush failed:", err);
              reportSaveSyncError(err);
            } else {
              clearSaveSyncError();
            }
            if (syncState.pending &&
                !(typeof FS.syncFSRequests === "number" && FS.syncFSRequests > 0)) {
              runSync();
              return;
            }
            finish(ok, msg);
          });
        } catch (err) {
          console.error("Defensive IDBFS flush threw:", err);
          reportSaveSyncError(err);
          finish(false, err ? String(err.message !== undefined ? err.message : err) : "IDBFS flush threw.");
        }
      }
      runSync();
    });
    if (!syncDone) {
      wrappedFlush = rawFlush;
      shellIdbfsFlush = wrappedFlush;
      syncState.promise = wrappedFlush;
    }
    return rawFlush;
  }

  function flushAndReload() {
    if (swReloadFallbackTimer !== null) {
      window.clearTimeout(swReloadFallbackTimer);
      swReloadFallbackTimer = null;
    }
    if (reloadStarted) {
      return;
    }
    reloadStarted = true;
    if (!runtimeInitialized) {
      window.location.reload();
      return;
    }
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
  var observedResumePromises = (typeof WeakSet === "function") ? new WeakSet() : null;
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
        list.push({ id: i, device: dev });
      }
    }
    return list;
  }

  function setFocusMuted(muted) {
    var desired = Boolean(muted);
    pendingFocusMuted = desired;
    if (!runtimeInitialized) {
      return;
    }
    if (Module && typeof Module._manaclub_set_focus_muted === "function") {
      try {
        Module._manaclub_set_focus_muted(desired ? 1 : 0);
      } catch (_err) {
        // Ignore bridge call errors during teardown.
      }
    }
  }

  function syncInitialFocusMuted() {
    var docHidden = document.visibilityState === "hidden";
    var hasFocusFn = typeof document.hasFocus === "function";
    var docBlurred = hasFocusFn && !document.hasFocus();
    var desired = docHidden || docBlurred || (!hasFocusFn && pendingFocusMuted === true);
    setFocusMuted(desired);
  }

  function pauseAudioForLifecycle() {
    setFocusMuted(true);
    var entries = getLiveAudioDevices();
    for (var i = 0; i < entries.length; i += 1) {
      var dev = entries[i].device;
      if (dev.suspended || dev.suspend_pending) {
        continue;
      }
      var ctx = dev.context;
      if (ctx && ctx.state === "running" && typeof ctx.suspend === "function") {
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
    var entries = getLiveAudioDevices();
    var needsResume = false;
    for (var i = 0; i < entries.length; i += 1) {
      var dev = entries[i].device;
      var state = dev.context.state;
      if (state === "interrupted" || state === "suspended") {
        // Show the resume toast even while dev.suspended or dev.resume_pending
        // is still set (iOS Safari can stall non-gesture resume()).
        if (dev.resume_pending && typeof dev.resume_pending.then === "function") {
          if (observedResumePromises) {
            if (!observedResumePromises.has(dev.resume_pending)) {
              observedResumePromises.add(dev.resume_pending);
              dev.resume_pending.then(updateAudioToast, updateAudioToast);
            }
          } else {
            dev.resume_pending.then(updateAudioToast, updateAudioToast);
          }
        }
        needsResume = true;
        break;
      }
    }
    var wasHidden = audioToast.hidden;
    audioToast.hidden = !needsResume;
    if (wasHidden && !audioToast.hidden) {
      announceAria(audioToast.textContent, false);
    }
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
    var entries = getLiveAudioDevices();
    for (var i = 0; i < entries.length; i += 1) {
      var ctx = entries[i].device.context;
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
    if (document.visibilityState === "hidden") {
      return;
    }
    setFocusMuted(false);
    hookAudioUnlockApi();
    var audioApi = Module && Module.labradorAudio;
    var entries = getLiveAudioDevices();
    for (var i = 0; i < entries.length; i += 1) {
      var devId = entries[i].id;
      var dev = entries[i].device;
      var ctx = dev.context;
      var state = ctx.state;
      if (dev.suspended || state === "interrupted" || state === "suspended") {
        var hadResumePending = Boolean(dev.resume_pending);
        var clearedSuspended = false;
        if (dev.suspended) {
          if (audioApi && typeof audioApi.resume_device === "function") {
            try {
              audioApi.resume_device(devId);
              clearedSuspended = true;
            } catch (err) {
              console.warn("Audio resume_device failed:", err);
              dev.suspended = false;
            }
          } else {
            dev.suspended = false;
          }
        }
        if (state === "interrupted" || state === "suspended") {
          // Invoke ctx.resume() directly inside the user gesture when a stalled
          // resume_pending would cause Labrador's resume_context()/unlock() to
          // short-circuit, or when resume_device/unlock are unavailable.
          var useDirectResume = Boolean(
            hadResumePending ||
            (!clearedSuspended && (!audioApi || typeof audioApi.unlock !== "function"))
          );
          if (useDirectResume) {
            if (typeof ctx.resume === "function") {
              try {
                var res = ctx.resume();
                if (res && typeof res.then === "function") {
                  res.then(updateAudioToast, function (err) {
                    console.warn("Audio resume failed:", err);
                    updateAudioToast();
                  });
                }
              } catch (err) {
                console.warn("Audio resume failed:", err);
              }
            }
          } else if (!clearedSuspended) {
            try {
              audioApi.unlock(dev);
            } catch (err) {
              console.warn("Audio resume failed:", err);
              if (typeof ctx.resume === "function") {
                try {
                  var fallbackRes = ctx.resume();
                  if (fallbackRes && typeof fallbackRes.then === "function") {
                    fallbackRes.then(updateAudioToast, updateAudioToast);
                  }
                } catch (_fallbackErr) {
                  // Ignore fallback resume failures.
                }
              }
            }
          }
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
    if (!isModalOpen() && !isRotateOverlayActive()) {
      focusCanvas();
    }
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
    if (document.visibilityState !== "hidden" &&
        (typeof document.hasFocus !== "function" || document.hasFocus())) {
      setFocusMuted(false);
    }
    syncAudioMonitors();
  });
  window.addEventListener("pageshow", function () {
    if (document.visibilityState !== "hidden") {
      setFocusMuted(false);
    }
    syncAudioMonitors();
  });
  onRuntimeInitializedHooks.push(function () {
    syncInitialFocusMuted();
    syncAudioMonitors();
  });

  function closeTextModal() {
    modalSessionId += 1;
    unbindVisualViewport();
    resetModalViewport();
    modalBackdrop.hidden = true;
    activeModalSubmit = null;
    activeModalReadOnly = false;
    modalHint.hidden = true;
    modalHint.textContent = "";
    modalTextarea.removeAttribute("aria-describedby");
    modalTextarea.readOnly = false;
    syncRotateOverlayState();
    if (isRotateOverlayActive()) {
      if (rotateDismiss && typeof rotateDismiss.focus === "function") {
        rotateDismiss.focus();
      }
    } else {
      focusCanvas();
    }
  }

  function openTextModal(title, initialText, options) {
    modalSessionId += 1;
    var session = modalSessionId;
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
    modalBackdrop.hidden = false;
    syncRotateOverlayState();
    bindVisualViewport();
    syncModalViewport();

    if (isRotateOverlayActive()) {
      rotatePrevFocus = modalTextarea;
      return;
    }

    window.setTimeout(function () {
      if (session !== modalSessionId || !isModalOpen() || isRotateOverlayActive()) {
        return;
      }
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
      var session = modalSessionId;
      var text = modalTextarea.value;
      function fallbackSelect() {
        if (session !== modalSessionId || !isModalOpen()) {
          return;
        }
        if (!isRotateOverlayActive()) {
          modalTextarea.focus();
        }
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
            if (session !== modalSessionId || !isModalOpen()) {
              return;
            }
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
      var session = modalSessionId;
      function fallbackHint() {
        if (session !== modalSessionId || !isModalOpen() || activeModalReadOnly) {
          return;
        }
        if (!isRotateOverlayActive()) {
          modalTextarea.focus();
        }
        modalHint.textContent = "Clipboard blocked. Long-press inside the box to paste.";
        modalHint.hidden = false;
        modalTextarea.setAttribute("aria-describedby", "mc-modal-hint");
      }
      if (navigator.clipboard && window.isSecureContext && typeof navigator.clipboard.readText === "function") {
        try {
          navigator.clipboard.readText().then(function (pasted) {
            if (session !== modalSessionId || !isModalOpen() || activeModalReadOnly) {
              return;
            }
            var text = typeof pasted === "string" ? pasted : "";
            if (text.length > MAX_DECK_CODE_BYTES || utf8ByteLength(text) > MAX_DECK_CODE_BYTES) {
              showTransferToast("Pasted text is too large (max 8 KB).");
              return;
            }
            modalTextarea.value = text;
            if (!isRotateOverlayActive()) {
              modalTextarea.focus();
            }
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
    if (isRotateOverlayActive() || !isModalOpen() || event.isComposing) {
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
    if (isRotateOverlayActive() || !isModalOpen() || !modal || modal.contains(event.target)) {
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

  function computeCrc32(bytes) {
    if (!crc32Table) {
      crc32Table = new Uint32Array(256);
      for (var n = 0; n < 256; n += 1) {
        var c = n;
        for (var k = 0; k < 8; k += 1) {
          c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
        }
        crc32Table[n] = c >>> 0;
      }
    }
    var crc = 0xffffffff;
    for (var i = 0; i < bytes.length; i += 1) {
      crc = crc32Table[(crc ^ bytes[i]) & 0xff] ^ (crc >>> 8);
    }
    return (crc ^ 0xffffffff) >>> 0;
  }

  function hasZip64ExtraField(bytes, offset, length) {
    var pos = 0;
    while (pos + 4 <= length) {
      var id = bytes[offset + pos] | (bytes[offset + pos + 1] << 8);
      var size = bytes[offset + pos + 2] | (bytes[offset + pos + 3] << 8);
      if (id === 0x0001) {
        return true;
      }
      if (size > length - (pos + 4)) {
        return false;
      }
      pos += 4 + size;
    }
    return false;
  }

  function normalizeSafeZipPath(rawPath) {
    if (typeof rawPath !== "string" || !rawPath) {
      return null;
    }
    if (utf8ByteLength(rawPath) > MAX_ZIP_PATH_BYTES) {
      return null;
    }
    if (rawPath.charAt(0) === "/" || rawPath.charAt(0) === "\\") {
      return null;
    }
    var normalized = "";
    for (var i = 0; i < rawPath.length; i += 1) {
      var ch = rawPath.charAt(i);
      var code = rawPath.charCodeAt(i);
      if (code < 0x20 || code === 0x7f) {
        return null;
      }
      if (ch === ":" || ch === "<" || ch === ">" || ch === "\"" ||
          ch === "|" || ch === "?" || ch === "*") {
        return null;
      }
      normalized += (ch === "\\") ? "/" : ch;
    }
    if (normalized.charAt(normalized.length - 1) === "/") {
      return null;
    }
    var parts = normalized.split("/");
    if (parts.length > MAX_ZIP_PATH_SEGMENTS) {
      return null;
    }
    for (var p = 0; p < parts.length; p += 1) {
      var seg = parts[p];
      if (!seg || seg === "." || seg === "..") {
        return null;
      }
      var lastCh = seg.charAt(seg.length - 1);
      if (lastCh === " " || lastCh === ".") {
        return null;
      }
      var dotIdx = seg.indexOf(".");
      var stem = (dotIdx >= 0 ? seg.slice(0, dotIdx) : seg).toUpperCase();
      if (/^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])$/.test(stem)) {
        return null;
      }
    }
    return normalized;
  }

  function isAllowedPackExtension(relPath) {
    var slash = relPath.lastIndexOf("/");
    var base = slash >= 0 ? relPath.slice(slash + 1) : relPath;
    if (!base) {
      return false;
    }
    var dot = base.lastIndexOf(".");
    if (dot <= 0) {
      return false;
    }
    var ext = base.slice(dot).toLowerCase();
    return ext === ".json" || ext === ".png" || ext === ".ogg";
  }

  function readFileAsArrayBuffer(file) {
    if (typeof file.arrayBuffer === "function") {
      return file.arrayBuffer();
    }
    return new Promise(function (resolve, reject) {
      var reader = new FileReader();
      reader.onload = function () {
        if (reader.result instanceof ArrayBuffer) {
          resolve(reader.result);
        } else {
          reject(new Error("Could not read ZIP file bytes."));
        }
      };
      reader.onerror = function () {
        reject(reader.error || new Error("Failed to read ZIP file."));
      };
      reader.readAsArrayBuffer(file);
    });
  }

  function concatenateChunks(chunks, totalBytes) {
    var out = new Uint8Array(totalBytes);
    var offset = 0;
    for (var i = 0; i < chunks.length; i += 1) {
      out.set(chunks[i], offset);
      offset += chunks[i].byteLength;
    }
    return out;
  }

  function inflateRawBounded(compBytes, expectedSize, entryName) {
    var safeLabel = formatZipEntryLabel(entryName);
    if (typeof DecompressionStream !== "function") {
      return Promise.reject(new Error(
        "Browser lacks DecompressionStream('deflate-raw'); use a STORE ZIP or update your browser."
      ));
    }
    var reader = null;
    var writer = null;
    var writePromise = null;
    var streamFinished = false;
    try {
      var ds = new DecompressionStream("deflate-raw");
      if (typeof Blob === "function" && typeof Blob.prototype.stream === "function") {
        reader = new Blob([compBytes]).stream().pipeThrough(ds).getReader();
      } else {
        writer = ds.writable.getWriter();
        reader = ds.readable.getReader();
        writePromise = writer.write(compBytes).then(function () {
          return writer.close();
        });
        writePromise.catch(function () {});
      }
    } catch (err) {
      if (writer) {
        writer.abort().catch(function () {});
      }
      return Promise.reject(new Error(
        "Failed to initialize DEFLATE decoder for '" + safeLabel + "': " +
        (err && err.message ? err.message : String(err))
      ));
    }

    function abortStreams() {
      if (reader) {
        reader.cancel().catch(function () {});
      }
      if (writer && !streamFinished) {
        writer.abort().catch(function () {});
      }
    }

    var chunks = [];
    var total = 0;
    function pump() {
      return reader.read().then(function (step) {
        if (step.done) {
          streamFinished = true;
          return (writePromise ? writePromise : Promise.resolve()).then(function () {
            if (total !== expectedSize) {
              throw new Error(
                "ZIP entry '" + safeLabel + "' inflated size (" + total +
                ") does not match header (" + expectedSize + ")."
              );
            }
            return concatenateChunks(chunks, total);
          });
        }
        var chunk = step.value;
        var chunkLen = chunk ? chunk.byteLength : 0;
        if (chunkLen > 0) {
          if (total + chunkLen > MAX_ZIP_ENTRY_BYTES || total + chunkLen > expectedSize) {
            abortStreams();
            throw new Error(
              "ZIP entry '" + safeLabel + "' exceeds declared or 8 MiB size limit."
            );
          }
          chunks.push(chunk);
          total += chunkLen;
        }
        return pump();
      });
    }
    return pump().catch(function (err) {
      abortStreams();
      throw new Error(
        "Failed to inflate ZIP entry '" + safeLabel + "': " +
        (err && err.message ? err.message : String(err))
      );
    });
  }

  function ensureFsDir(absPath) {
    var parts = absPath.split("/").filter(Boolean);
    var cur = "";
    for (var i = 0; i < parts.length; i += 1) {
      cur += "/" + parts[i];
      try {
        var st = FS.stat(cur);
        if (!FS.isDir(st.mode)) {
          throw new Error("Path exists and is not a directory: " + cur);
        }
      } catch (err) {
        if (err && err.message && err.message.indexOf("not a directory") !== -1) {
          throw err;
        }
        FS.mkdir(cur);
      }
    }
  }

  function rmTreeFs(absPath) {
    try {
      var st = FS.lstat(absPath);
      if (FS.isDir(st.mode)) {
        var entries = FS.readdir(absPath);
        for (var i = 0; i < entries.length; i += 1) {
          var name = entries[i];
          if (name === "." || name === "..") {
            continue;
          }
          rmTreeFs(absPath + "/" + name);
        }
        FS.rmdir(absPath);
      } else {
        FS.unlink(absPath);
      }
    } catch (_err) {
      // Best-effort cleanup of staged directory.
    }
  }

  function makeRandomHexNonce(byteCount) {
    var buf = new Uint8Array(byteCount);
    if (typeof crypto !== "undefined" && typeof crypto.getRandomValues === "function") {
      crypto.getRandomValues(buf);
    } else {
      for (var i = 0; i < byteCount; i += 1) {
        buf[i] = Math.floor(Math.random() * 256);
      }
    }
    var hex = "";
    for (var j = 0; j < buf.length; j += 1) {
      hex += (buf[j] < 16 ? "0" : "") + buf[j].toString(16);
    }
    return hex;
  }

  function isActiveStagedDir(absPath) {
    for (var i = 0; i < pendingPackZipQueue.length; i += 1) {
      if (pendingPackZipQueue[i] && pendingPackZipQueue[i].stagedDir === absPath) {
        return true;
      }
    }
    return false;
  }

  function cleanupOrphanPackStagingDirs() {
    if (zipImportInFlight || typeof FS === "undefined" ||
        typeof FS.readdir !== "function" || typeof FS.lstat !== "function") {
      return;
    }
    var packsRoot = "/save/ManaClub/packs";
    var entries;
    try {
      var st = FS.stat(packsRoot);
      if (!FS.isDir(st.mode)) {
        return;
      }
      entries = FS.readdir(packsRoot);
    } catch (_err) {
      return;
    }
    var removedAny = false;
    for (var i = 0; i < entries.length; i += 1) {
      var name = entries[i];
      if (name === "." || name === "..") {
        continue;
      }
      if (name.indexOf(".incoming_") !== 0 &&
          name.indexOf(".staging_") !== 0 &&
          name.indexOf(".old_") !== 0) {
        continue;
      }
      var fullPath = packsRoot + "/" + name;
      if (isActiveStagedDir(fullPath)) {
        continue;
      }
      rmTreeFs(fullPath);
      removedAny = true;
    }
    if (removedAny) {
      flushIdbfsDefensively();
    }
  }

  onRuntimeInitializedHooks.push(cleanupOrphanPackStagingDirs);

  function enqueuePackZipEvent(evt) {
    if (pendingPackZipQueue.length >= MAX_ZIP_QUEUE_LEN) {
      var dropped = pendingPackZipQueue.shift();
      if (dropped && dropped.stagedDir) {
        rmTreeFs(dropped.stagedDir);
      }
    }
    pendingPackZipQueue.push(evt);
  }

  function reportPackZipError(message) {
    var msg = sanitizeDisplayText(message || "Pack ZIP import failed.", MAX_TOAST_TEXT_CHARS) ||
      "Pack ZIP import failed.";
    enqueuePackZipEvent({ ok: false, error: msg, announced: true });
    showTransferToast(msg, false);
  }

  function parsePackZipDirectory(buffer) {
    var bytes = new Uint8Array(buffer);
    var len = bytes.byteLength;
    if (len < 22) {
      throw new Error("ZIP archive is too small or truncated.");
    }
    if (len > MAX_ZIP_ARCHIVE_BYTES) {
      throw new Error("ZIP archive exceeds maximum size of 24 MiB.");
    }
    var view = new DataView(buffer, 0, len);
    var maxScan = Math.min(len - 22, 65535);
    var minPos = (len - 22) - maxScan;
    var eocdPos = -1;
    for (var pos = len - 22; pos >= minPos; pos -= 1) {
      if (view.getUint32(pos, true) === 0x06054b50) {
        var commentLen = view.getUint16(pos + 20, true);
        if (commentLen === len - (pos + 22)) {
          eocdPos = pos;
          break;
        }
      }
      if (pos === 0) {
        break;
      }
    }
    if (eocdPos < 0) {
      throw new Error("ZIP archive is missing a valid End of Central Directory record.");
    }
    if (eocdPos >= 20 && view.getUint32(eocdPos - 20, true) === 0x07064b50) {
      throw new Error("ZIP64 archives are not supported.");
    }

    var diskNum = view.getUint16(eocdPos + 4, true);
    var cdDisk = view.getUint16(eocdPos + 6, true);
    var entriesOnDisk = view.getUint16(eocdPos + 8, true);
    var totalEntries = view.getUint16(eocdPos + 10, true);
    var cdSize = view.getUint32(eocdPos + 12, true);
    var cdOffset = view.getUint32(eocdPos + 16, true);

    if (diskNum !== 0 || cdDisk !== 0 || entriesOnDisk !== totalEntries) {
      throw new Error("Multi-disk ZIP archives are not supported.");
    }
    if (totalEntries === 0xffff || cdSize === 0xffffffff || cdOffset === 0xffffffff) {
      throw new Error("ZIP64 archives are not supported.");
    }
    if (totalEntries > MAX_ZIP_ENTRIES) {
      throw new Error("ZIP archive contains " + totalEntries + " entries (maximum is 1024).");
    }
    if (cdOffset > eocdPos || cdSize > eocdPos - cdOffset) {
      throw new Error("ZIP central directory bounds are invalid.");
    }

    var nameDecoder = new TextDecoder("utf-8", { fatal: true });
    var cdEnd = cdOffset + cdSize;
    var cdPos = cdOffset;
    var headerTotal = 0;
    var entries = [];

    for (var i = 0; i < totalEntries; i += 1) {
      if (cdPos > cdEnd || cdEnd - cdPos < 46) {
        throw new Error("ZIP central directory entry is truncated.");
      }
      if (view.getUint32(cdPos, true) !== 0x02014b50) {
        throw new Error("ZIP central directory entry has an invalid signature.");
      }
      var versionMadeBy = view.getUint16(cdPos + 4, true);
      var flags = view.getUint16(cdPos + 8, true);
      var method = view.getUint16(cdPos + 10, true);
      var crc32 = view.getUint32(cdPos + 16, true) >>> 0;
      var compSize = view.getUint32(cdPos + 20, true) >>> 0;
      var uncompSize = view.getUint32(cdPos + 24, true) >>> 0;
      var nameLen = view.getUint16(cdPos + 28, true);
      var extraLen = view.getUint16(cdPos + 30, true);
      var commentLenCd = view.getUint16(cdPos + 32, true);
      var diskStart = view.getUint16(cdPos + 34, true);
      var externalAttr = view.getUint32(cdPos + 38, true) >>> 0;
      var localOffset = view.getUint32(cdPos + 42, true) >>> 0;

      var varLen = nameLen + extraLen + commentLenCd;
      if (varLen > cdEnd - (cdPos + 46)) {
        throw new Error("ZIP central directory variable fields are truncated.");
      }

      var rawNameBytes = bytes.subarray(cdPos + 46, cdPos + 46 + nameLen);
      var rawName;
      try {
        rawName = nameDecoder.decode(rawNameBytes);
      } catch (_err) {
        throw new Error("ZIP archive contains a non-UTF-8 filename.");
      }
      if (diskStart !== 0) {
        throw new Error("Multi-disk ZIP entries are not supported.");
      }
      if (compSize === 0xffffffff || uncompSize === 0xffffffff ||
          localOffset === 0xffffffff ||
          hasZip64ExtraField(bytes, cdPos + 46 + nameLen, extraLen)) {
        throw new Error("ZIP64 entries are not supported.");
      }
      if ((flags & 0x0041) !== 0) {
        throw new Error("Encrypted ZIP entries are not supported: '" + formatZipEntryLabel(rawName) + "'.");
      }

      var unixType = (externalAttr >>> 16) & 0xf000;
      if (unixType === 0xa000) {
        throw new Error("Symlink entries are not permitted in pack ZIP: '" + formatZipEntryLabel(rawName) + "'.");
      }
      var madeByOs = (versionMadeBy >>> 8) & 0xff;
      if ((madeByOs === 3 || madeByOs === 19) &&
          unixType !== 0 && unixType !== 0x8000 && unixType !== 0x4000) {
        throw new Error("Special filesystem entries are not permitted: '" + formatZipEntryLabel(rawName) + "'.");
      }
      if (!rawName) {
        throw new Error("ZIP archive contains an entry with an empty filename.");
      }

      var lastCh = rawName.charAt(rawName.length - 1);
      var isDir = lastCh === "/" || lastCh === "\\" || unixType === 0x4000;
      if (isDir) {
        var dirTrimmed = rawName.replace(/[\\/]+$/, "");
        var safeDir = normalizeSafeZipPath(dirTrimmed);
        if (!safeDir) {
          throw new Error("Unsafe directory path in ZIP archive: '" + formatZipEntryLabel(rawName) + "'.");
        }
        if (uncompSize !== 0 || method !== 0) {
          throw new Error("Malformed directory entry in ZIP archive: '" + formatZipEntryLabel(safeDir) + "'.");
        }
        cdPos += 46 + varLen;
        continue;
      }

      var normPath = normalizeSafeZipPath(rawName);
      if (!normPath) {
        throw new Error("Unsafe path in ZIP archive: '" + formatZipEntryLabel(rawName) + "'.");
      }
      var normLabel = formatZipEntryLabel(normPath);
      if (!isAllowedPackExtension(normPath)) {
        throw new Error(
          "Disallowed file extension in ZIP archive: '" + normLabel +
          "' (allowed: .json, .png, .ogg)."
        );
      }
      if (method !== 0 && method !== 8) {
        throw new Error(
          "Unsupported compression method " + method + " for '" + normLabel + "'."
        );
      }
      if (uncompSize > MAX_ZIP_ENTRY_BYTES) {
        throw new Error("ZIP entry '" + normLabel + "' exceeds 8 MiB per-file limit.");
      }
      if (uncompSize > MAX_ZIP_TOTAL_BYTES - headerTotal) {
        throw new Error("ZIP archive exceeds 32 MiB total uncompressed limit.");
      }
      headerTotal += uncompSize;

      if (localOffset > cdOffset || cdOffset - localOffset < 30) {
        throw new Error("ZIP local file header offset is out of bounds for '" + normLabel + "'.");
      }
      if (view.getUint32(localOffset, true) !== 0x04034b50) {
        throw new Error("ZIP local file header signature is invalid for '" + normLabel + "'.");
      }
      var lhFlags = view.getUint16(localOffset + 6, true);
      var lhMethod = view.getUint16(localOffset + 8, true);
      var lhNameLen = view.getUint16(localOffset + 26, true);
      var lhExtraLen = view.getUint16(localOffset + 28, true);
      if ((lhFlags & 0x0041) !== 0) {
        throw new Error("Encrypted ZIP local header is not supported: '" + normLabel + "'.");
      }
      if (lhMethod !== method) {
        throw new Error("ZIP compression method mismatch for '" + normLabel + "'.");
      }
      var lhVar = lhNameLen + lhExtraLen;
      if (lhVar > cdOffset - (localOffset + 30)) {
        throw new Error("ZIP local file header fields are truncated for '" + normLabel + "'.");
      }
      var dataOffset = localOffset + 30 + lhVar;
      if (compSize > cdOffset - dataOffset) {
        throw new Error("ZIP entry data exceeds archive bounds for '" + normLabel + "'.");
      }

      entries.push({
        normalizedPath: normPath,
        strippedPath: normPath,
        method: method,
        crc32: crc32,
        compSize: compSize,
        uncompSize: uncompSize,
        localOffset: localOffset,
        dataOffset: dataOffset,
        localEnd: dataOffset + compSize
      });
      cdPos += 46 + varLen;
    }

    var intervals = entries.map(function (e) {
      return [e.localOffset, e.localEnd];
    }).sort(function (a, b) {
      return a[0] - b[0];
    });
    for (var j = 1; j < intervals.length; j += 1) {
      if (intervals[j][0] < intervals[j - 1][1]) {
        throw new Error("ZIP archive contains overlapping entry ranges.");
      }
    }

    var manifests = [];
    for (var m = 0; m < entries.length; m += 1) {
      var ep = entries[m].normalizedPath;
      var slashIdx = ep.lastIndexOf("/");
      var base = slashIdx >= 0 ? ep.slice(slashIdx + 1) : ep;
      if (base.toLowerCase() === "pack.json") {
        manifests.push(ep);
      }
    }
    if (manifests.length === 0) {
      throw new Error("ZIP archive is missing pack.json.");
    }
    if (manifests.length > 1) {
      throw new Error("ZIP archive contains multiple pack.json files.");
    }

    var manifestPath = manifests[0];
    var wrapperPrefix = "";
    var firstSlash = manifestPath.indexOf("/");
    if (firstSlash >= 0) {
      if (manifestPath.indexOf("/", firstSlash + 1) >= 0) {
        throw new Error(
          "pack.json must be at archive root or inside a single top-level directory."
        );
      }
      wrapperPrefix = manifestPath.slice(0, firstSlash + 1);
    }

    var seenLower = new Set();
    for (var s = 0; s < entries.length; s += 1) {
      var entry = entries[s];
      if (wrapperPrefix) {
        if (entry.normalizedPath.indexOf(wrapperPrefix) !== 0) {
          throw new Error(
            "ZIP archive mixes files outside wrapper directory '" + formatZipEntryLabel(wrapperPrefix) + "'."
          );
        }
        entry.strippedPath = entry.normalizedPath.slice(wrapperPrefix.length);
      }
      var safeStripped = normalizeSafeZipPath(entry.strippedPath);
      if (!safeStripped) {
        throw new Error("Unsafe stripped path in ZIP archive: '" + formatZipEntryLabel(entry.strippedPath) + "'.");
      }
      var lower = safeStripped.toLowerCase();
      if (seenLower.has(lower)) {
        throw new Error("ZIP archive contains duplicate entry path: '" + formatZipEntryLabel(safeStripped) + "'.");
      }
      seenLower.add(lower);
    }

    return { bytes: bytes, entries: entries };
  }

  function handlePackZipFile(file) {
    if (!file) {
      return;
    }
    if (zipImportInFlight) {
      showTransferToast("Pack import already in progress.", false);
      return;
    }
    if (!runtimeInitialized || typeof FS === "undefined" || typeof FS.writeFile !== "function") {
      reportPackZipError("Wait for ManaClub to finish loading before importing a pack.");
      return;
    }
    var fileName = String(file.name || "");
    if (!/\.zip$/i.test(fileName)) {
      reportPackZipError("Please select or drop a .zip pack archive.");
      return;
    }
    if (file.size <= 0) {
      reportPackZipError("ZIP archive is empty.");
      return;
    }
    if (file.size > MAX_ZIP_ARCHIVE_BYTES) {
      reportPackZipError("ZIP archive exceeds maximum size of 24 MiB.");
      return;
    }

    zipImportInFlight = true;
    showTransferToast("Reading pack ZIP...", true, { skipAnnounce: true });
    var stageRoot = null;
    var stageCreated = false;

    readFileAsArrayBuffer(file).then(function (buffer) {
      var parsed = parsePackZipDirectory(buffer);
      var totalActual = 0;
      var inflatedFiles = [];
      var chain = Promise.resolve();
      parsed.entries.forEach(function (entry) {
        chain = chain.then(function () {
          var entryLabel = formatZipEntryLabel(entry.strippedPath);
          var compBytes = parsed.bytes.subarray(entry.dataOffset, entry.dataOffset + entry.compSize);
          var dataPromise;
          if (entry.method === 0) {
            if (entry.compSize !== entry.uncompSize) {
              throw new Error(
                "ZIP STORE entry '" + entryLabel + "' has mismatched sizes."
              );
            }
            dataPromise = Promise.resolve(compBytes);
          } else {
            dataPromise = inflateRawBounded(compBytes, entry.uncompSize, entry.strippedPath);
          }
          return dataPromise.then(function (data) {
            if (data.byteLength > MAX_ZIP_ENTRY_BYTES) {
              throw new Error("ZIP entry '" + entryLabel + "' exceeds 8 MiB limit.");
            }
            if (data.byteLength > MAX_ZIP_TOTAL_BYTES - totalActual) {
              throw new Error("ZIP archive exceeds 32 MiB total uncompressed limit.");
            }
            var crc = data.byteLength === 0 ? 0 : computeCrc32(data);
            if (crc !== entry.crc32) {
              throw new Error("CRC-32 mismatch for ZIP entry '" + entryLabel + "'.");
            }
            totalActual += data.byteLength;
            inflatedFiles.push({ path: entry.strippedPath, data: data });
          });
        });
      });

      return chain.then(function () {
        var nonce = Date.now().toString(36) + "_" + (++zipImportNonce) + "_" + makeRandomHexNonce(8);
        stageRoot = "/save/ManaClub/packs/.incoming_" + nonce;
        ensureFsDir("/save/ManaClub/packs");
        // Create stageRoot directly so any collision fails instead of reusing/deleting an existing entry.
        FS.mkdir(stageRoot);
        stageCreated = true;

        for (var i = 0; i < inflatedFiles.length; i += 1) {
          var item = inflatedFiles[i];
          var fullPath = stageRoot + "/" + item.path;
          var slashIdx = fullPath.lastIndexOf("/");
          if (slashIdx > stageRoot.length) {
            ensureFsDir(fullPath.slice(0, slashIdx));
          }
          FS.writeFile(fullPath, item.data);
        }
        inflatedFiles = null;
        var committedStage = stageRoot;
        stageRoot = null;
        stageCreated = false;
        enqueuePackZipEvent({ ok: true, stagedDir: committedStage });
        showTransferToast("Validating pack archive...", true, { skipAnnounce: true });
        announceAria("Pack archive staged for validation.", false);
      });
    }).catch(function (err) {
      if (stageCreated && stageRoot) {
        rmTreeFs(stageRoot);
      }
      stageRoot = null;
      stageCreated = false;
      reportPackZipError(err && err.message ? err.message : String(err));
    }).then(function () {
      zipImportInFlight = false;
      if (!isModalOpen() && !isRotateOverlayActive()) {
        focusCanvas();
      }
    });
  }

  function eventHasFiles(event) {
    var dt = event && event.dataTransfer;
    if (!dt || !dt.types) {
      return false;
    }
    for (var i = 0; i < dt.types.length; i += 1) {
      if (dt.types[i] === "Files") {
        return true;
      }
    }
    return false;
  }

  function hideDropOverlay() {
    dragDepth = 0;
    if (dropOverlay) {
      dropOverlay.hidden = true;
    }
  }

  if (zipInput) {
    zipInput.addEventListener("change", function () {
      var file = zipInput.files && zipInput.files[0];
      zipInput.value = "";
      if (file) {
        handlePackZipFile(file);
      } else {
        focusCanvas();
      }
    });
    zipInput.addEventListener("cancel", function () {
      zipInput.value = "";
      focusCanvas();
    });
  }

  window.addEventListener("dragenter", function (event) {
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
  window.addEventListener("dragover", function (event) {
    if (!eventHasFiles(event)) {
      return;
    }
    event.preventDefault();
    if (event.dataTransfer) {
      event.dataTransfer.dropEffect = isModalOpen() ? "none" : "copy";
    }
  });
  window.addEventListener("dragleave", function (event) {
    if (dragDepth > 0) {
      dragDepth -= 1;
    }
    if (dragDepth === 0 || !event.relatedTarget) {
      hideDropOverlay();
    }
  });
  window.addEventListener("drop", function (event) {
    if (!eventHasFiles(event)) {
      hideDropOverlay();
      return;
    }
    event.preventDefault();
    hideDropOverlay();
    if (isModalOpen()) {
      return;
    }
    var files = event.dataTransfer && event.dataTransfer.files;
    if (!files || files.length === 0) {
      return;
    }
    if (files.length > 1) {
      reportPackZipError("Drop a single .zip pack archive at a time.");
      return;
    }
    handlePackZipFile(files[0]);
  });
  window.addEventListener("blur", hideDropOverlay);

  window.ManaClubBridge = {
    isNonStandaloneWebKit: isNonStandaloneWebKit,
    requestStoragePersistence: requestStoragePersistence,
    announce: announceAria,

    requestImportPackZip: function () {
      if (!zipInput) {
        return false;
      }
      if (!storagePersisted) {
        storagePersistAttempted = false;
        requestStoragePersistence();
      }
      zipInput.value = "";
      zipInput.click();
      return true;
    },

    pollPackZipImport: function () {
      return pendingPackZipQueue.length > 0 ? pendingPackZipQueue.shift() : null;
    },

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

    var watchedSwWorkers = (typeof WeakSet === "function") ? new WeakSet() : null;

    function triggerSwReload() {
      if (refreshing) {
        return;
      }
      refreshing = true;
      swToast.disabled = true;
      swToast.textContent = "Reloading...";
      flushAndReload();
    }

    function ensureSwChannel() {
      if (swChannel || typeof BroadcastChannel !== "function") {
        return swChannel;
      }
      try {
        swChannel = new BroadcastChannel(SW_CHANNEL_NAME);
        swChannel.addEventListener("message", function (event) {
          var data = event && event.data;
          if (data && data.type === "SW_RELOAD_INITIATED" && !refreshing) {
            showUpdateActiveToast();
          }
        });
      } catch (_err) {
        swChannel = null;
      }
      return swChannel;
    }

    function showUpdateToast(worker) {
      if (refreshing) {
        return;
      }
      var nextText = "Update available — Tap to reload";
      var wasHidden = swToast.hidden;
      var changed = swToast.textContent !== nextText;
      waitingWorker = worker;
      swReloadOnly = false;
      swToast.disabled = false;
      swToast.textContent = nextText;
      swToast.hidden = false;
      if (wasHidden || changed) {
        announceAria(nextText, false);
      }
    }

    function showUpdateActiveToast() {
      if (refreshing) {
        return;
      }
      var nextText = "Update active — Tap to reload";
      var wasHidden = swToast.hidden;
      var changed = swToast.textContent !== nextText;
      waitingWorker = null;
      swReloadOnly = true;
      swToast.disabled = false;
      swToast.textContent = nextText;
      swToast.hidden = false;
      if (wasHidden || changed) {
        announceAria(nextText, false);
      }
    }

    function watchInstallingWorker(newWorker) {
      if (!newWorker || typeof newWorker.addEventListener !== "function") {
        return;
      }
      if (watchedSwWorkers) {
        if (watchedSwWorkers.has(newWorker)) {
          return;
        }
        watchedSwWorkers.add(newWorker);
      } else if (newWorker.__mcWatched) {
        return;
      } else {
        newWorker.__mcWatched = true;
      }
      newWorker.addEventListener("statechange", function () {
        if (newWorker.state === "installed" && navigator.serviceWorker.controller) {
          showUpdateToast(newWorker);
        } else if (newWorker.state === "redundant" && waitingWorker === newWorker) {
          var replacement = (swRegistration && swRegistration.waiting &&
            swRegistration.waiting !== newWorker)
            ? swRegistration.waiting
            : null;
          if (replacement) {
            showUpdateToast(replacement);
          } else if (!refreshing) {
            waitingWorker = null;
            swToast.hidden = true;
          }
        }
      });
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
      var targetWorker = waitingWorker || (swRegistration && swRegistration.waiting) || null;
      if (swReloadOnly || !targetWorker) {
        triggerSwReload();
        return;
      }
      if (targetWorker.state === "redundant" || targetWorker.state === "activated") {
        var nextWaiting = (swRegistration && swRegistration.waiting &&
          swRegistration.waiting !== targetWorker)
          ? swRegistration.waiting
          : null;
        if (nextWaiting && nextWaiting.state !== "redundant" && nextWaiting.state !== "activated") {
          targetWorker = nextWaiting;
          waitingWorker = nextWaiting;
        } else {
          triggerSwReload();
          return;
        }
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
      var skipHandled = false;
      if (typeof targetWorker.addEventListener === "function") {
        targetWorker.addEventListener("statechange", function () {
          if (skipHandled || refreshing) {
            return;
          }
          if (targetWorker.state === "redundant" || targetWorker.state === "activated") {
            skipHandled = true;
            triggerSwReload();
          }
        });
      }
      if (swReloadFallbackTimer !== null) {
        window.clearTimeout(swReloadFallbackTimer);
      }
      swReloadFallbackTimer = window.setTimeout(function () {
        swReloadFallbackTimer = null;
        if (!refreshing) {
          triggerSwReload();
        }
      }, SW_RELOAD_FALLBACK_MS);
      try {
        targetWorker.postMessage({ type: "SKIP_WAITING" });
      } catch (_err) {
        skipHandled = true;
        triggerSwReload();
      }
    });

    navigator.serviceWorker.addEventListener("controllerchange", function () {
      if (loading) {
        updateOfflineBadge();
      }
      warmOptionalAudio();
      if (!hadController) {
        hadController = true;
        if (!userTriggeredUpdate) {
          return;
        }
      }
      if (refreshing) {
        return;
      }
      if (!userTriggeredUpdate) {
        showUpdateActiveToast();
        return;
      }
      triggerSwReload();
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
        if (registration.installing) {
          watchInstallingWorker(registration.installing);
        }
        registration.addEventListener("updatefound", function () {
          watchInstallingWorker(registration.installing);
        });
      }).catch(function (err) {
        console.warn("Service worker registration skipped:", err);
      });
    });
  }
})();
