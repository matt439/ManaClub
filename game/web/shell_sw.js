import { getEls, announceAria } from "./shell_dom.js";
import { flushAndReload as defaultFlushAndReload } from "./shell_idbfs.js";

const SW_UPDATE_THROTTLE_MS = 60 * 1000;
const SW_CHANNEL_NAME = "manaclub-sw-updates";
const OPTIONAL_AUDIO_WARM_DELAY_MS = 250;
const SW_RELOAD_FALLBACK_MS = 4000;

let initialized = false;
let flushAndReloadFn = defaultFlushAndReload;
let swReloadFallbackTimer = null;

function isServiceWorkerSupported() {
  return (
    typeof navigator !== "undefined" &&
    "serviceWorker" in navigator &&
    (window.location.protocol === "https:" ||
      window.location.hostname === "localhost" ||
      window.location.hostname === "127.0.0.1")
  );
}

export function initServiceWorker(options) {
  const opts = options || {};
  if (typeof opts.flushAndReload === "function") {
    flushAndReloadFn = opts.flushAndReload;
  }
  if (initialized || !isServiceWorkerSupported()) {
    return;
  }
  initialized = true;

  const els = (typeof getEls === "function" ? getEls() : null) || {};
  const swToast = els.swToast || document.getElementById("mc-sw-toast");
  if (!swToast) {
    return;
  }

  const boot = window.__mcShellBoot || null;
  let runtimeInitialized = false;
  let optionalAudioWarmed = false;
  let waitingWorker = null;
  let swRegistration = null;
  let lastSwUpdateCheckMs = 0;
  let refreshing = false;
  let hadController = Boolean(navigator.serviceWorker.controller);
  let userTriggeredUpdate = false;
  let swReloadOnly = false;
  let swRetryUpdate = false;
  let swFailedDuringCheck = false;
  let swChannel = null;
  const watchedSwWorkers = (typeof WeakSet === "function") ? new WeakSet() : null;

  function setOfflineBadge() {
    if (boot && typeof boot.setOfflineBadge === "function") {
      boot.setOfflineBadge();
    }
  }

  function warmOptionalAudio() {
    if (optionalAudioWarmed || !runtimeInitialized) {
      return;
    }
    if (typeof navigator !== "undefined" && navigator.onLine === false) {
      return;
    }
    const target = navigator.serviceWorker.controller ||
      (swRegistration && swRegistration.active);
    if (!target || typeof target.postMessage !== "function") {
      return;
    }
    optionalAudioWarmed = true;
    window.setTimeout(function () {
      if (typeof navigator !== "undefined" && navigator.onLine === false) {
        optionalAudioWarmed = false;
        return;
      }
      const active = navigator.serviceWorker.controller ||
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

  if (boot && typeof boot.onRuntimeInitialized === "function") {
    boot.onRuntimeInitialized(function () {
      runtimeInitialized = true;
      warmOptionalAudio();
    });
  }

  function triggerSwReload() {
    if (refreshing) {
      return;
    }
    refreshing = true;
    if (swReloadFallbackTimer !== null) {
      window.clearTimeout(swReloadFallbackTimer);
      swReloadFallbackTimer = null;
    }
    swRetryUpdate = false;
    swToast.classList.remove("error");
    swToast.disabled = true;
    swToast.textContent = "Reloading...";
    if (typeof flushAndReloadFn === "function") {
      flushAndReloadFn();
    } else {
      window.location.reload();
    }
  }

  function ensureSwChannel() {
    if (swChannel || typeof BroadcastChannel !== "function") {
      return swChannel;
    }
    try {
      swChannel = new BroadcastChannel(SW_CHANNEL_NAME);
      swChannel.addEventListener("message", function (event) {
        const data = event && event.data;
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
    const nextText = "Update available — Tap to reload";
    const wasHidden = swToast.hidden;
    const changed = swToast.textContent !== nextText || swToast.classList.contains("error");
    waitingWorker = worker;
    swReloadOnly = false;
    swRetryUpdate = false;
    swToast.classList.remove("error");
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
    const nextText = "Update active — Tap to reload";
    const wasHidden = swToast.hidden;
    const changed = swToast.textContent !== nextText || swToast.classList.contains("error");
    waitingWorker = null;
    swReloadOnly = true;
    swRetryUpdate = false;
    swToast.classList.remove("error");
    swToast.disabled = false;
    swToast.textContent = nextText;
    swToast.hidden = false;
    if (wasHidden || changed) {
      announceAria(nextText, false);
    }
  }

  function showSwErrorToast(message) {
    if (refreshing) {
      return;
    }
    const nextText = message || "Update failed. Tap to retry.";
    const wasHidden = swToast.hidden;
    const changed = swToast.textContent !== nextText || !swToast.classList.contains("error");
    waitingWorker = null;
    swReloadOnly = false;
    swRetryUpdate = true;
    swToast.classList.add("error");
    swToast.disabled = false;
    swToast.textContent = nextText;
    swToast.hidden = false;
    if (wasHidden || changed) {
      announceAria(nextText, false);
    }
  }

  function clearSwErrorToast() {
    if (!swRetryUpdate) {
      return;
    }
    swRetryUpdate = false;
    swToast.classList.remove("error");
    swToast.disabled = false;
    swToast.hidden = true;
  }

  function runUpdateCheck() {
    if (!swRegistration || typeof swRegistration.update !== "function") {
      return;
    }
    swFailedDuringCheck = false;
    lastSwUpdateCheckMs = Date.now();
    swRegistration.update().then(function () {
      if (swRetryUpdate && !swFailedDuringCheck && !waitingWorker &&
          !(swRegistration && swRegistration.waiting) &&
          !(swRegistration && swRegistration.installing)) {
        clearSwErrorToast();
      }
    }).catch(function () {
      if (typeof navigator !== "undefined" && navigator.onLine !== false) {
        showSwErrorToast("Update check failed. Tap to retry.");
      }
    });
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

    let reachedInstalled = newWorker.state === "installed" ||
      newWorker.state === "activating" ||
      newWorker.state === "activated";

    newWorker.addEventListener("statechange", function () {
      if (newWorker.state === "installed") {
        reachedInstalled = true;
        if (navigator.serviceWorker.controller) {
          showUpdateToast(newWorker);
        }
      } else if (newWorker.state === "redundant") {
        const replacement = (swRegistration && swRegistration.waiting &&
          swRegistration.waiting !== newWorker)
          ? swRegistration.waiting
          : null;
        if (waitingWorker === newWorker) {
          if (replacement) {
            showUpdateToast(replacement);
          } else if (!refreshing) {
            waitingWorker = null;
            swToast.classList.remove("error");
            swToast.hidden = true;
          }
        } else if (!reachedInstalled && navigator.serviceWorker.controller && !refreshing) {
          if (replacement) {
            showUpdateToast(replacement);
          } else {
            swFailedDuringCheck = true;
            showSwErrorToast("Update failed. Tap to retry.");
          }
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

  window.addEventListener("online", function () {
    optionalAudioWarmed = false;
    warmOptionalAudio();
  });

  swToast.addEventListener("click", function () {
    if (refreshing) {
      return;
    }
    if (swRetryUpdate) {
      if (swRegistration && typeof swRegistration.update === "function" &&
          (typeof navigator === "undefined" || navigator.onLine !== false)) {
        swToast.classList.remove("error");
        swToast.disabled = true;
        swToast.textContent = "Checking for update...";
        runUpdateCheck();
      } else {
        clearSwErrorToast();
      }
      return;
    }
    let targetWorker = waitingWorker || (swRegistration && swRegistration.waiting) || null;
    if (swReloadOnly || !targetWorker) {
      triggerSwReload();
      return;
    }
    if (targetWorker.state === "redundant" || targetWorker.state === "activated") {
      const nextWaiting = (swRegistration && swRegistration.waiting &&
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
    swToast.classList.remove("error");
    swToast.disabled = true;
    swToast.textContent = "Reloading...";
    userTriggeredUpdate = true;
    const channel = ensureSwChannel();
    if (channel) {
      try {
        channel.postMessage({ type: "SW_RELOAD_INITIATED", at: Date.now() });
      } catch (_err) {
        // Ignore broadcast errors.
      }
    }
    let skipHandled = false;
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
    if (!boot || typeof boot.isSplashHidden !== "function" || !boot.isSplashHidden()) {
      setOfflineBadge();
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
    const now = Date.now();
    if (now - lastSwUpdateCheckMs >= SW_UPDATE_THROTTLE_MS) {
      runUpdateCheck();
    }
  });

  function registerSw() {
    navigator.serviceWorker.register("./sw.js", { scope: "./", updateViaCache: "none" }).then(function (registration) {
      swRegistration = registration;
      lastSwUpdateCheckMs = Date.now();
      setOfflineBadge();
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
  }

  if (document.readyState === "complete") {
    registerSw();
  } else {
    window.addEventListener("load", registerSw, { once: true });
  }
}
