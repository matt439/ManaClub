"use strict";

(function () {
  var canvas = document.getElementById("canvas");
  var statusLine = document.getElementById("status");
  var statusText = document.getElementById("status-text");
  var statusProgress = document.getElementById("status-progress");
  var statusPct = document.getElementById("status-pct");
  var statusOfflineBadge = document.getElementById("status-offline-badge");
  var statusRetry = document.getElementById("status-retry");

  var loading = true;
  var splashHidden = false;
  var runtimeInitialized = false;
  var preRunExecuted = false;
  var userGestureSeen = false;
  var lastStatusText = "";
  var maxRunDependencies = 0;

  var onRuntimeInitializedHooks = [];
  var onPreRunHooks = [];
  var earlyIdbfsErrors = [];

  window.__mcEarlyIdbfsErrors = earlyIdbfsErrors;
  window.__mcEarlyIdbfsError = null;
  window.__mcIdbfsObserverCallback = null;
  window.__mcContextHandlers = { onLost: null, onRestored: null };
  window.__mcContextLostPending = false;
  window.__mcLifecycleHandlers = { onQuit: null, onError: null, onAbort: null };

  if (canvas) {
    canvas.addEventListener("contextmenu", function (event) {
      event.preventDefault();
    });
  }
  if (statusRetry) {
    statusRetry.addEventListener("click", function () {
      window.location.reload();
    });
  }

  function focusCanvas() {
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

  function markUserGesture() {
    userGestureSeen = true;
  }

  function hasUserGesture() {
    return userGestureSeen;
  }

  if (canvas) {
    canvas.addEventListener("pointerdown", focusCanvas, { passive: true, once: true });
    canvas.addEventListener("touchstart", focusCanvas, { passive: true, once: true });
    canvas.addEventListener("webglcontextlost", function (event) {
      var handlers = window.__mcContextHandlers;
      if (!handlers || typeof handlers.onLost !== "function") {
        // Preserve restoration eligibility and buffer loss until shell_overlays.js attaches.
        if (event && typeof event.preventDefault === "function") {
          event.preventDefault();
        }
        window.__mcContextLostPending = true;
      }
    }, false);
  }

  ["pointerdown", "touchstart", "keydown"].forEach(function (eventName) {
    window.addEventListener(eventName, markUserGesture, { passive: true, once: true });
  });

  function setOfflineBadge(visible) {
    if (!statusOfflineBadge) {
      return;
    }
    var swActive;
    if (typeof visible === "boolean") {
      swActive = visible;
    } else {
      swActive = Boolean(
        typeof navigator !== "undefined" &&
        "serviceWorker" in navigator &&
        navigator.serviceWorker.controller
      );
    }
    statusOfflineBadge.hidden = !swActive;
  }

  function setProgress(percent, label) {
    if (!statusProgress) {
      return;
    }
    var clamped = Math.max(0, Math.min(100, Math.round(percent)));
    statusProgress.value = clamped;
    statusProgress.setAttribute("aria-valuenow", String(clamped));
    statusProgress.setAttribute("aria-valuetext", label || (clamped + "%"));
    if (statusPct) {
      statusPct.textContent = clamped + "%";
    }
  }

  function showStatus(text, isError) {
    if (!statusLine) {
      return;
    }
    statusLine.className = isError ? "error" : "";
    if (statusText) {
      statusText.setAttribute("role", isError ? "alert" : "status");
      statusText.setAttribute("aria-live", isError ? "assertive" : "polite");
      statusText.textContent = text;
    }
    if (statusRetry) {
      statusRetry.hidden = !isError;
    }
    statusLine.hidden = false;
    splashHidden = false;
  }

  function showFatal(text) {
    loading = false;
    showStatus(text ? String(text) : "An unexpected error occurred. Reload to try again.", true);
  }

  function hideSplash() {
    loading = false;
    splashHidden = true;
    setProgress(100, "Ready");
    if (statusText) {
      statusText.textContent = "";
    }
    if (statusRetry) {
      statusRetry.hidden = true;
    }
    if (statusLine) {
      statusLine.className = "";
      statusLine.hidden = true;
    }
    focusCanvas();
  }

  function applyBootPhase(text) {
    if (!loading) {
      return;
    }
    var msg = (text === undefined || text === null) ? "" : String(text);
    if (msg === lastStatusText) {
      return;
    }
    lastStatusText = msg;

    var progressMatch = msg.match(/\(\s*(\d+(?:\.\d+)?)\s*\/\s*(\d+)\s*\)/);
    if (progressMatch) {
      var loaded = parseFloat(progressMatch[1]);
      var total = parseFloat(progressMatch[2]);
      if (total > 0 && isFinite(loaded) && isFinite(total)) {
        var downloadPct = Math.max(0, Math.min(100, Math.round((loaded / total) * 100)));
        var barPct = Math.min(82, Math.round(downloadPct * 0.82));
        setProgress(barPct, "Downloading assets (" + downloadPct + "%)");
        showStatus("Downloading assets...", false);
        return;
      }
    }

    var lower = msg.toLowerCase();
    if (lower.indexOf("download") !== -1) {
      showStatus("Downloading assets...", false);
    } else if (lower.indexOf("prepar") !== -1 || lower.indexOf("compil") !== -1) {
      if (statusProgress && statusProgress.value < 88) {
        setProgress(88, "Preparing WebAssembly...");
      }
      showStatus("Preparing WebAssembly...", false);
    } else if (lower.indexOf("running") !== -1 || lower.indexOf("start") !== -1 || lower.indexOf("complete") !== -1) {
      setProgress(96, "Starting...");
      showStatus("Starting...", false);
    } else if (msg === "") {
      setProgress(98, "Starting...");
      showStatus("Starting...", false);
    } else {
      showStatus(msg, false);
    }
  }

  function loadFailed() {
    if (!loading) {
      return;
    }
    showFatal("Failed to load ManaClub. Check your connection and reload.");
  }

  function recordAndNotifyIdbfsSync(isPopulate, err) {
    if (err) {
      var entry = { populate: Boolean(isPopulate), err: err };
      earlyIdbfsErrors.push(entry);
      window.__mcEarlyIdbfsError = entry;
    }
    var cb = window.__mcIdbfsObserverCallback;
    if (typeof cb === "function") {
      try {
        cb(Boolean(isPopulate), err || null);
      } catch (observerErr) {
        console.warn("IDBFS observer callback failed:", observerErr);
      }
    }
  }

  function installEarlyIdbfsSyncFailureObserver() {
    var fs = (typeof FS !== "undefined") ? FS : (window.Module && window.Module.FS);
    if (!fs || typeof fs.syncfs !== "function" || fs.__mcSyncfsWrapped) {
      return;
    }
    var origSyncfs = fs.syncfs;
    fs.__mcSyncfsWrapped = true;
    fs.syncfs = function (populate, callback) {
      var isPopulate = false;
      var cbIdx = -1;
      if (typeof populate === "function") {
        isPopulate = false;
        cbIdx = 0;
      } else {
        isPopulate = Boolean(populate);
        if (typeof callback === "function") {
          cbIdx = 1;
        }
      }
      var args = Array.prototype.slice.call(arguments);
      if (cbIdx >= 0) {
        var origCallback = args[cbIdx];
        args[cbIdx] = function (err) {
          recordAndNotifyIdbfsSync(isPopulate, err || null);
          return origCallback.apply(this, arguments);
        };
      }
      try {
        return origSyncfs.apply(this, args);
      } catch (err) {
        recordAndNotifyIdbfsSync(isPopulate, err);
        throw err;
      }
    };
  }

  function runPreRunHooks() {
    preRunExecuted = true;
    // Runs FIFO BEFORE Emscripten --pre-js idbfs_mount.js mounts /save and calls FS.syncfs(true, ...).
    installEarlyIdbfsSyncFailureObserver();
    var pending = onPreRunHooks.splice(0, onPreRunHooks.length);
    for (var i = 0; i < pending.length; i += 1) {
      try {
        pending[i]();
      } catch (err) {
        console.warn("preRun hook failed:", err);
      }
    }
  }

  function onPreRun(fn) {
    if (typeof fn !== "function") {
      return;
    }
    if (preRunExecuted) {
      try {
        fn();
      } catch (err) {
        console.warn("preRun hook failed:", err);
      }
      return;
    }
    onPreRunHooks.push(fn);
  }

  function onRuntimeInitialized(fn) {
    if (typeof fn !== "function") {
      return;
    }
    if (runtimeInitialized) {
      try {
        fn();
      } catch (err) {
        console.warn("Runtime init hook failed:", err);
      }
      return;
    }
    onRuntimeInitializedHooks.push(fn);
  }

  function setContextHandlers(handlers) {
    var next = handlers || {};
    var onLost = typeof next.onLost === "function" ? next.onLost : null;
    var onRestored = typeof next.onRestored === "function" ? next.onRestored : null;
    window.__mcContextHandlers = { onLost: onLost, onRestored: onRestored };
    if (window.__mcContextLostPending && onLost) {
      window.__mcContextLostPending = false;
      try {
        onLost();
      } catch (err) {
        console.warn("Deferred onContextLost handler failed:", err);
      }
    }
  }

  function setLifecycleHandlers(handlers) {
    var next = handlers || {};
    window.__mcLifecycleHandlers = {
      onQuit: typeof next.onQuit === "function" ? next.onQuit : null,
      onError: typeof next.onError === "function" ? next.onError : null,
      onAbort: typeof next.onAbort === "function" ? next.onAbort : null
    };
  }

  function getEarlyIdbfsErrors() {
    return earlyIdbfsErrors.slice();
  }

  function clearEarlyIdbfsError() {
    earlyIdbfsErrors.length = 0;
    window.__mcEarlyIdbfsError = null;
  }

  setOfflineBadge();
  setProgress(0, "Downloading assets...");

  var Module = {
    canvas: canvas,
    // Push our preRun observer synchronously BEFORE ManaClub.js (idbfs_mount.js) appends mountHook.
    preRun: [runPreRunHooks],
    setStatus: function (text) {
      applyBootPhase(text);
    },
    monitorRunDependencies: function (left) {
      if (!loading) {
        return;
      }
      var count = Number(left);
      if (!isFinite(count) || count < 0) {
        return;
      }
      if (count > maxRunDependencies) {
        maxRunDependencies = count;
      }
      if (count > 0 && maxRunDependencies > 0) {
        var doneRatio = (maxRunDependencies - count) / maxRunDependencies;
        var pct = Math.max(82, Math.min(96, Math.round(82 + doneRatio * 14)));
        setProgress(pct, "Preparing WebAssembly...");
        showStatus("Preparing WebAssembly...", false);
      } else if (maxRunDependencies > 0) {
        setProgress(98, "Starting...");
        showStatus("Starting...", false);
      }
    },
    onRuntimeInitialized: function () {
      runtimeInitialized = true;
      installEarlyIdbfsSyncFailureObserver();
      hideSplash();
      var pending = onRuntimeInitializedHooks.splice(0, onRuntimeInitializedHooks.length);
      for (var i = 0; i < pending.length; i += 1) {
        try {
          pending[i]();
        } catch (err) {
          console.warn("Runtime init hook failed:", err);
        }
      }
    },
    onContextLost: function () {
      var handlers = window.__mcContextHandlers;
      if (handlers && typeof handlers.onLost === "function") {
        window.__mcContextLostPending = false;
        try {
          handlers.onLost();
        } catch (err) {
          console.warn("onContextLost handler failed:", err);
        }
      } else {
        window.__mcContextLostPending = true;
      }
    },
    onContextRestored: function () {
      window.__mcContextLostPending = false;
      var handlers = window.__mcContextHandlers;
      if (handlers && typeof handlers.onRestored === "function") {
        try {
          handlers.onRestored();
        } catch (err) {
          console.warn("onContextRestored handler failed:", err);
        }
      }
    },
    onQuit: function () {
      loading = false;
      var handlers = window.__mcLifecycleHandlers;
      if (handlers && typeof handlers.onQuit === "function") {
        try {
          handlers.onQuit();
        } catch (err) {
          console.warn("onQuit handler failed:", err);
        }
      }
      showStatus("Closed. Reload the page to play again.", false);
    },
    onError: function (message) {
      var handlers = window.__mcLifecycleHandlers;
      if (handlers && typeof handlers.onError === "function") {
        try {
          handlers.onError(message);
        } catch (err) {
          console.warn("onError handler failed:", err);
        }
      }
      showFatal(message);
    },
    onAbort: function (message) {
      var handlers = window.__mcLifecycleHandlers;
      if (handlers && typeof handlers.onAbort === "function") {
        try {
          handlers.onAbort(message);
        } catch (err) {
          console.warn("onAbort handler failed:", err);
        }
      }
      showFatal(
        message
          ? "ManaClub stopped unexpectedly: " + String(message)
          : "Failed to load ManaClub. Check your connection and reload."
      );
    }
  };

  window.Module = Module;
  window.__mcOnRuntimeInitialized = onRuntimeInitialized;
  window.__mcRegisterPreRunHook = onPreRun;
  window.__mcOnPreRun = onPreRun;
  window.__mcShellBoot = {
    setProgress: setProgress,
    hideSplash: hideSplash,
    showStatus: showStatus,
    showFatal: showFatal,
    setOfflineBadge: setOfflineBadge,
    focusCanvas: focusCanvas,
    onRuntimeInitialized: onRuntimeInitialized,
    onPreRun: onPreRun,
    setContextHandlers: setContextHandlers,
    setLifecycleHandlers: setLifecycleHandlers,
    getEarlyIdbfsErrors: getEarlyIdbfsErrors,
    clearEarlyIdbfsError: clearEarlyIdbfsError,
    markUserGesture: markUserGesture,
    hasUserGesture: hasUserGesture,
    getCanvas: function () {
      return canvas;
    },
    isSplashHidden: function () {
      return splashHidden;
    },
    isLoading: function () {
      return loading;
    },
    isRuntimeInitialized: function () {
      return runtimeInitialized;
    }
  };

  window.addEventListener("unhandledrejection", loadFailed);
  window.addEventListener("error", function (event) {
    if (event && (event.target === window || (event.target && event.target.tagName === "SCRIPT"))) {
      loadFailed();
    }
  }, true);
})();
