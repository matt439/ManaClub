import {
  getEls,
  announceAria,
  getModule,
} from "./shell_dom.js";

const AUDIO_RETRY_DELAY_MS = 150;

let initialized = false;
let runtimeInitialized = false;
let pendingFocusMuted = null;
let audioRetryTimer = null;
let isOverlayBlockingFocusFn = null;
const lifecycleFlushCallbacks = [];
const trackedAudioContexts = (typeof WeakSet === "function") ? new WeakSet() : null;
const observedResumePromises = (typeof WeakSet === "function") ? new WeakSet() : null;

function getAudioToastEl() {
  const els = typeof getEls === "function" ? getEls() : null;
  return (els && els.audioToast) || document.getElementById("mc-audio-toast");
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

function isBlockingOverlayVisible() {
  if (typeof isOverlayBlockingFocusFn === "function") {
    return Boolean(isOverlayBlockingFocusFn());
  }
  const modalBackdrop = document.getElementById("mc-modal-backdrop");
  if (modalBackdrop && !modalBackdrop.hidden) {
    return true;
  }
  const rotateOverlay = document.getElementById("mc-rotate-overlay");
  if (rotateOverlay && rotateOverlay.classList.contains("mc-rotate-active")) {
    return true;
  }
  const contextLostOverlay = document.getElementById("mc-context-lost-overlay");
  if (contextLostOverlay && !contextLostOverlay.hidden) {
    return true;
  }
  return false;
}

function markUserGestureSafe() {
  const boot = globalThis.__mcShellBoot;
  if (boot && typeof boot.markUserGesture === "function") {
    boot.markUserGesture();
  }
}

function runLifecycleFlushes(reason) {
  for (let i = 0; i < lifecycleFlushCallbacks.length; i += 1) {
    try {
      lifecycleFlushCallbacks[i](reason);
    } catch (_err) {
      // Ignore flush callback errors during lifecycle transitions.
    }
  }
}

function getLiveAudioDevices() {
  const mod = resolveModule();
  const audioApi = mod && mod.labradorAudio;
  if (!audioApi || !Array.isArray(audioApi.devices)) {
    return [];
  }
  const list = [];
  for (let i = 0; i < audioApi.devices.length; i += 1) {
    const dev = audioApi.devices[i];
    if (dev && !dev.closing && dev.context && dev.context.state !== "closed") {
      list.push({ id: i, device: dev });
    }
  }
  return list;
}

export function setFocusMuted(muted) {
  const desired = Boolean(muted);
  pendingFocusMuted = desired;
  if (!runtimeInitialized) {
    return;
  }
  const mod = resolveModule();
  if (mod && typeof mod._manaclub_set_focus_muted === "function") {
    try {
      mod._manaclub_set_focus_muted(desired ? 1 : 0);
    } catch (_err) {
      // Ignore bridge call errors during teardown.
    }
  }
}

function syncInitialFocusMuted() {
  const docHidden = document.visibilityState === "hidden";
  const hasFocusFn = typeof document.hasFocus === "function";
  const docBlurred = hasFocusFn && !document.hasFocus();
  const desired = docHidden || docBlurred || (!hasFocusFn && pendingFocusMuted === true);
  setFocusMuted(desired);
}

export function showAudioToast() {
  const audioToast = getAudioToastEl();
  if (!audioToast) {
    return;
  }
  if (document.visibilityState === "hidden") {
    audioToast.hidden = true;
    return;
  }
  const wasHidden = audioToast.hidden;
  audioToast.hidden = false;
  if (wasHidden) {
    announceAria(audioToast.textContent, false);
  }
}

export function hideAudioToast() {
  const audioToast = getAudioToastEl();
  if (!audioToast) {
    return;
  }
  audioToast.hidden = true;
}

function updateAudioToast() {
  const audioToast = getAudioToastEl();
  if (!audioToast) {
    return;
  }
  const visible = document.visibilityState !== "hidden";
  if (!visible) {
    hideAudioToast();
    return;
  }
  const entries = getLiveAudioDevices();
  let needsResume = false;
  for (let i = 0; i < entries.length; i += 1) {
    const dev = entries[i].device;
    const state = dev.context.state;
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
  if (needsResume) {
    showAudioToast();
  } else {
    hideAudioToast();
  }
}

function hookAudioUnlockApi() {
  const mod = resolveModule();
  const audioApi = mod && mod.labradorAudio;
  if (!audioApi || typeof audioApi.unlock !== "function" || audioApi.__mcUnlockHooked) {
    return;
  }
  const origUnlock = audioApi.unlock;
  audioApi.__mcUnlockHooked = true;
  audioApi.unlock = function () {
    const result = origUnlock.apply(this, arguments);
    syncAudioMonitors();
    return result;
  };
}

function syncAudioMonitors() {
  hookAudioUnlockApi();
  const entries = getLiveAudioDevices();
  for (let i = 0; i < entries.length; i += 1) {
    const ctx = entries[i].device.context;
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

function pauseAudioForLifecycle() {
  setFocusMuted(true);
  const entries = getLiveAudioDevices();
  for (let i = 0; i < entries.length; i += 1) {
    const dev = entries[i].device;
    if (dev.suspended || dev.suspend_pending) {
      continue;
    }
    const ctx = dev.context;
    if (ctx && ctx.state === "running" && typeof ctx.suspend === "function") {
      try {
        const res = ctx.suspend();
        if (res && typeof res.catch === "function") {
          res.catch(() => {});
        }
      } catch (_err) {
        // Ignore suspend failures during page teardown.
      }
    }
  }
  hideAudioToast();
}

export function resumeAudioIfNeeded() {
  if (document.visibilityState === "hidden") {
    return;
  }
  syncAudioMonitors();
}

export function unlockAudio() {
  markUserGestureSafe();
  if (document.visibilityState === "hidden") {
    return;
  }
  setFocusMuted(false);
  hookAudioUnlockApi();
  const mod = resolveModule();
  const audioApi = mod && mod.labradorAudio;
  const entries = getLiveAudioDevices();
  for (let i = 0; i < entries.length; i += 1) {
    const devId = entries[i].id;
    const dev = entries[i].device;
    const ctx = dev.context;
    const state = ctx.state;
    if (dev.suspended || state === "interrupted" || state === "suspended") {
      const hadResumePending = Boolean(dev.resume_pending);
      let clearedSuspended = false;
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
        const useDirectResume = Boolean(
          hadResumePending ||
          (!clearedSuspended && (!audioApi || typeof audioApi.unlock !== "function"))
        );
        if (useDirectResume) {
          if (typeof ctx.resume === "function") {
            try {
              const res = ctx.resume();
              if (res && typeof res.then === "function") {
                res.then(updateAudioToast, (err) => {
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
                const fallbackRes = ctx.resume();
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
  audioRetryTimer = window.setTimeout(() => {
    audioRetryTimer = null;
    syncAudioMonitors();
  }, AUDIO_RETRY_DELAY_MS);
}

export function registerLifecycleFlush(flushFn) {
  if (typeof flushFn !== "function") {
    return;
  }
  if (lifecycleFlushCallbacks.indexOf(flushFn) === -1) {
    lifecycleFlushCallbacks.push(flushFn);
  }
}

export function initAudio(options) {
  const opts = options || {};
  if (typeof opts.isOverlayBlockingFocus === "function") {
    isOverlayBlockingFocusFn = opts.isOverlayBlockingFocus;
  }
  if (typeof opts.onFlush === "function") {
    registerLifecycleFlush(opts.onFlush);
  }

  if (initialized) {
    return;
  }
  initialized = true;

  const audioToast = getAudioToastEl();
  if (audioToast) {
    audioToast.addEventListener("click", () => {
      unlockAudio();
      if (!isBlockingOverlayVisible()) {
        focusCanvasSafe();
      }
    });
  }

  window.addEventListener("touchend", unlockAudio, { passive: true });
  window.addEventListener("pointerup", unlockAudio, { passive: true });
  window.addEventListener("pointerdown", () => {
    markUserGestureSafe();
    resumeAudioIfNeeded();
  }, { passive: true });
  window.addEventListener("keydown", () => {
    markUserGestureSafe();
    resumeAudioIfNeeded();
  }, { passive: true });

  document.addEventListener("visibilitychange", () => {
    if (document.visibilityState === "hidden") {
      pauseAudioForLifecycle();
      runLifecycleFlushes("visibilitychange_hidden");
    } else {
      setFocusMuted(false);
      resumeAudioIfNeeded();
    }
  });
  window.addEventListener("blur", () => {
    setFocusMuted(true);
  });
  window.addEventListener("focus", () => {
    if (document.visibilityState !== "hidden") {
      setFocusMuted(false);
      resumeAudioIfNeeded();
    }
  });
  window.addEventListener("beforeunload", () => {
    runLifecycleFlushes("beforeunload");
  });
  window.addEventListener("pagehide", () => {
    pauseAudioForLifecycle();
    runLifecycleFlushes("pagehide");
  });
  document.addEventListener("freeze", () => {
    pauseAudioForLifecycle();
    runLifecycleFlushes("freeze");
  });
  document.addEventListener("resume", () => {
    if (document.visibilityState !== "hidden" &&
        (typeof document.hasFocus !== "function" || document.hasFocus())) {
      setFocusMuted(false);
    }
    resumeAudioIfNeeded();
  });
  window.addEventListener("pageshow", () => {
    if (document.visibilityState !== "hidden") {
      setFocusMuted(false);
    }
    resumeAudioIfNeeded();
  });

  const onReady = () => {
    runtimeInitialized = true;
    syncInitialFocusMuted();
    syncAudioMonitors();
  };

  const boot = globalThis.__mcShellBoot;
  if (boot && typeof boot.onRuntimeInitialized === "function") {
    boot.onRuntimeInitialized(onReady);
  }
}
