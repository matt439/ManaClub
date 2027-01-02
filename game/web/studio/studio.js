// Zero-backend, strict-CSP controller for ManaClub Browser Pack Studio (/studio/).
// Uses only textContent/createElement (zero innerHTML, zero inline styles/handlers).

import {
  ALLOWED_STUDIO_ROOT_JSON_FILES,
  buildDeterministicZip,
  isAllowedStudioJsonPath,
  isValidSlug,
  unpackPackZip,
} from './studio_zip.js';

const PREFERRED_TAB_ORDER = [
  'pack.json',
  'palette.json',
  'cards.json',
  'decks.json',
  'clubs.json',
  'puzzles.json',
  'boosters.json',
  'beats.json',
  'spire.json',
  'quests.json',
  'achievements.json',
  'bounties.json',
  'rivals.json',
  'tutorial.json',
];

const OPTIONAL_FILE_TEMPLATES = {
  'palette.json': JSON.stringify({ colors: [] }, null, 2) + '\n',
  'boosters.json': '[]\n',
  'puzzles.json': '[]\n',
  'achievements.json': '[]\n',
  'bounties.json': '[]\n',
  'quests.json': '[]\n',
  'rivals.json': '[]\n',
  'tutorial.json': JSON.stringify({ hints: [] }, null, 2) + '\n',
  'beats.json': '[]\n',
  'spire.json': JSON.stringify({ relics: [], encounters: [] }, null, 2) + '\n',
};

const REQUIRED_CORE_FILES = new Set(['pack.json', 'cards.json', 'decks.json', 'clubs.json']);
const AUTO_VALIDATE_DELAY_MS = 700;
const textEncoder = new TextEncoder();

const dom = {
  packBadge: document.getElementById('studio-pack-badge'),
  workerPill: document.getElementById('studio-worker-pill'),
  banner: document.getElementById('studio-banner'),
  bannerText: document.getElementById('studio-banner-text'),
  btnBannerDismiss: document.getElementById('btn-banner-dismiss'),
  btnScaffold: document.getElementById('btn-scaffold'),
  btnImportZip: document.getElementById('btn-import-zip'),
  btnValidate: document.getElementById('btn-validate'),
  btnSolvePuzzles: document.getElementById('btn-solve-puzzles'),
  btnQuickBalance: document.getElementById('btn-quick-balance'),
  btnExportZip: document.getElementById('btn-export-zip'),
  fileTabs: document.getElementById('studio-file-tabs'),
  btnAddFile: document.getElementById('btn-add-file'),
  activeFile: document.getElementById('studio-active-file'),
  dirtyFlag: document.getElementById('studio-dirty-flag'),
  jsonState: document.getElementById('studio-json-state'),
  btnFormatJson: document.getElementById('btn-format-json'),
  btnDeleteFile: document.getElementById('btn-delete-file'),
  editor: document.getElementById('studio-editor'),
  cursorPos: document.getElementById('studio-cursor-pos'),
  byteInfo: document.getElementById('studio-byte-info'),
  assetInfo: document.getElementById('studio-asset-info'),
  chkAutoValidate: document.getElementById('chk-auto-validate'),
  panelTabs: {
    diagnostics: document.getElementById('tab-diagnostics'),
    puzzles: document.getElementById('tab-puzzles'),
    balance: document.getElementById('tab-balance'),
    playtest: document.getElementById('tab-playtest'),
  },
  panels: {
    diagnostics: document.getElementById('panel-diagnostics'),
    puzzles: document.getElementById('panel-puzzles'),
    balance: document.getElementById('panel-balance'),
    playtest: document.getElementById('panel-playtest'),
  },
  statCards: document.getElementById('stat-cards'),
  statDecks: document.getElementById('stat-decks'),
  statClubs: document.getElementById('stat-clubs'),
  statPuzzles: document.getElementById('stat-puzzles'),
  statBoosters: document.getElementById('stat-boosters'),
  diagSummary: document.getElementById('diag-summary'),
  diagList: document.getElementById('diag-list'),
  inputPuzzleNodes: document.getElementById('input-puzzle-nodes'),
  btnRunPuzzles: document.getElementById('btn-run-puzzles'),
  puzzleSummary: document.getElementById('puzzle-summary'),
  puzzleList: document.getElementById('puzzle-list'),
  inputBalanceGames: document.getElementById('input-balance-games'),
  inputBalanceDecks: document.getElementById('input-balance-decks'),
  btnRunBalance: document.getElementById('btn-run-balance'),
  balanceSummary: document.getElementById('balance-summary'),
  balanceList: document.getElementById('balance-list'),
  playtestPackId: document.getElementById('playtest-pack-id'),
  playtestDisplayName: document.getElementById('playtest-display-name'),
  playtestJsonCount: document.getElementById('playtest-json-count'),
  playtestAssetCount: document.getElementById('playtest-asset-count'),
  btnPlaytestExport: document.getElementById('btn-playtest-export'),
  zipInput: document.getElementById('studio-zip-input'),
  dropOverlay: document.getElementById('studio-drop-overlay'),
  modalScaffold: document.getElementById('modal-scaffold'),
  formScaffold: document.getElementById('form-scaffold'),
  scaffoldPackId: document.getElementById('scaffold-pack-id'),
  scaffoldDisplayName: document.getElementById('scaffold-display-name'),
  scaffoldError: document.getElementById('scaffold-error'),
  btnScaffoldCancel: document.getElementById('btn-scaffold-cancel'),
  modalAddFile: document.getElementById('modal-add-file'),
  formAddFile: document.getElementById('form-add-file'),
  addFileSelect: document.getElementById('add-file-select'),
  addFileLocaleWrap: document.getElementById('add-file-locale-wrap'),
  addFileLocale: document.getElementById('add-file-locale'),
  addFileError: document.getElementById('add-file-error'),
  btnAddFileCancel: document.getElementById('btn-add-file-cancel'),
  ariaPolite: document.getElementById('studio-aria-polite'),
  ariaAssertive: document.getElementById('studio-aria-assertive'),
};

const state = {
  jsonFiles: new Map(),
  binaryFiles: new Map(),
  activeFile: 'pack.json',
  packId: '',
  displayName: '',
  dirty: false,
  workerReady: false,
  busy: false,
  diagnosticsByFile: new Map(),
  autoValidateTimer: null,
  dragDepth: 0,
};

let worker = null;
let nextRequestId = 1;
const pendingRequests = new Map();

function announce(message, assertive = false) {
  const target = assertive ? dom.ariaAssertive : dom.ariaPolite;
  if (!target) {
    return;
  }
  target.textContent = '';
  window.setTimeout(() => {
    target.textContent = String(message || '');
  }, 10);
}

function showBanner(message, kind = 'info') {
  dom.bannerText.textContent = String(message || '');
  dom.banner.className = 'studio-banner';
  if (kind === 'ok' || kind === 'error' || kind === 'warn') {
    dom.banner.classList.add(kind);
  }
  dom.banner.hidden = false;
  announce(message, kind === 'error');
}

function hideBanner() {
  dom.banner.hidden = true;
}

function setWorkerStatus(kind, label) {
  dom.workerPill.className = `studio-pill ${kind}`;
  dom.workerPill.textContent = label;
}

function setBusy(busy, label) {
  state.busy = busy;
  const disable = busy || !state.workerReady;
  dom.btnScaffold.disabled = disable;
  dom.btnValidate.disabled = disable;
  dom.btnSolvePuzzles.disabled = disable;
  dom.btnQuickBalance.disabled = disable;
  dom.btnRunPuzzles.disabled = disable;
  dom.btnRunBalance.disabled = disable;
  if (busy) {
    setWorkerStatus('busy', label || 'Working...');
  } else if (state.workerReady) {
    setWorkerStatus('ready', 'WASM Ready');
  }
}

function initWorker() {
  worker = new Worker('./studio_worker.js', { type: 'module' });
  worker.addEventListener('message', (event) => {
    const msg = event.data || {};
    const entry = pendingRequests.get(msg.id);
    if (!entry) {
      return;
    }
    pendingRequests.delete(msg.id);
    if (msg.ok) {
      entry.resolve(msg.result);
    } else {
      entry.reject(new Error(msg.error || 'Studio worker error.'));
    }
  });
  worker.addEventListener('error', (event) => {
    const errText = event?.message || 'Studio Web Worker failed to start.';
    setWorkerStatus('error', 'WASM Error');
    showBanner(errText, 'error');
    for (const entry of pendingRequests.values()) {
      entry.reject(new Error(errText));
    }
    pendingRequests.clear();
  });
}

function callWorker(type, payload = {}) {
  if (!worker) {
    return Promise.reject(new Error('Studio worker is not initialized.'));
  }
  const id = nextRequestId;
  nextRequestId += 1;
  return new Promise((resolve, reject) => {
    pendingRequests.set(id, { resolve, reject });
    worker.postMessage({ id, type, payload });
  });
}

function clearElement(el) {
  while (el.firstChild) {
    el.removeChild(el.firstChild);
  }
}

function formatBytes(byteCount) {
  if (byteCount < 1024) {
    return `${byteCount} B`;
  }
  if (byteCount < 1024 * 1024) {
    return `${(byteCount / 1024).toFixed(1)} KiB`;
  }
  return `${(byteCount / (1024 * 1024)).toFixed(2)} MiB`;
}

function orderedFileList() {
  const keys = Array.from(state.jsonFiles.keys());
  const orderIndex = new Map();
  PREFERRED_TAB_ORDER.forEach((name, idx) => orderIndex.set(name, idx));
  keys.sort((a, b) => {
    const ai = orderIndex.has(a) ? orderIndex.get(a) : 1000;
    const bi = orderIndex.has(b) ? orderIndex.get(b) : 1000;
    if (ai !== bi) {
      return ai - bi;
    }
    return a < b ? -1 : a > b ? 1 : 0;
  });
  return keys;
}

function parsePackMetadataFromEditor() {
  const raw = state.jsonFiles.get('pack.json');
  if (!raw) {
    return;
  }
  try {
    const parsed = JSON.parse(raw);
    if (parsed && typeof parsed === 'object') {
      if (typeof parsed.id === 'string') {
        state.packId = parsed.id;
      }
      if (typeof parsed.display_name === 'string') {
        state.displayName = parsed.display_name;
      }
    }
  } catch {
    // Keep last known metadata while pack.json is mid-edit.
  }
}

function updatePackMetaUi() {
  parsePackMetadataFromEditor();
  const label = state.packId
    ? (state.displayName ? `${state.packId} — ${state.displayName}` : state.packId)
    : 'No pack loaded';
  dom.packBadge.textContent = label;
  dom.playtestPackId.textContent = state.packId || '-';
  dom.playtestDisplayName.textContent = state.displayName || '-';
  dom.playtestJsonCount.textContent = String(state.jsonFiles.size);
  dom.playtestAssetCount.textContent = String(state.binaryFiles.size);
  dom.assetInfo.textContent = `${state.binaryFiles.size} binary asset${state.binaryFiles.size === 1 ? '' : 's'}`;
  dom.dirtyFlag.hidden = !state.dirty;
  dom.btnExportZip.disabled = state.jsonFiles.size === 0;
  dom.btnPlaytestExport.disabled = state.jsonFiles.size === 0;
}

function renderFileTabs() {
  clearElement(dom.fileTabs);
  const files = orderedFileList();
  for (const relPath of files) {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'studio-file-tab';
    if (relPath === state.activeFile) {
      btn.classList.add('active');
    }
    btn.setAttribute('role', 'tab');
    btn.setAttribute('aria-selected', relPath === state.activeFile ? 'true' : 'false');

    const textSpan = document.createElement('span');
    textSpan.textContent = relPath;
    btn.appendChild(textSpan);

    const severity = state.diagnosticsByFile.get(relPath);
    if (severity === 'error' || severity === 'warning') {
      const dot = document.createElement('span');
      dot.className = `studio-tab-dot ${severity === 'error' ? 'error' : 'warn'}`;
      dot.setAttribute('aria-label', severity === 'error' ? 'has errors' : 'has warnings');
      btn.appendChild(dot);
    }

    btn.addEventListener('click', () => {
      selectFile(relPath);
    });
    dom.fileTabs.appendChild(btn);
  }
}

function updateJsonSyntaxIndicator() {
  const text = dom.editor.value;
  const byteLen = textEncoder.encode(text).byteLength;
  dom.byteInfo.textContent = formatBytes(byteLen);
  try {
    JSON.parse(text);
    dom.jsonState.className = 'studio-json-state ok';
    dom.jsonState.textContent = 'Valid JSON';
    dom.jsonState.title = '';
    return true;
  } catch (err) {
    dom.jsonState.className = 'studio-json-state error';
    dom.jsonState.textContent = 'Syntax Error';
    dom.jsonState.title = err?.message || String(err);
    return false;
  }
}

function updateCursorPos() {
  const pos = dom.editor.selectionStart || 0;
  const before = dom.editor.value.slice(0, pos);
  const lines = before.split('\n');
  const ln = lines.length;
  const col = lines[lines.length - 1].length + 1;
  dom.cursorPos.textContent = `Ln ${ln}, Col ${col}`;
}

function selectFile(relPath) {
  if (!state.jsonFiles.has(relPath)) {
    return;
  }
  state.activeFile = relPath;
  dom.activeFile.textContent = relPath;
  dom.editor.value = state.jsonFiles.get(relPath) ?? '';
  dom.btnDeleteFile.hidden = REQUIRED_CORE_FILES.has(relPath);
  renderFileTabs();
  updateJsonSyntaxIndicator();
  updateCursorPos();
}

function switchInspectorTab(name) {
  for (const [key, btn] of Object.entries(dom.panelTabs)) {
    const active = key === name;
    btn.classList.toggle('active', active);
    btn.setAttribute('aria-selected', active ? 'true' : 'false');
    dom.panels[key].hidden = !active;
  }
}

function buildFilesMapObject() {
  const obj = {};
  for (const [relPath, text] of state.jsonFiles.entries()) {
    obj[relPath] = text;
  }
  return obj;
}

function applyDiagnostics(diagnostics) {
  state.diagnosticsByFile.clear();
  clearElement(dom.diagList);

  const list = Array.isArray(diagnostics) ? diagnostics : [];
  let errorCount = 0;
  let warnCount = 0;

  for (const diag of list) {
    const sev = diag?.severity === 'warning' ? 'warning' : 'error';
    if (sev === 'error') {
      errorCount += 1;
    } else {
      warnCount += 1;
    }
    const fileKey = typeof diag?.file === 'string' ? diag.file : '';
    if (fileKey) {
      const prev = state.diagnosticsByFile.get(fileKey);
      if (sev === 'error' || !prev) {
        state.diagnosticsByFile.set(fileKey, sev);
      }
    }

    const card = document.createElement('div');
    card.className = `studio-item ${sev}`;
    card.setAttribute('role', 'listitem');
    const canJump = Boolean(fileKey && state.jsonFiles.has(fileKey));
    if (canJump) {
      card.classList.add('studio-item-clickable');
      card.tabIndex = 0;
      const jump = () => {
        selectFile(fileKey);
        dom.editor.focus();
      };
      card.addEventListener('click', jump);
      card.addEventListener('keydown', (e) => {
        if (e.key === 'Enter' || e.key === ' ') {
          e.preventDefault();
          jump();
        }
      });
    }

    const head = document.createElement('div');
    head.className = 'studio-item-head';
    const badge = document.createElement('span');
    badge.className = `studio-badge ${sev}`;
    badge.textContent = sev;
    head.appendChild(badge);

    const locParts = [];
    if (fileKey) locParts.push(fileKey);
    if (diag?.entity_id) locParts.push(`#${diag.entity_id}`);
    if (diag?.field) locParts.push(`.${diag.field}`);
    if (locParts.length > 0) {
      const loc = document.createElement('span');
      loc.className = 'studio-item-loc';
      loc.textContent = locParts.join(' ');
      head.appendChild(loc);
    }
    card.appendChild(head);

    const msg = document.createElement('p');
    msg.className = 'studio-item-msg';
    msg.textContent = diag?.message || 'Validation diagnostic.';
    card.appendChild(msg);

    if (diag?.suggestion) {
      const sug = document.createElement('p');
      sug.className = 'studio-item-suggest';
      sug.textContent = `Did you mean: "${diag.suggestion}"?`;
      card.appendChild(sug);
    }

    dom.diagList.appendChild(card);
  }

  renderFileTabs();
  return { errorCount, warnCount };
}

function renderValidationResult(result) {
  const stats = result?.stats || {};
  dom.statCards.textContent = String(stats.cards ?? 0);
  dom.statDecks.textContent = String(stats.decks ?? 0);
  dom.statClubs.textContent = String(stats.clubs ?? 0);
  dom.statPuzzles.textContent = String(stats.puzzles ?? 0);
  dom.statBoosters.textContent = String(stats.boosters ?? 0);

  if (result?.pack_id) state.packId = result.pack_id;
  if (result?.display_name) state.displayName = result.display_name;
  updatePackMetaUi();

  const { errorCount, warnCount } = applyDiagnostics(result?.diagnostics);
  dom.diagSummary.className = 'studio-summary';
  if (result?.ok && errorCount === 0 && warnCount === 0) {
    dom.diagSummary.classList.add('ok');
    dom.diagSummary.textContent = `PASS — 0 errors, 0 warnings (${stats.cards ?? 0} cards, ${stats.decks ?? 0} decks, ${stats.puzzles ?? 0} puzzles).`;
  } else if (result?.ok && errorCount === 0) {
    dom.diagSummary.classList.add('warn');
    dom.diagSummary.textContent = `VALID with ${warnCount} warning${warnCount === 1 ? '' : 's'} (0 errors).`;
  } else {
    dom.diagSummary.classList.add('error');
    dom.diagSummary.textContent = `FAIL — ${errorCount} error${errorCount === 1 ? '' : 's'}, ${warnCount} warning${warnCount === 1 ? '' : 's'}.`;
  }
}

function renderPuzzleResults(result) {
  clearElement(dom.puzzleList);
  const rows = Array.isArray(result?.results) ? result.results : [];
  const solvedCount = rows.filter((r) => r && r.solved).length;

  dom.puzzleSummary.className = 'studio-summary';
  if (!result?.ok) {
    dom.puzzleSummary.classList.add('error');
    dom.puzzleSummary.textContent = 'Pack failed to load. Fix validation errors first.';
    applyDiagnostics(result?.diagnostics);
    return;
  }

  if (rows.length === 0) {
    dom.puzzleSummary.classList.add('warn');
    dom.puzzleSummary.textContent = 'No puzzles found in puzzles.json.';
    return;
  }

  dom.puzzleSummary.classList.add(result.all_solved ? 'ok' : 'error');
  dom.puzzleSummary.textContent = `${solvedCount}/${rows.length} puzzles solved.`;

  for (const row of rows) {
    const card = document.createElement('div');
    card.className = `studio-item ${row.solved ? 'solved' : 'unsolved'}`;
    card.setAttribute('role', 'listitem');

    const head = document.createElement('div');
    head.className = 'studio-item-head';
    const badge = document.createElement('span');
    badge.className = `studio-badge ${row.solved ? 'ok' : 'error'}`;
    badge.textContent = row.solved ? 'SOLVED' : 'UNSOLVED';
    head.appendChild(badge);

    const title = document.createElement('span');
    title.className = 'studio-item-loc';
    title.textContent = `${row.id}${row.name ? ` — ${row.name}` : ''}`;
    head.appendChild(title);
    card.appendChild(head);

    const meta = document.createElement('div');
    meta.className = 'studio-item-meta';
    meta.textContent = `goal=${row.goal || 'lethal'} | par=${row.par ?? '?'} | actions=${row.actions_found ?? 0} | nodes=${row.nodes_explored ?? 0}`;
    card.appendChild(meta);

    if (Array.isArray(row.steps) && row.steps.length > 0) {
      const details = document.createElement('details');
      details.className = 'studio-steps';
      const summary = document.createElement('summary');
      summary.textContent = `Solution steps (${row.steps.length})`;
      details.appendChild(summary);
      const ol = document.createElement('ol');
      for (const step of row.steps) {
        const li = document.createElement('li');
        li.textContent = String(step);
        ol.appendChild(li);
      }
      details.appendChild(ol);
      card.appendChild(details);
    }

    dom.puzzleList.appendChild(card);
  }
}

function renderBalanceResults(result) {
  clearElement(dom.balanceList);
  const decks = Array.isArray(result?.decks) ? [...result.decks] : [];
  decks.sort((a, b) => (b.win_rate || 0) - (a.win_rate || 0));

  dom.balanceSummary.className = 'studio-summary';
  if (!result?.ok) {
    dom.balanceSummary.classList.add('error');
    dom.balanceSummary.textContent = 'Pack failed to load. Fix validation errors first.';
    applyDiagnostics(result?.diagnostics);
    return;
  }

  dom.balanceSummary.classList.add(result.games_played > 0 ? 'ok' : 'warn');
  dom.balanceSummary.textContent = `Simulated ${result.games_played ?? 0} deterministic game${result.games_played === 1 ? '' : 's'} across ${decks.length} deck${decks.length === 1 ? '' : 's'}.`;

  for (const deck of decks) {
    const pct = Math.round(Math.max(0, Math.min(1, Number(deck.win_rate) || 0)) * 100);
    const card = document.createElement('div');
    card.className = 'studio-item';
    card.setAttribute('role', 'listitem');

    const row = document.createElement('div');
    row.className = 'studio-balance-row';
    const name = document.createElement('span');
    name.className = 'studio-balance-name';
    name.textContent = `${deck.name || deck.id} (${deck.id})`;
    const wr = document.createElement('span');
    wr.className = 'studio-balance-wr';
    wr.textContent = `${pct}%`;
    row.appendChild(name);
    row.appendChild(wr);
    card.appendChild(row);

    const bar = document.createElement('progress');
    bar.className = 'studio-bar';
    bar.max = 100;
    bar.value = pct;
    bar.setAttribute('aria-label', `${deck.id} win rate ${pct}%`);
    card.appendChild(bar);

    const meta = document.createElement('div');
    meta.className = 'studio-item-meta';
    meta.textContent = `${deck.wins ?? 0}W / ${deck.losses ?? 0}L / ${deck.draws ?? 0}D`;
    card.appendChild(meta);

    dom.balanceList.appendChild(card);
  }
}

async function runValidate({ switchTab = false } = {}) {
  if (!state.workerReady || state.jsonFiles.size === 0) {
    return null;
  }
  if (switchTab) {
    switchInspectorTab('diagnostics');
  }
  setBusy(true, 'Validating...');
  try {
    const result = await callWorker('validate', { filesMap: buildFilesMapObject() });
    renderValidationResult(result);
    return result;
  } catch (err) {
    dom.diagSummary.className = 'studio-summary error';
    dom.diagSummary.textContent = `Validation error: ${err?.message || err}`;
    showBanner(err?.message || String(err), 'error');
    return null;
  } finally {
    setBusy(false);
  }
}

async function runSolvePuzzles() {
  if (!state.workerReady || state.jsonFiles.size === 0) {
    return;
  }
  switchInspectorTab('puzzles');
  const maxNodes = Number(dom.inputPuzzleNodes.value) || 10000;
  setBusy(true, 'Solving puzzles...');
  try {
    const result = await callWorker('solve_puzzles', {
      filesMap: buildFilesMapObject(),
      maxNodes,
    });
    renderPuzzleResults(result);
    announce(dom.puzzleSummary.textContent);
  } catch (err) {
    dom.puzzleSummary.className = 'studio-summary error';
    dom.puzzleSummary.textContent = `Solver error: ${err?.message || err}`;
    showBanner(err?.message || String(err), 'error');
  } finally {
    setBusy(false);
  }
}

async function runQuickBalance() {
  if (!state.workerReady || state.jsonFiles.size === 0) {
    return;
  }
  switchInspectorTab('balance');
  const gamesPerPair = Number(dom.inputBalanceGames.value) || 1;
  const maxDecks = Number(dom.inputBalanceDecks.value) || 4;
  setBusy(true, 'Simulating...');
  try {
    const result = await callWorker('quick_balance', {
      filesMap: buildFilesMapObject(),
      gamesPerPair,
      maxDecks,
    });
    renderBalanceResults(result);
    announce(dom.balanceSummary.textContent);
  } catch (err) {
    dom.balanceSummary.className = 'studio-summary error';
    dom.balanceSummary.textContent = `Balance error: ${err?.message || err}`;
    showBanner(err?.message || String(err), 'error');
  } finally {
    setBusy(false);
  }
}

async function runScaffold(packId, displayName) {
  setBusy(true, 'Scaffolding...');
  try {
    const res = await callWorker('scaffold', { packId, displayName });
    if (!res?.ok) {
      throw new Error(res?.error || 'Starter pack scaffold failed.');
    }
    state.jsonFiles.clear();
    state.binaryFiles.clear();
    for (const [relPath, content] of Object.entries(res.files || {})) {
      state.jsonFiles.set(relPath, String(content));
    }
    state.packId = packId;
    state.displayName = displayName;
    state.dirty = false;
    selectFile(state.jsonFiles.has('pack.json') ? 'pack.json' : orderedFileList()[0]);
    updatePackMetaUi();
    clearElement(dom.puzzleList);
    clearElement(dom.balanceList);
    dom.puzzleSummary.className = 'studio-summary';
    dom.puzzleSummary.textContent = 'Run the bounded C++ solver to verify every puzzle in puzzles.json.';
    dom.balanceSummary.className = 'studio-summary';
    dom.balanceSummary.textContent = 'Simulate deterministic AI-vs-AI round-robin matches between legal decks.';
    return true;
  } finally {
    setBusy(false);
  }
}

async function importZipFile(file) {
  if (!file) {
    return;
  }
  if (state.autoValidateTimer) {
    window.clearTimeout(state.autoValidateTimer);
    state.autoValidateTimer = null;
  }
  if (state.busy) {
    if (!state.bootDone) {
      state.pendingImportFile = file;
      showBanner(`Queued '${file.name}' to import once Studio finishes loading...`, 'warn');
    } else {
      showBanner('Wait for the current Studio operation to finish before importing a ZIP.', 'warn');
    }
    return;
  }
  state.userImported = true;
  setBusy(true, 'Importing ZIP...');
  let importedOk = false;
  try {
    hideBanner();
    const unpacked = await unpackPackZip(file);
    state.jsonFiles.clear();
    state.binaryFiles.clear();
    state.diagnosticsByFile.clear();
    state.packId = '';
    state.displayName = '';
    for (const [relPath, content] of Object.entries(unpacked.jsonFiles)) {
      state.jsonFiles.set(relPath, content);
    }
    for (const asset of unpacked.binaryFiles) {
      state.binaryFiles.set(asset.path, asset.bytes);
    }
    const packRaw = state.jsonFiles.get('pack.json');
    if (typeof packRaw === 'string') {
      try {
        const parsedPack = JSON.parse(packRaw);
        if (parsedPack && typeof parsedPack === 'object') {
          if (typeof parsedPack.id === 'string') {
            state.packId = parsedPack.id;
          }
          if (typeof parsedPack.display_name === 'string') {
            state.displayName = parsedPack.display_name;
          }
        }
      } catch (_parseErr) {
        // Validation below reports invalid pack.json syntax clearly.
      }
    }
    state.dirty = false;
    clearElement(dom.diagList);
    clearElement(dom.puzzleList);
    clearElement(dom.balanceList);
    dom.diagSummary.className = 'studio-summary';
    dom.diagSummary.textContent = 'Validating imported pack...';
    dom.puzzleSummary.className = 'studio-summary';
    dom.puzzleSummary.textContent = 'Run the bounded C++ solver to verify every puzzle in puzzles.json.';
    dom.balanceSummary.className = 'studio-summary';
    dom.balanceSummary.textContent = 'Simulate deterministic AI-vs-AI round-robin matches between legal decks.';
    selectFile('pack.json');
    updatePackMetaUi();
    const msg = `Imported '${file.name}' (${state.jsonFiles.size} JSON, ${state.binaryFiles.size} binary asset${state.binaryFiles.size === 1 ? '' : 's'}).`;
    showBanner(msg, 'ok');
    importedOk = true;
  } catch (err) {
    showBanner(`ZIP import failed: ${err?.message || err}`, 'error');
  } finally {
    setBusy(false);
  }
  if (importedOk && state.workerReady) {
    await runValidate({ switchTab: true });
  }
}

function exportZip() {
  if (state.jsonFiles.size === 0) {
    return;
  }
  try {
    const entries = [];
    for (const [relPath, text] of state.jsonFiles.entries()) {
      entries.push({ path: relPath, data: text });
    }
    for (const [relPath, bytes] of state.binaryFiles.entries()) {
      entries.push({ path: relPath, data: bytes });
    }
    const zipBytes = buildDeterministicZip(entries);
    const slug = isValidSlug(state.packId) ? state.packId : 'manaclub_pack';
    const fileName = `${slug}.zip`;
    const blob = new Blob([zipBytes], { type: 'application/zip' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = fileName;
    document.body.appendChild(a);
    a.click();
    a.remove();
    window.setTimeout(() => URL.revokeObjectURL(url), 1000);
    state.dirty = false;
    updatePackMetaUi();
    showBanner(`Exported ${fileName} (${formatBytes(zipBytes.byteLength)}, deterministic STORE .zip).`, 'ok');
  } catch (err) {
    showBanner(`Export failed: ${err?.message || err}`, 'error');
  }
}

function scheduleAutoValidate() {
  if (state.autoValidateTimer) {
    window.clearTimeout(state.autoValidateTimer);
    state.autoValidateTimer = null;
  }
  if (!dom.chkAutoValidate.checked || !state.workerReady || state.busy) {
    return;
  }
  state.autoValidateTimer = window.setTimeout(() => {
    state.autoValidateTimer = null;
    if (updateJsonSyntaxIndicator() && !state.busy) {
      runValidate({ switchTab: false });
    }
  }, AUTO_VALIDATE_DELAY_MS);
}

function openScaffoldModal() {
  dom.scaffoldError.hidden = true;
  dom.scaffoldPackId.value = isValidSlug(state.packId) ? state.packId : 'demo_starter';
  dom.scaffoldDisplayName.value = state.displayName || 'My Starter Pack';
  dom.modalScaffold.hidden = false;
  dom.scaffoldPackId.focus();
}

function closeScaffoldModal() {
  dom.modalScaffold.hidden = true;
}

function openAddFileModal() {
  dom.addFileError.hidden = true;
  dom.addFileLocale.value = '';
  dom.addFileLocaleWrap.hidden = dom.addFileSelect.value !== '__locale__';
  dom.modalAddFile.hidden = false;
  dom.addFileSelect.focus();
}

function closeAddFileModal() {
  dom.modalAddFile.hidden = true;
}

function wireEvents() {
  dom.btnBannerDismiss.addEventListener('click', hideBanner);
  dom.btnScaffold.addEventListener('click', openScaffoldModal);
  dom.btnScaffoldCancel.addEventListener('click', closeScaffoldModal);
  dom.btnAddFile.addEventListener('click', openAddFileModal);
  dom.btnAddFileCancel.addEventListener('click', closeAddFileModal);

  dom.btnImportZip.addEventListener('click', () => {
    dom.zipInput.value = '';
    dom.zipInput.click();
  });
  dom.zipInput.addEventListener('change', () => {
    const file = dom.zipInput.files && dom.zipInput.files[0];
    if (file) {
      importZipFile(file);
    }
  });

  dom.btnValidate.addEventListener('click', () => runValidate({ switchTab: true }));
  dom.btnSolvePuzzles.addEventListener('click', runSolvePuzzles);
  dom.btnRunPuzzles.addEventListener('click', runSolvePuzzles);
  dom.btnQuickBalance.addEventListener('click', runQuickBalance);
  dom.btnRunBalance.addEventListener('click', runQuickBalance);
  dom.btnExportZip.addEventListener('click', exportZip);
  dom.btnPlaytestExport.addEventListener('click', exportZip);

  for (const [key, btn] of Object.entries(dom.panelTabs)) {
    btn.addEventListener('click', () => switchInspectorTab(key));
  }

  dom.editor.addEventListener('input', () => {
    if (!state.activeFile) {
      return;
    }
    state.jsonFiles.set(state.activeFile, dom.editor.value);
    state.dirty = true;
    updateJsonSyntaxIndicator();
    updateCursorPos();
    updatePackMetaUi();
    scheduleAutoValidate();
  });
  dom.editor.addEventListener('click', updateCursorPos);
  dom.editor.addEventListener('keyup', updateCursorPos);
  dom.editor.addEventListener('keydown', (e) => {
    if ((e.ctrlKey || e.metaKey) && e.key === 'Enter') {
      e.preventDefault();
      runValidate({ switchTab: true });
    }
  });

  dom.btnFormatJson.addEventListener('click', () => {
    try {
      const parsed = JSON.parse(dom.editor.value);
      const formatted = JSON.stringify(parsed, null, 2) + '\n';
      dom.editor.value = formatted;
      state.jsonFiles.set(state.activeFile, formatted);
      state.dirty = true;
      updateJsonSyntaxIndicator();
      updateCursorPos();
      updatePackMetaUi();
    } catch (err) {
      showBanner(`Cannot format invalid JSON: ${err?.message || err}`, 'warn');
    }
  });

  dom.btnDeleteFile.addEventListener('click', () => {
    const file = state.activeFile;
    if (!file || REQUIRED_CORE_FILES.has(file)) {
      return;
    }
    state.jsonFiles.delete(file);
    state.diagnosticsByFile.delete(file);
    state.dirty = true;
    selectFile('pack.json');
    updatePackMetaUi();
    scheduleAutoValidate();
  });

  dom.formScaffold.addEventListener('submit', async (e) => {
    e.preventDefault();
    const packId = dom.scaffoldPackId.value.trim();
    const displayName = dom.scaffoldDisplayName.value.trim();
    if (!isValidSlug(packId)) {
      dom.scaffoldError.textContent = 'pack_id must match [a-z0-9_-]{1,64}.';
      dom.scaffoldError.hidden = false;
      return;
    }
    try {
      await runScaffold(packId, displayName);
      closeScaffoldModal();
      showBanner(`Scaffolded starter pack '${packId}'.`, 'ok');
      await runValidate({ switchTab: true });
    } catch (err) {
      dom.scaffoldError.textContent = err?.message || String(err);
      dom.scaffoldError.hidden = false;
    }
  });

  dom.addFileSelect.addEventListener('change', () => {
    const isLocale = dom.addFileSelect.value === '__locale__';
    dom.addFileLocaleWrap.hidden = !isLocale;
    dom.addFileError.hidden = true;
  });

  dom.formAddFile.addEventListener('submit', (e) => {
    e.preventDefault();
    let relPath = dom.addFileSelect.value;
    if (relPath === '__locale__') {
      const slug = dom.addFileLocale.value.trim().toLowerCase();
      relPath = `locales/${slug}.json`;
    }
    if (!isAllowedStudioJsonPath(relPath)) {
      dom.addFileError.textContent = 'Enter a valid lowercase slug (e.g. es, ja, fr).';
      dom.addFileError.hidden = false;
      return;
    }
    if (state.jsonFiles.has(relPath)) {
      dom.addFileError.textContent = `'${relPath}' already exists in this pack.`;
      dom.addFileError.hidden = false;
      return;
    }
    const template = OPTIONAL_FILE_TEMPLATES[relPath] || '{\n}\n';
    state.jsonFiles.set(relPath, template);
    state.dirty = true;
    closeAddFileModal();
    selectFile(relPath);
    updatePackMetaUi();
    dom.editor.focus();
  });

  document.addEventListener('keydown', (e) => {
    if (e.key === 'Escape') {
      if (!dom.modalScaffold.hidden) closeScaffoldModal();
      if (!dom.modalAddFile.hidden) closeAddFileModal();
    }
  });

  // Full-window .zip drag-and-drop import.
  window.addEventListener('dragenter', (e) => {
    if (e.dataTransfer && Array.from(e.dataTransfer.types).includes('Files')) {
      e.preventDefault();
      state.dragDepth += 1;
      dom.dropOverlay.hidden = false;
    }
  });
  window.addEventListener('dragover', (e) => {
    if (e.dataTransfer && Array.from(e.dataTransfer.types).includes('Files')) {
      e.preventDefault();
      e.dataTransfer.dropEffect = 'copy';
    }
  });
  window.addEventListener('dragleave', (e) => {
    if (state.dragDepth > 0) {
      e.preventDefault();
      state.dragDepth -= 1;
      if (state.dragDepth === 0) {
        dom.dropOverlay.hidden = true;
      }
    }
  });
  window.addEventListener('drop', (e) => {
    if (e.dataTransfer && e.dataTransfer.files && e.dataTransfer.files.length > 0) {
      e.preventDefault();
      state.dragDepth = 0;
      dom.dropOverlay.hidden = true;
      const file = e.dataTransfer.files[0];
      importZipFile(file);
    }
  });
}

async function boot() {
  state.bootDone = false;
  state.pendingImportFile = null;
  state.userImported = false;
  wireEvents();
  setBusy(true, 'Loading WASM...');
  initWorker();

  try {
    await callWorker('init');
    state.workerReady = true;
    setWorkerStatus('ready', 'WASM Ready');
    setBusy(false);

    if (state.pendingImportFile) {
      const queued = state.pendingImportFile;
      state.pendingImportFile = null;
      state.bootDone = true;
      await importZipFile(queued);
      return;
    }

    // Load a valid starter pack immediately so the editor and live validator are usable on first frame.
    const ok = await runScaffold('demo_starter', 'My Starter Pack');
    state.bootDone = true;
    if (state.pendingImportFile) {
      const queued = state.pendingImportFile;
      state.pendingImportFile = null;
      await importZipFile(queued);
      return;
    }
    if (ok && !state.userImported) {
      await runValidate({ switchTab: true });
    }
  } catch (err) {
    state.bootDone = true;
    state.workerReady = false;
    setWorkerStatus('error', 'WASM Error');
    setBusy(false);
    showBanner(`Failed to initialize Studio WASM core: ${err?.message || err}`, 'error');
    dom.diagSummary.className = 'studio-summary error';
    dom.diagSummary.textContent = `WASM core unavailable: ${err?.message || err}`;
  }
}

// Keep reference exported for debugging/diagnostics if inspected in DevTools.
void ALLOWED_STUDIO_ROOT_JSON_FILES;
boot();
