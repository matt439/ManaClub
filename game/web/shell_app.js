import {
  initDom,
  setOverlayQueries,
  syncBackgroundAriaHidden,
  announceAria,
  showTransferToast,
  focusCanvas,
  isNonStandaloneWebKit,
  ensureFsDir,
  rmTreeFs
} from "./shell_dom.js";
import {
  initIdbfs,
  isZipImportInFlight,
  setZipImportInFlight,
  flushIdbfsDefensively,
  flushAndReload,
  requestPersistentStorageIfNeeded,
  getStorageStatus
} from "./shell_idbfs.js";
import {
  initAudio,
  registerLifecycleFlush
} from "./shell_audio.js";
import {
  initOverlays,
  openTextModal,
  closeTextModal,
  isModalOpen,
  isRotateOverlayActive,
  isContextLostOverlayActive
} from "./shell_overlays.js";
import { initBridge } from "./shell_bridge.js";
import { initServiceWorker } from "./shell_sw.js";

initDom();
initIdbfs();
initOverlays({
  flushAndReload,
  onOverlayToggle: syncBackgroundAriaHidden
});
setOverlayQueries({
  isModalOpen,
  isRotateOverlayActive,
  isContextLostOverlayActive
});
initAudio();
registerLifecycleFlush(flushIdbfsDefensively);
initBridge({
  openTextModal,
  closeTextModal,
  isModalOpen,
  isRotateOverlayActive,
  isContextLostOverlayActive,
  announceAria,
  showTransferToast,
  flushIdbfsDefensively,
  isZipImportInFlight,
  setZipImportInFlight,
  getStorageStatus,
  requestPersistentStorageIfNeeded,
  isNonStandaloneWebKit,
  focusCanvas,
  ensureFsDir,
  rmTreeFs
});
initServiceWorker({
  flushAndReload,
  announceAria
});
syncBackgroundAriaHidden();
