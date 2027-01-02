#!/usr/bin/env node
/**
 * Zero-dependency Node 22+ CDP Web E2E smoke test for ManaClub.
 *
 * Uses only Node built-ins (node:http, node:fs, node:path, node:os, node:zlib,
 * node:child_process, native global WebSocket) to serve a built web-dist bundle,
 * launch headless Chromium/Edge with SwiftShader WebGL2, and verify runtime,
 * PWA, rendering, and basic input survival at mobile portrait 390x844.
 *
 * Pass --full-e2e to additionally verify strict CSP compliance, the portrait
 * boot splash lifecycle, campaign flow into DuelState, IndexedDB save/resume
 * persistence across Page.reload, offline PWA reload via sw.js, mobile
 * touch-drag gestures, window.ManaClubBridge clipboard/modal Copy/Paste buttons
 * and keyboard isolation, and the 844x390 landscape #mc-rotate-overlay guard.
 *
 * Usage:
 *   node tools/web_e2e_smoke.mjs [--dir <path>] [--timeout <ms>] [--screenshot <png_path>] [--full-e2e]
 */

import { spawn, spawnSync } from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import zlib from 'node:zlib';

const DEFAULT_DIR = 'out/build/wasm-release/web-dist/manaclub';
const DEFAULT_GOLDEN_DIR = 'tests/golden';
const DEFAULT_TIMEOUT_MS = 30000;
const DEFAULT_FULL_TIMEOUT_MS = 60000;
const VIEWPORT = {
  width: 390,
  height: 844,
  deviceScaleFactor: 2,
  mobile: true,
};
const GOLDEN_VIEWPORT = {
  width: 288,
  height: 512,
  deviceScaleFactor: 1,
  mobile: true,
};

// Logical portrait canvas constants matching game/ui_theme.h.
const LOGICAL_WIDTH = 288;
const LOGICAL_HEIGHT = 512;
const MAX_LOGICAL_HEIGHT = 640;

// Logical button / hit rectangles matching game/states/*.cpp.
const TITLE_RESUME_BTN = { x: 24, y: 246, w: 170, h: 38 };
const TITLE_RESUME_DISCARD_BTN = { x: 198, y: 246, w: 66, h: 38 };
const TITLE_CONTINUE_BTN = { x: 24, y: 290, w: 240, h: 34 };
const TITLE_NEW_GAME_BTN = { x: 24, y: 329, w: 240, h: 34 };
const TITLE_SETTINGS_BTN = { x: 24, y: 407, w: 240, h: 34 };
const STARTER_START_BTN_WITH_BACK = { x: 16, y: 412, w: 256, h: 42 };
// settings_state.cpp footer_rects() guarantees x=[20..172], y=[446..490] hits BACK whether scrollable or not.
const SETTINGS_BACK_BTN = { x: 20, y: 446, w: 152, h: 44 };
const OVERWORLD_HUD_NEXT_BTN = { x: 256, y: 0, w: 32, h: 32 };
// In club rooms, boss occupies (4,2) and member_slots[0] is (2,3) at 32px tiles.
const OVERWORLD_FIRST_MEMBER_TILE = { x: 64, y: 96, w: 32, h: 32 };
const OVERWORLD_DLG_BAND = { x: 8, y: 340, w: 272, h: 160 };
const OVERWORLD_DLG_DUEL_BTN = { x: 16, y: 454, w: 124, h: 42 };
const DUEL_MULL_KEEP_BTN = { x: 30, y: 388, w: 108, h: 38 };

const REQUIRED_SW_CACHE_PATHS = [
  '/',
  '/index.html',
  '/shell.css',
  '/shell.js',
  '/shell_app.js',
  '/shell_dom.js',
  '/shell_idbfs.js',
  '/shell_audio.js',
  '/shell_overlays.js',
  '/shell_bridge.js',
  '/shell_zip.js',
  '/shell_sw.js',
  '/ManaClub.js',
  '/ManaClub.wasm',
  '/ManaClub.data',
  '/manifest.webmanifest',
  '/icon-192.png',
  '/icon-512.png',
  '/apple-touch-icon.png',
];

const LANDSCAPE_VIEWPORT = {
  width: 844,
  height: 390,
  deviceScaleFactor: 2,
  mobile: true,
  screenOrientation: { angle: 90, type: 'landscapePrimary' },
};

const PORTRAIT_ORIENTATION = { angle: 0, type: 'portraitPrimary' };

const CSP_TEXT_PATTERN = /content security policy|securitypolicyviolation|refused to (?:execute|apply|load|connect|frame|eval|run|display|create)/i;
const APPLIED_HEADERS_ALLOWLIST = new Set([
  'content-security-policy',
  'x-content-type-options',
  'referrer-policy',
  'permissions-policy',
]);

const MIME_TYPES = new Map([
  ['.html', 'text/html; charset=utf-8'],
  ['.js', 'text/javascript; charset=utf-8'],
  ['.mjs', 'text/javascript; charset=utf-8'],
  ['.wasm', 'application/wasm'],
  ['.data', 'application/octet-stream'],
  ['.json', 'application/json; charset=utf-8'],
  ['.webmanifest', 'application/manifest+json; charset=utf-8'],
  ['.png', 'image/png'],
  ['.css', 'text/css; charset=utf-8'],
  ['.ico', 'image/x-icon'],
  ['.ogg', 'audio/ogg'],
  ['.txt', 'text/plain; charset=utf-8'],
]);

const ESSENTIAL_ASSET_PATTERN = /\.(?:html|js|mjs|wasm|data|webmanifest)(?:[?#]|$)/i;

function parseArgs(argv) {
  let dir = DEFAULT_DIR;
  let timeoutMs = null;
  let screenshotPath = null;
  let fullE2e = false;
  let studioOnly = false;
  let golden = false;
  let goldenDir = DEFAULT_GOLDEN_DIR;

  for (let i = 0; i < argv.length; i += 1) {
    const arg = argv[i];
    if (arg === '--help' || arg === '-h') {
      console.log(
        [
          'Usage: node tools/web_e2e_smoke.mjs [options]',
          '',
          'Options:',
          `  --dir <path>            Web dist directory (default: ${DEFAULT_DIR})`,
          `  --timeout <ms>          Overall wait timeout in ms (default: ${DEFAULT_TIMEOUT_MS}, or ${DEFAULT_FULL_TIMEOUT_MS} with --full-e2e)`,
          '  --screenshot <png_path> Optional path to save the captured PNG screenshot',
          '  --full-e2e              Run deep campaign, IDBFS reload, offline PWA, touch-drag, modal, and /studio/ checks',
          '  --studio-only           Run only the /studio/ Browser Pack Studio strict-CSP & WASM validation check',
          '  --golden                Compare WebGL2 288x512 TitleState, SettingsState, and StarterPickerState against desktop golden PNGs',
          `  --golden-dir <path>     Golden reference directory (default: ${DEFAULT_GOLDEN_DIR})`,
          '  -h, --help              Show this help text',
        ].join('\n')
      );
      process.exit(0);
    } else if (arg === '--dir') {
      const value = argv[i + 1];
      if (!value) {
        throw new Error('Missing value for --dir');
      }
      dir = value;
      i += 1;
    } else if (arg === '--timeout') {
      const value = argv[i + 1];
      if (!value) {
        throw new Error('Missing value for --timeout');
      }
      const parsed = Number(value);
      if (!Number.isFinite(parsed) || parsed <= 0) {
        throw new Error(`Invalid --timeout value "${value}": expected a positive number of milliseconds`);
      }
      timeoutMs = Math.floor(parsed);
      i += 1;
    } else if (arg === '--screenshot') {
      const value = argv[i + 1];
      if (!value) {
        throw new Error('Missing value for --screenshot');
      }
      screenshotPath = value;
      i += 1;
    } else if (arg === '--full-e2e') {
      fullE2e = true;
    } else if (arg === '--studio-only') {
      studioOnly = true;
    } else if (arg === '--golden') {
      golden = true;
    } else if (arg === '--golden-dir') {
      const value = argv[i + 1];
      if (!value) {
        throw new Error('Missing value for --golden-dir');
      }
      goldenDir = value;
      i += 1;
    } else {
      throw new Error(`Unknown argument "${arg}". Run with --help for usage.`);
    }
  }

  return {
    dir: path.resolve(dir),
    timeoutMs: timeoutMs ?? (fullE2e ? DEFAULT_FULL_TIMEOUT_MS : DEFAULT_TIMEOUT_MS),
    screenshotPath: screenshotPath ? path.resolve(screenshotPath) : null,
    fullE2e,
    studioOnly,
    golden,
    goldenDir: path.resolve(goldenDir),
  };
}

function isExecutableFile(filePath) {
  try {
    const stat = fs.statSync(filePath);
    if (!stat.isFile()) {
      return false;
    }
    if (process.platform !== 'win32') {
      fs.accessSync(filePath, fs.constants.X_OK);
    }
    return true;
  } catch {
    return false;
  }
}

function locateBrowser() {
  const envOverride = process.env.CHROME_PATH;
  if (envOverride && envOverride.trim()) {
    const resolved = path.resolve(envOverride.trim());
    if (isExecutableFile(resolved)) {
      return resolved;
    }
    throw new Error(
      `CHROME_PATH is set to "${envOverride}", but no executable file was found there.`
    );
  }

  const candidates = [];
  if (process.platform === 'win32') {
    const roots = [
      process.env.PROGRAMFILES,
      process.env['PROGRAMFILES(X86)'],
      process.env.LOCALAPPDATA,
      'C:\\Program Files',
      'C:\\Program Files (x86)',
    ].filter(Boolean);
    const seenRoots = new Set();
    for (const root of roots) {
      if (seenRoots.has(root)) {
        continue;
      }
      seenRoots.add(root);
      candidates.push(
        path.join(root, 'Google', 'Chrome', 'Application', 'chrome.exe'),
        path.join(root, 'Microsoft', 'Edge', 'Application', 'msedge.exe'),
        path.join(root, 'Chromium', 'Application', 'chrome.exe')
      );
    }
  } else if (process.platform === 'darwin') {
    candidates.push(
      '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
      '/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge',
      '/Applications/Chromium.app/Contents/MacOS/Chromium',
      path.join(os.homedir(), 'Applications', 'Google Chrome.app', 'Contents/MacOS/Google Chrome'),
      path.join(os.homedir(), 'Applications', 'Microsoft Edge.app', 'Contents/MacOS/Microsoft Edge')
    );
  } else {
    candidates.push(
      '/usr/bin/google-chrome',
      '/usr/bin/google-chrome-stable',
      '/usr/bin/chromium',
      '/usr/bin/chromium-browser',
      '/usr/bin/microsoft-edge',
      '/usr/bin/microsoft-edge-stable',
      '/snap/bin/chromium'
    );
  }

  for (const candidate of candidates) {
    if (isExecutableFile(candidate)) {
      return candidate;
    }
  }

  const pathDirs = (process.env.PATH || '').split(path.delimiter).filter(Boolean);
  const binNames = process.platform === 'win32'
    ? ['chrome.exe', 'msedge.exe']
    : ['google-chrome', 'google-chrome-stable', 'chromium', 'chromium-browser', 'microsoft-edge'];
  for (const dir of pathDirs) {
    for (const name of binNames) {
      const fullPath = path.join(dir, name);
      if (isExecutableFile(fullPath)) {
        return fullPath;
      }
    }
  }

  throw new Error(
    [
      'No Chrome, Edge, or Chromium executable was found.',
      'Install Google Chrome or Microsoft Edge, or set the CHROME_PATH environment variable',
      'to the full path of a Chromium-based browser executable.',
    ].join(' ')
  );
}

function loadHeadersRules(rootDir) {
  const headersPath = path.join(rootDir, '_headers');
  const rules = new Map();
  let hasHeadersCsp = false;
  if (!fs.existsSync(headersPath)) {
    return { rules, hasHeadersCsp };
  }
  const lines = fs.readFileSync(headersPath, 'utf8').split(/\r?\n/);
  let currentPath = null;
  for (const rawLine of lines) {
    const trimmed = rawLine.trim();
    if (!trimmed || trimmed.startsWith('#')) {
      continue;
    }
    if (!/^\s/.test(rawLine)) {
      currentPath = trimmed;
      if (!rules.has(currentPath)) {
        rules.set(currentPath, {});
      }
      continue;
    }
    if (!currentPath) {
      continue;
    }
    const colonIdx = trimmed.indexOf(':');
    if (colonIdx <= 0) {
      continue;
    }
    const name = trimmed.slice(0, colonIdx).trim();
    const value = trimmed.slice(colonIdx + 1).trim();
    const lowerName = name.toLowerCase();
    if (APPLIED_HEADERS_ALLOWLIST.has(lowerName) && value) {
      rules.get(currentPath)[name] = value;
      if (lowerName === 'content-security-policy' &&
          (currentPath === '/' || currentPath === '/index.html')) {
        hasHeadersCsp = true;
      }
    }
  }
  return { rules, hasHeadersCsp };
}

function getHeadersForPath(headerRules, rawPath, resolvedPath) {
  const merged = {};
  for (const candidate of [rawPath, resolvedPath]) {
    const entry = headerRules.get(candidate);
    if (entry) {
      Object.assign(merged, entry);
    }
  }
  return merged;
}

function startStaticServer(rootDir) {
  const normalizedRoot = path.resolve(rootDir);
  const rootPrefix = normalizedRoot.endsWith(path.sep)
    ? normalizedRoot
    : normalizedRoot + path.sep;
  const { rules: headerRules, hasHeadersCsp } = loadHeadersRules(normalizedRoot);
  let offlineMode = false;
  const offlineBlockedRequests = [];
  const offlineSwUpdateChecks = [];

  const server = http.createServer((req, res) => {
    if (offlineMode) {
      const reqUrl = req.url || '(unknown)';
      const method = req.method || 'GET';
      let isSwUpdateCheck = false;
      try {
        const parsed = new URL(reqUrl, 'http://127.0.0.1');
        isSwUpdateCheck = method === 'GET' && parsed.pathname === '/sw.js';
      } catch {
        isSwUpdateCheck = false;
      }
      if (isSwUpdateCheck) {
        // Browser/shell SW update checks bypass sw.js's fetch handler and page-scoped offline emulation;
        // still destroy the socket so no network response can succeed while offline.
        offlineSwUpdateChecks.push(`${method} ${reqUrl}`);
      } else {
        offlineBlockedRequests.push(`${method} ${reqUrl}`);
      }
      req.socket?.destroy();
      return;
    }

    if (!req.url || (req.method !== 'GET' && req.method !== 'HEAD')) {
      res.writeHead(405, { 'Content-Type': 'text/plain; charset=utf-8' });
      res.end('Method Not Allowed');
      return;
    }

    let requestPath;
    try {
      const parsed = new URL(req.url, 'http://127.0.0.1');
      requestPath = decodeURIComponent(parsed.pathname);
    } catch {
      res.writeHead(400, { 'Content-Type': 'text/plain; charset=utf-8' });
      res.end('Bad Request');
      return;
    }

    const rawRequestPath = requestPath === '' ? '/' : requestPath;
    if (requestPath === '/' || requestPath === '') {
      requestPath = '/index.html';
    }

    const relative = requestPath.replace(/^[/\\]+/, '');
    const resolved = path.resolve(normalizedRoot, relative);
    if (resolved !== normalizedRoot && !resolved.startsWith(rootPrefix)) {
      res.writeHead(403, { 'Content-Type': 'text/plain; charset=utf-8' });
      res.end('Forbidden');
      return;
    }

    let filePath = resolved;
    let stat;
    try {
      stat = fs.statSync(filePath);
      if (stat.isDirectory()) {
        filePath = path.join(filePath, 'index.html');
        stat = fs.statSync(filePath);
      }
    } catch {
      res.writeHead(404, { 'Content-Type': 'text/plain; charset=utf-8' });
      res.end('Not Found');
      return;
    }

    if (!stat.isFile()) {
      res.writeHead(404, { 'Content-Type': 'text/plain; charset=utf-8' });
      res.end('Not Found');
      return;
    }

    const ext = path.extname(filePath).toLowerCase();
    const contentType = MIME_TYPES.get(ext) || 'application/octet-stream';
    const extraHeaders = getHeadersForPath(headerRules, rawRequestPath, requestPath);
    res.writeHead(200, {
      'Content-Type': contentType,
      'Content-Length': stat.size,
      'Cache-Control': 'no-cache',
      ...extraHeaders,
    });

    if (req.method === 'HEAD') {
      res.end();
      return;
    }

    const stream = fs.createReadStream(filePath);
    stream.on('error', () => {
      if (!res.headersSent) {
        res.writeHead(500, { 'Content-Type': 'text/plain; charset=utf-8' });
      }
      res.end('Internal Server Error');
    });
    stream.pipe(res);
  });

  return new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', () => {
      server.removeListener('error', reject);
      const addr = server.address();
      if (!addr || typeof addr === 'string') {
        reject(new Error('Failed to obtain local HTTP server address'));
        return;
      }
      resolve({
        server,
        port: addr.port,
        baseUrl: `http://127.0.0.1:${addr.port}`,
        hasHeadersCsp,
        setOfflineMode: (active) => {
          offlineMode = Boolean(active);
          if (offlineMode) {
            offlineBlockedRequests.length = 0;
            offlineSwUpdateChecks.length = 0;
          }
        },
        getOfflineBlockedRequests: () => [...offlineBlockedRequests],
        getOfflineSwUpdateChecks: () => [...offlineSwUpdateChecks],
      });
    });
  });
}

function closeHttpServer(server) {
  if (!server) {
    return Promise.resolve();
  }
  return new Promise((resolve) => {
    let settled = false;
    const finish = () => {
      if (!settled) {
        settled = true;
        clearTimeout(timer);
        resolve();
      }
    };
    const timer = setTimeout(finish, 2000);
    try {
      server.closeAllConnections?.();
      server.close(finish);
    } catch {
      finish();
    }
  });
}

function delay(ms) {
  return new Promise((resolve) => setTimeout(resolve, ms));
}

function waitForDevToolsEndpoint(child, userDataDir, timeoutMs) {
  const activePortFile = path.join(userDataDir, 'DevToolsActivePort');
  let stderrText = '';
  let finished = false;

  return new Promise((resolve, reject) => {
    let pollTimer = null;
    let deadlineTimer = null;

    const cleanup = () => {
      if (pollTimer) {
        clearInterval(pollTimer);
        pollTimer = null;
      }
      if (deadlineTimer) {
        clearTimeout(deadlineTimer);
        deadlineTimer = null;
      }
      child.stderr?.removeListener('data', onStderr);
      child.removeListener('exit', onExit);
      child.removeListener('error', onError);
    };

    const succeed = (wsUrl) => {
      if (finished) {
        return;
      }
      finished = true;
      cleanup();
      resolve(wsUrl);
    };

    const fail = (err) => {
      if (finished) {
        return;
      }
      finished = true;
      cleanup();
      reject(err);
    };

    const tryParseActivePort = () => {
      try {
        if (!fs.existsSync(activePortFile)) {
          return;
        }
        const lines = fs.readFileSync(activePortFile, 'utf8')
          .split(/\r?\n/)
          .map((line) => line.trim())
          .filter(Boolean);
        if (lines.length >= 2) {
          const port = Number(lines[0]);
          const wsPath = lines[1];
          if (Number.isInteger(port) && port > 0 && wsPath.startsWith('/')) {
            succeed(`ws://127.0.0.1:${port}${wsPath}`);
          }
        }
      } catch {
        // File may still be mid-write; retry on next poll.
      }
    };

    const onStderr = (chunk) => {
      const text = chunk.toString('utf8');
      stderrText += text;
      const match = stderrText.match(/DevTools listening on (ws:\/\/[^\s]+)/);
      if (match) {
        succeed(match[1]);
      }
    };

    const onExit = (code, signal) => {
      const detail = stderrText.trim();
      fail(
        new Error(
          `Browser exited before DevTools endpoint became ready (code=${code}, signal=${signal}).` +
          (detail ? `\nBrowser stderr:\n${detail}` : '')
        )
      );
    };

    const onError = (err) => {
      fail(new Error(`Failed to launch browser process: ${err.message}`));
    };

    child.stderr?.on('data', onStderr);
    child.once('exit', onExit);
    child.once('error', onError);

    pollTimer = setInterval(tryParseActivePort, 100);
    deadlineTimer = setTimeout(() => {
      const detail = stderrText.trim();
      fail(
        new Error(
          `Timed out after ${timeoutMs}ms waiting for browser DevTools endpoint.` +
          (detail ? `\nBrowser stderr:\n${detail}` : '')
        )
      );
    }, timeoutMs);

    tryParseActivePort();
  });
}

function httpGetJson(url, timeoutMs) {
  return new Promise((resolve, reject) => {
    const req = http.get(
      url,
      {
        agent: false,
        timeout: timeoutMs,
        headers: { Connection: 'close' },
      },
      (res) => {
        const chunks = [];
        res.on('data', (chunk) => chunks.push(chunk));
        res.on('end', () => {
          const body = Buffer.concat(chunks).toString('utf8');
          if ((res.statusCode || 0) < 200 || (res.statusCode || 0) >= 300) {
            reject(new Error(`HTTP ${res.statusCode} from ${url}: ${body}`));
            return;
          }
          try {
            resolve(JSON.parse(body));
          } catch (err) {
            reject(new Error(`Invalid JSON from ${url}: ${err.message}`));
          }
        });
      });
    req.on('timeout', () => {
      req.destroy(new Error(`Timed out fetching ${url}`));
    });
    req.on('error', reject);
  });
}

async function resolvePageWebSocketUrl(browserWsUrl, timeoutMs) {
  const parsed = new URL(browserWsUrl);
  const listUrl = `http://${parsed.host}/json/list`;
  const deadline = Date.now() + timeoutMs;
  let lastError = null;

  while (Date.now() < deadline) {
    try {
      const targets = await httpGetJson(listUrl, Math.max(1000, deadline - Date.now()));
      if (Array.isArray(targets)) {
        const page = targets.find(
          (entry) => entry && entry.type === 'page' && typeof entry.webSocketDebuggerUrl === 'string'
        );
        if (page) {
          return page.webSocketDebuggerUrl;
        }
      }
    } catch (err) {
      lastError = err;
    }
    await delay(100);
  }

  throw new Error(
    `Timed out resolving CDP page WebSocket target from ${listUrl}` +
    (lastError ? `: ${lastError.message}` : '')
  );
}

class CdpClient {
  constructor(wsUrl) {
    this.wsUrl = wsUrl;
    this.ws = null;
    this.nextId = 1;
    this.pending = new Map();
    this.listeners = new Map();
    this.closed = false;
  }

  connect(timeoutMs = 10000) {
    return new Promise((resolve, reject) => {
      const ws = new WebSocket(this.wsUrl);
      this.ws = ws;
      let settled = false;

      const timer = setTimeout(() => {
        if (!settled) {
          settled = true;
          try {
            ws.close();
          } catch {
            // Ignore close errors on connect timeout.
          }
          reject(new Error(`Timed out connecting to CDP WebSocket ${this.wsUrl}`));
        }
      }, timeoutMs);

      ws.addEventListener('open', () => {
        if (!settled) {
          settled = true;
          clearTimeout(timer);
          resolve();
        }
      });

      ws.addEventListener('error', (event) => {
        const message = event?.message || 'WebSocket connection error';
        if (!settled) {
          settled = true;
          clearTimeout(timer);
          reject(new Error(`CDP WebSocket error: ${message}`));
        }
      });

      ws.addEventListener('close', () => {
        this.closed = true;
        clearTimeout(timer);
        if (!settled) {
          settled = true;
          reject(new Error('CDP WebSocket closed before opening'));
        }
        const closeErr = new Error('CDP WebSocket connection closed');
        for (const entry of this.pending.values()) {
          clearTimeout(entry.timer);
          entry.reject(closeErr);
        }
        this.pending.clear();
      });

      ws.addEventListener('message', (event) => {
        this.handleMessage(event.data);
      });
    });
  }

  handleMessage(raw) {
    let text;
    if (typeof raw === 'string') {
      text = raw;
    } else if (raw instanceof ArrayBuffer) {
      text = Buffer.from(raw).toString('utf8');
    } else if (ArrayBuffer.isView(raw)) {
      text = Buffer.from(raw.buffer, raw.byteOffset, raw.byteLength).toString('utf8');
    } else {
      return;
    }

    let msg;
    try {
      msg = JSON.parse(text);
    } catch {
      return;
    }

    if (typeof msg.id === 'number') {
      const pending = this.pending.get(msg.id);
      if (!pending) {
        return;
      }
      this.pending.delete(msg.id);
      clearTimeout(pending.timer);
      if (msg.error) {
        pending.reject(
          new Error(
            `CDP error for ${pending.method}: ${msg.error.message || JSON.stringify(msg.error)}`
          )
        );
      } else {
        pending.resolve(msg.result);
      }
      return;
    }

    if (typeof msg.method === 'string') {
      const handlers = this.listeners.get(msg.method);
      if (!handlers) {
        return;
      }
      for (const handler of handlers) {
        handler(msg.params || {});
      }
    }
  }

  on(method, handler) {
    let handlers = this.listeners.get(method);
    if (!handlers) {
      handlers = [];
      this.listeners.set(method, handlers);
    }
    handlers.push(handler);
  }

  off(method, handler) {
    const handlers = this.listeners.get(method);
    if (!handlers) {
      return;
    }
    const idx = handlers.indexOf(handler);
    if (idx !== -1) {
      handlers.splice(idx, 1);
    }
  }

  send(method, params = {}, timeoutMs = 15000) {
    if (!this.ws || this.closed || this.ws.readyState !== WebSocket.OPEN) {
      return Promise.reject(new Error(`Cannot send CDP command "${method}": WebSocket is not open`));
    }

    const id = this.nextId;
    this.nextId += 1;

    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(new Error(`CDP command "${method}" timed out after ${timeoutMs}ms`));
      }, timeoutMs);

      this.pending.set(id, { method, resolve, reject, timer });
      try {
        this.ws.send(JSON.stringify({ id, method, params }));
      } catch (err) {
        clearTimeout(timer);
        this.pending.delete(id);
        reject(err);
      }
    });
  }

  close() {
    if (this.closed) {
      return;
    }
    this.closed = true;
    try {
      this.ws?.close();
    } catch {
      // Ignore errors while tearing down.
    }
  }
}

function paethPredictor(a, b, c) {
  const p = a + b - c;
  const pa = Math.abs(p - a);
  const pb = Math.abs(p - b);
  const pc = Math.abs(p - c);
  if (pa <= pb && pa <= pc) {
    return a;
  }
  if (pb <= pc) {
    return b;
  }
  return c;
}

function decodePngBuffer(pngBuffer) {
  const signature = Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]);
  if (pngBuffer.length < 8 || !pngBuffer.subarray(0, 8).equals(signature)) {
    throw new Error('Captured screenshot is not a valid PNG buffer');
  }

  let offset = 8;
  let width = 0;
  let height = 0;
  let bitDepth = 0;
  let colorType = 0;
  let interlace = 0;
  let palette = null;
  const idatChunks = [];

  while (offset + 8 <= pngBuffer.length) {
    const length = pngBuffer.readUInt32BE(offset);
    const type = pngBuffer.toString('ascii', offset + 4, offset + 8);
    const dataStart = offset + 8;
    const dataEnd = dataStart + length;
    if (dataEnd + 4 > pngBuffer.length) {
      throw new Error(`Truncated PNG chunk "${type}"`);
    }

    const data = pngBuffer.subarray(dataStart, dataEnd);
    if (type === 'IHDR') {
      width = data.readUInt32BE(0);
      height = data.readUInt32BE(4);
      bitDepth = data[8];
      colorType = data[9];
      interlace = data[12];
    } else if (type === 'PLTE') {
      palette = data;
    } else if (type === 'IDAT') {
      idatChunks.push(data);
    } else if (type === 'IEND') {
      break;
    }

    offset = dataEnd + 4;
  }

  if (width <= 0 || height <= 0) {
    throw new Error('PNG screenshot has zero dimensions');
  }
  if (bitDepth !== 8) {
    throw new Error(`Unsupported PNG bit depth ${bitDepth}`);
  }
  if (interlace !== 0) {
    throw new Error('Interlaced PNG screenshots are not supported');
  }

  let bpp;
  if (colorType === 0 || colorType === 3) {
    bpp = 1;
  } else if (colorType === 2) {
    bpp = 3;
  } else if (colorType === 4) {
    bpp = 2;
  } else if (colorType === 6) {
    bpp = 4;
  } else {
    throw new Error(`Unsupported PNG color type ${colorType}`);
  }

  const raw = zlib.inflateSync(Buffer.concat(idatChunks));
  const stride = width * bpp;
  const expectedLength = height * (1 + stride);
  if (raw.length < expectedLength) {
    throw new Error(`Unexpected inflated PNG size ${raw.length} (expected at least ${expectedLength})`);
  }

  const pixels = new Uint8Array(height * stride);
  let srcOffset = 0;

  for (let y = 0; y < height; y += 1) {
    const filterType = raw[srcOffset];
    srcOffset += 1;
    const rowStart = y * stride;
    const prevRowStart = (y - 1) * stride;

    for (let x = 0; x < stride; x += 1) {
      const val = raw[srcOffset + x];
      const a = x >= bpp ? pixels[rowStart + x - bpp] : 0;
      const b = y > 0 ? pixels[prevRowStart + x] : 0;
      const c = y > 0 && x >= bpp ? pixels[prevRowStart + x - bpp] : 0;

      if (filterType === 0) {
        pixels[rowStart + x] = val;
      } else if (filterType === 1) {
        pixels[rowStart + x] = (val + a) & 0xff;
      } else if (filterType === 2) {
        pixels[rowStart + x] = (val + b) & 0xff;
      } else if (filterType === 3) {
        pixels[rowStart + x] = (val + ((a + b) >> 1)) & 0xff;
      } else if (filterType === 4) {
        pixels[rowStart + x] = (val + paethPredictor(a, b, c)) & 0xff;
      } else {
        throw new Error(`Unknown PNG scanline filter type ${filterType}`);
      }
    }
    srcOffset += stride;
  }

  return { width, height, bpp, colorType, palette, pixels, stride };
}

function readRgb(decoded, x, y) {
  const i = y * decoded.stride + x * decoded.bpp;
  if (decoded.colorType === 0 || decoded.colorType === 4) {
    const v = decoded.pixels[i];
    return [v, v, v];
  }
  if (decoded.colorType === 3) {
    const idx = decoded.pixels[i] * 3;
    if (decoded.palette) {
      return [decoded.palette[idx], decoded.palette[idx + 1], decoded.palette[idx + 2]];
    }
    const v = decoded.pixels[i];
    return [v, v, v];
  }
  return [decoded.pixels[i], decoded.pixels[i + 1], decoded.pixels[i + 2]];
}

function analyzePngBuffer(pngBuffer) {
  const decoded = decodePngBuffer(pngBuffer);
  const { width, height } = decoded;
  const sampleStep = Math.max(1, Math.floor(Math.sqrt((width * height) / 10000)));
  const unique = new Set();
  let minR = 255;
  let maxR = 0;
  let minG = 255;
  let maxG = 0;
  let minB = 255;
  let maxB = 0;
  let sampled = 0;

  for (let y = 0; y < height; y += sampleStep) {
    for (let x = 0; x < width; x += sampleStep) {
      const [r, g, b] = readRgb(decoded, x, y);
      const packed = (r << 16) | (g << 8) | b;
      unique.add(packed);
      if (r < minR) minR = r;
      if (r > maxR) maxR = r;
      if (g < minG) minG = g;
      if (g > maxG) maxG = g;
      if (b < minB) minB = b;
      if (b > maxB) maxB = b;
      sampled += 1;
    }
  }

  const maxChannelRange = Math.max(maxR - minR, maxG - minG, maxB - minB);
  return {
    width,
    height,
    sampled,
    uniqueColors: unique.size,
    maxChannelRange,
    isSolidOrBlank: unique.size < 2 || maxChannelRange < 8,
  };
}

function comparePngRegions(pngA, pngB, cssRect = null, viewportWidth = VIEWPORT.width, viewportHeight = VIEWPORT.height) {
  if (pngA.width !== pngB.width || pngA.height !== pngB.height) {
    return {
      sampled: 0,
      changed: 0,
      diffRatio: 0,
      meanDelta: 0,
      maxDelta: 0,
      dimensionMismatch: true,
      widthA: pngA.width,
      heightA: pngA.height,
      widthB: pngB.width,
      heightB: pngB.height,
    };
  }

  const scaleX = pngA.width / Math.max(1, viewportWidth);
  const scaleY = pngA.height / Math.max(1, viewportHeight);
  const x0 = cssRect ? Math.max(0, Math.floor(cssRect.x * scaleX)) : 0;
  const y0 = cssRect ? Math.max(0, Math.floor(cssRect.y * scaleY)) : 0;
  const x1 = cssRect ? Math.min(pngA.width, Math.ceil((cssRect.x + cssRect.width) * scaleX)) : pngA.width;
  const y1 = cssRect ? Math.min(pngA.height, Math.ceil((cssRect.y + cssRect.height) * scaleY)) : pngA.height;

  const regionW = Math.max(0, x1 - x0);
  const regionH = Math.max(0, y1 - y0);
  if (regionW === 0 || regionH === 0) {
    return { sampled: 0, changed: 0, diffRatio: 0, meanDelta: 0, maxDelta: 0, dimensionMismatch: false };
  }

  const sampleStep = Math.max(1, Math.floor(Math.sqrt((regionW * regionH) / 4000)));
  let sampled = 0;
  let changed = 0;
  let totalDelta = 0;
  let maxDelta = 0;

  for (let y = y0; y < y1; y += sampleStep) {
    for (let x = x0; x < x1; x += sampleStep) {
      const [rA, gA, bA] = readRgb(pngA, x, y);
      const [rB, gB, bB] = readRgb(pngB, x, y);
      const delta = Math.abs(rA - rB) + Math.abs(gA - gB) + Math.abs(bA - bB);
      totalDelta += delta;
      if (delta > maxDelta) maxDelta = delta;
      if (delta >= 18) changed += 1;
      sampled += 1;
    }
  }

  return {
    sampled,
    changed,
    diffRatio: sampled > 0 ? changed / sampled : 0,
    meanDelta: sampled > 0 ? totalDelta / sampled : 0,
    maxDelta,
    dimensionMismatch: false,
  };
}

function downsampleRgbGrid(decoded, gridW, gridH) {
  const out = new Float64Array(gridW * gridH * 3);
  const srcW = decoded.width;
  const srcH = decoded.height;
  for (let gy = 0; gy < gridH; gy += 1) {
    const y0 = Math.floor((gy * srcH) / gridH);
    const y1 = Math.max(y0 + 1, Math.floor(((gy + 1) * srcH) / gridH));
    for (let gx = 0; gx < gridW; gx += 1) {
      const x0 = Math.floor((gx * srcW) / gridW);
      const x1 = Math.max(x0 + 1, Math.floor(((gx + 1) * srcW) / gridW));
      let sumR = 0;
      let sumG = 0;
      let sumB = 0;
      let count = 0;
      for (let y = y0; y < y1; y += 1) {
        for (let x = x0; x < x1; x += 1) {
          const [r, g, b] = readRgb(decoded, x, y);
          sumR += r;
          sumG += g;
          sumB += b;
          count += 1;
        }
      }
      const idx = (gy * gridW + gx) * 3;
      out[idx] = sumR / count;
      out[idx + 1] = sumG / count;
      out[idx + 2] = sumB / count;
    }
  }
  return out;
}

function pearsonCorrelation(xs, ys) {
  const n = xs.length;
  if (n === 0 || n !== ys.length) {
    return 0;
  }
  let sumX = 0;
  let sumY = 0;
  for (let i = 0; i < n; i += 1) {
    sumX += xs[i];
    sumY += ys[i];
  }
  const meanX = sumX / n;
  const meanY = sumY / n;
  let cov = 0;
  let varX = 0;
  let varY = 0;
  for (let i = 0; i < n; i += 1) {
    const dx = xs[i] - meanX;
    const dy = ys[i] - meanY;
    cov += dx * dy;
    varX += dx * dx;
    varY += dy * dy;
  }
  if (varX < 1e-6 || varY < 1e-6) {
    return (varX < 1e-6 && varY < 1e-6) ? 1 : 0;
  }
  return cov / Math.sqrt(varX * varY);
}

function compareWebglGolden(webglPngBuffer, refPngPath) {
  if (!fs.existsSync(refPngPath)) {
    throw new Error(
      `Desktop golden reference not found at "${refPngPath}". ` +
      'Run ManaClub.exe --golden-update --golden-dir tests/golden first.'
    );
  }
  const stats = analyzePngBuffer(webglPngBuffer);
  if (stats.isSolidOrBlank) {
    return {
      passed: false,
      detail: `WebGL2 golden capture is blank/solid (uniqueColors=${stats.uniqueColors}, maxChannelRange=${stats.maxChannelRange})`,
    };
  }
  const actualDecoded = decodePngBuffer(webglPngBuffer);
  const refBuffer = fs.readFileSync(refPngPath);
  const refDecoded = decodePngBuffer(refBuffer);

  if (actualDecoded.width !== refDecoded.width || actualDecoded.height !== refDecoded.height) {
    return {
      passed: false,
      detail: `dimension mismatch: actual=${actualDecoded.width}x${actualDecoded.height}, ref=${refDecoded.width}x${refDecoded.height}`,
    };
  }

  const gridW = 36;
  const gridH = 64;
  const cells = gridW * gridH;
  const gridA = downsampleRgbGrid(actualDecoded, gridW, gridH);
  const gridB = downsampleRgbGrid(refDecoded, gridW, gridH);

  let absErrSum = 0;
  const lumaA = new Float64Array(cells);
  const lumaB = new Float64Array(cells);
  for (let i = 0; i < cells; i += 1) {
    const idx = i * 3;
    absErrSum +=
      Math.abs(gridA[idx] - gridB[idx]) +
      Math.abs(gridA[idx + 1] - gridB[idx + 1]) +
      Math.abs(gridA[idx + 2] - gridB[idx + 2]);
    lumaA[i] = 0.2126 * gridA[idx] + 0.7152 * gridA[idx + 1] + 0.0722 * gridA[idx + 2];
    lumaB[i] = 0.2126 * gridB[idx] + 0.7152 * gridB[idx + 1] + 0.0722 * gridB[idx + 2];
  }
  const mae = absErrSum / (cells * 3);
  const lumaCorr = pearsonCorrelation(lumaA, lumaB);
  const rgbCorr = pearsonCorrelation(gridA, gridB);

  const maxMae = 18.0;
  const minLumaCorr = 0.85;
  const minRgbCorr = 0.85;
  const passed = mae <= maxMae && lumaCorr >= minLumaCorr && rgbCorr >= minRgbCorr;
  const detail =
    `grid=${gridW}x${gridH}, actual=${actualDecoded.width}x${actualDecoded.height}, ` +
    `ref=${refDecoded.width}x${refDecoded.height}, mae=${mae.toFixed(2)} (<=${maxMae.toFixed(1)}), ` +
    `lumaCorr=${lumaCorr.toFixed(3)} (>=${minLumaCorr.toFixed(2)}), ` +
    `rgbCorr=${rgbCorr.toFixed(3)} (>=${minRgbCorr.toFixed(2)})`;
  return { passed, detail };
}

function buildCanvasMetrics(raw) {
  const resW = Math.max(1, raw.bufWidth || raw.width || VIEWPORT.width);
  const resH = Math.max(1, raw.bufHeight || raw.height || VIEWPORT.height);
  const cssW = Math.max(1, raw.width || VIEWPORT.width);
  const cssH = Math.max(1, raw.height || VIEWPORT.height);
  const left = raw.left || 0;
  const top = raw.top || 0;

  const scaleX = Math.floor(resW / LOGICAL_WIDTH);
  const scaleY = Math.floor(resH / LOGICAL_HEIGHT);
  const intScale = Math.min(scaleX, scaleY);

  let logicalH = LOGICAL_HEIGHT;
  let vpX = 0;
  let vpY = 0;
  let camScale = 1;
  let useIntegerScale = false;

  if (intScale >= 1) {
    useIntegerScale = true;
    camScale = intScale;
    logicalH = Math.min(MAX_LOGICAL_HEIGHT, Math.max(LOGICAL_HEIGHT, Math.floor(resH / camScale)));
    const vpW = LOGICAL_WIDTH * camScale;
    const vpH = logicalH * camScale;
    vpX = Math.floor((resW - vpW) / 2);
    vpY = Math.floor((resH - vpH) / 2);
  } else {
    camScale = Math.min(resW / LOGICAL_WIDTH, resH / LOGICAL_HEIGHT);
  }

  const eh = Math.max(0, logicalH - LOGICAL_HEIGHT);
  const midEh = Math.floor(eh * 0.4);

  const logicalToCss = (lx, ly) => {
    const bufX = useIntegerScale
      ? vpX + lx * camScale
      : resW * 0.5 + (lx - LOGICAL_WIDTH * 0.5) * camScale;
    const bufY = useIntegerScale
      ? vpY + ly * camScale
      : resH * 0.5 + (ly - LOGICAL_HEIGHT * 0.5) * camScale;
    return {
      x: left + bufX * (cssW / resW),
      y: top + bufY * (cssH / resH),
    };
  };

  const logicalRectToCss = (rect, yOffset = 0) => {
    const p0 = logicalToCss(rect.x, rect.y + yOffset);
    const p1 = logicalToCss(rect.x + rect.w, rect.y + rect.h + yOffset);
    return {
      x: p0.x,
      y: p0.y,
      width: p1.x - p0.x,
      height: p1.y - p0.y,
    };
  };

  // Match compute_duel_layout_rects() and compute_duel_hand_rects() in game/duel_layout.cpp.
  const duelCenterBarY = 123 + Math.floor(eh * 0.22);
  const duelDragThresholdY = duelCenterBarY + 17;
  const duelBannerBottomY = 292 + Math.floor(eh * 0.78) + 24;
  const duelBottomBarY = 454 + eh;
  const duelHandTopY = duelBannerBottomY + 2;
  const duelHandCardH = 92;
  const duelHandAreaH = Math.max(0, duelBottomBarY - duelHandTopY);
  const duelHandMaxY = Math.max(duelHandTopY, duelBottomBarY - duelHandCardH - 2);
  const duelHandSlackY = Math.max(0, duelHandMaxY - duelHandTopY);
  const duelHandRaisePx = duelHandAreaH < 136
    ? Math.max(0, Math.min(14, Math.floor(duelHandSlackY * 0.5)))
    : (duelHandAreaH < 148 ? 14 : 18);
  const duelHandLoY = Math.min(duelHandTopY + duelHandRaisePx, duelHandMaxY);
  const duelHandBaseY = Math.max(duelHandLoY, Math.min(duelHandMaxY, duelBottomBarY - 108));
  const duelHandCenterY = duelHandBaseY + duelHandCardH * 0.5;
  const duelBottomBarLogical = { x: 0, y: duelBottomBarY, w: LOGICAL_WIDTH, h: 58 };
  const duelCtrlBtnLogical = { x: 138, y: duelBottomBarY + 9, w: 48, h: 38 };
  const duelPassBtnLogical = { x: 190, y: duelBottomBarY + 6, w: 92, h: 44 };

  return {
    ...raw,
    logicalH,
    eh,
    midEh,
    intScale: Math.max(1, intScale),
    logicalToCss,
    logicalRectToCss,
    duelHandCenterLogical: { x: LOGICAL_WIDTH * 0.5, y: duelHandCenterY },
    duelDragTargetLogical: { x: LOGICAL_WIDTH * 0.5, y: Math.max(80, duelDragThresholdY - 28) },
    duelBottomBarLogical,
    duelCtrlBtnLogical,
    duelPassBtnLogical,
  };
}

function isBenignFaviconFailure(url, status) {
  if (!url) {
    return false;
  }
  try {
    const parsed = new URL(url);
    return parsed.pathname === '/favicon.ico' && (status === 404 || status === undefined);
  } catch {
    return url.endsWith('/favicon.ico') && (status === 404 || status === undefined);
  }
}

function isEssentialRequestUrl(url, baseUrl) {
  if (!url) {
    return false;
  }
  try {
    const parsed = new URL(url);
    const base = new URL(baseUrl);
    if (parsed.origin !== base.origin) {
      return false;
    }
    if (parsed.pathname === '/' || parsed.pathname === '/sw.js') {
      return true;
    }
    return ESSENTIAL_ASSET_PATTERN.test(parsed.pathname);
  } catch {
    return false;
  }
}

function killBrowserProcess(child) {
  if (!child || child.exitCode !== null || child.signalCode !== null) {
    return Promise.resolve();
  }

  const pid = child.pid;
  return new Promise((resolve) => {
    let settled = false;
    const finish = () => {
      if (!settled) {
        settled = true;
        clearTimeout(timer);
        resolve();
      }
    };

    const timer = setTimeout(() => {
      try {
        if (process.platform === 'win32' && pid) {
          spawnSync('taskkill', ['/pid', String(pid), '/T', '/F'], {
            stdio: 'ignore',
            timeout: 5000,
          });
        } else {
          child.kill('SIGKILL');
        }
      } catch {
        // Best-effort cleanup.
      }
      finish();
    }, 2000);

    child.once('exit', () => {
      clearTimeout(timer);
      finish();
    });

    try {
      if (process.platform === 'win32' && pid) {
        spawnSync('taskkill', ['/pid', String(pid), '/T', '/F'], {
          stdio: 'ignore',
          timeout: 5000,
        });
      } else {
        child.kill('SIGTERM');
      }
    } catch {
      clearTimeout(timer);
      finish();
    }
  });
}

function removeTempDir(dirPath) {
  if (!dirPath) {
    return;
  }
  try {
    fs.rmSync(dirPath, { recursive: true, force: true, maxRetries: 5, retryDelay: 100 });
  } catch (err) {
    console.warn(`Warning: failed to remove temp profile dir "${dirPath}": ${err.message}`);
  }
}

function formatRemoteObject(obj) {
  if (!obj) {
    return '';
  }
  if (typeof obj.description === 'string' && obj.description.length > 0) {
    return obj.description;
  }
  if ('value' in obj) {
    return String(obj.value);
  }
  return obj.type || 'unknown';
}

function printSummary(results, elapsedMs) {
  const nameWidth = Math.max(24, ...results.map((r) => r.name.length));
  const divider = '-'.repeat(nameWidth + 46);
  console.log('');
  console.log(divider);
  console.log(`${'CHECK'.padEnd(nameWidth)}  STATUS  DETAIL`);
  console.log(divider);
  for (const r of results) {
    const tag = r.passed ? 'PASS' : 'FAIL';
    console.log(`${r.name.padEnd(nameWidth)}  ${tag.padEnd(6)}  ${r.detail}`);
  }
  console.log(divider);
  const passedCount = results.filter((r) => r.passed).length;
  const allPassed = passedCount === results.length;
  console.log(
    `Result: ${allPassed ? 'PASS' : 'FAIL'} (${passedCount}/${results.length} checks passed in ${elapsedMs}ms)`
  );
  console.log(divider);
  return allPassed;
}

async function waitForPageLoad(cdp, triggerFn, timeoutMs) {
  await new Promise((resolve, reject) => {
    let done = false;
    let timer = null;
    const cleanup = () => {
      if (timer) {
        clearTimeout(timer);
        timer = null;
      }
      cdp.off('Page.loadEventFired', onLoad);
    };
    const onLoad = () => {
      if (done) {
        return;
      }
      done = true;
      cleanup();
      resolve();
    };
    const effectiveTimeoutMs = Math.max(1000, timeoutMs);
    cdp.on('Page.loadEventFired', onLoad);
    timer = setTimeout(() => {
      if (done) {
        return;
      }
      done = true;
      cleanup();
      reject(new Error(`Timed out after ${effectiveTimeoutMs}ms waiting for Page.loadEventFired`));
    }, effectiveTimeoutMs);
    Promise.resolve(triggerFn()).catch((err) => {
      if (!done) {
        done = true;
        cleanup();
        reject(err);
      }
    });
  });
}

async function waitForStatusHidden(cdp, deadline, remainingMs, isCrashed) {
  let statusState = { exists: false, hidden: false, className: '', text: '' };
  while (Date.now() < deadline) {
    if (isCrashed()) {
      break;
    }
    const evalResult = await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const el = document.getElementById('status');
          if (!el) return { exists: false, hidden: false, className: '', text: '' };
          return {
            exists: true,
            hidden: el.hidden === true,
            className: el.className || '',
            text: (el.textContent || '').trim()
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    );
    if (evalResult.result?.value) {
      statusState = evalResult.result.value;
    }
    if (statusState.hidden || statusState.className.includes('error')) {
      break;
    }
    await delay(150);
  }
  return statusState;
}

async function getCanvasMetrics(cdp, timeoutMs) {
  const canvasEval = await cdp.send(
    'Runtime.evaluate',
    {
      expression: `(() => {
        const c = document.querySelector('canvas');
        if (!c) return { exists: false, left: 0, top: 0, width: 0, height: 0, bufWidth: 0, bufHeight: 0, centerX: 0, centerY: 0 };
        const r = c.getBoundingClientRect();
        return {
          exists: true,
          left: r.left,
          top: r.top,
          width: Math.round(r.width),
          height: Math.round(r.height),
          bufWidth: c.width,
          bufHeight: c.height,
          centerX: r.left + r.width / 2,
          centerY: r.top + r.height / 2
        };
      })()`,
      returnByValue: true,
    },
    timeoutMs
  );
  const raw = canvasEval.result?.value || { exists: false, width: 0, height: 0 };
  return raw.exists ? buildCanvasMetrics(raw) : { ...raw, logicalH: LOGICAL_HEIGHT, eh: 0, midEh: 0 };
}

async function waitFrames(cdp, count, timeoutMs) {
  await cdp.send(
    'Runtime.evaluate',
    {
      expression: `new Promise((resolve) => {
        let count = 0;
        function tick() {
          count += 1;
          if (count >= ${Math.max(1, count)}) resolve(true);
          else requestAnimationFrame(tick);
        }
        requestAnimationFrame(tick);
      })`,
      awaitPromise: true,
      returnByValue: true,
    },
    timeoutMs
  );
}

async function capturePng(cdp, timeoutMs) {
  const shot = await cdp.send('Page.captureScreenshot', { format: 'png' }, timeoutMs);
  const buffer = Buffer.from(shot.data || '', 'base64');
  return { buffer, decoded: decodePngBuffer(buffer) };
}

async function dispatchMouseTap(cdp, x, y, timeoutMs) {
  await cdp.send('Input.dispatchMouseEvent', {
    type: 'mouseMoved',
    x,
    y,
    button: 'none',
  }, timeoutMs);
  await cdp.send('Input.dispatchMouseEvent', {
    type: 'mousePressed',
    x,
    y,
    button: 'left',
    clickCount: 1,
  }, timeoutMs);
  await waitFrames(cdp, 2, timeoutMs);
  await cdp.send('Input.dispatchMouseEvent', {
    type: 'mouseReleased',
    x,
    y,
    button: 'left',
    clickCount: 1,
  }, timeoutMs);
  await waitFrames(cdp, 1, timeoutMs);
}

async function dispatchKeyTap(cdp, keySpec, timeoutMs) {
  const base = {
    key: keySpec.key,
    code: keySpec.code,
    windowsVirtualKeyCode: keySpec.vk,
    nativeVirtualKeyCode: keySpec.vk,
  };
  await cdp.send('Input.dispatchKeyEvent', {
    type: 'keyDown',
    ...base,
    ...(keySpec.modifiers ? { modifiers: keySpec.modifiers } : {}),
    ...(keySpec.text !== undefined ? { text: keySpec.text } : {}),
  }, timeoutMs);
  await delay(30);
  await cdp.send('Input.dispatchKeyEvent', {
    type: 'keyUp',
    ...base,
    ...(keySpec.modifiers ? { modifiers: keySpec.modifiers } : {}),
  }, timeoutMs);
}

async function dismissOverworldBeatSheet(cdp, expectedBeatId, saveKey, stepDeadline, remainingMs) {
  await waitFrames(cdp, 3, remainingMs());
  const sendFrameSyncedEscape = async () => {
    await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => { document.getElementById('canvas')?.focus(); return true; })()`,
        returnByValue: true,
      },
      remainingMs()
    );
    const escBase = {
      key: 'Escape',
      code: 'Escape',
      windowsVirtualKeyCode: 27,
      nativeVirtualKeyCode: 27,
    };
    await cdp.send('Input.dispatchKeyEvent', { type: 'keyDown', ...escBase }, remainingMs());
    await waitFrames(cdp, 2, remainingMs());
    await cdp.send('Input.dispatchKeyEvent', { type: 'keyUp', ...escBase }, remainingMs());
    await waitFrames(cdp, 2, remainingMs());
  };

  await sendFrameSyncedEscape();

  if (!expectedBeatId || !saveKey || !saveKey.endsWith('/save_demo.json')) {
    return;
  }

  const checkSeen = (deadline) =>
    waitForIdbfsPredicate(
      cdp,
      (s) => {
        const parsed = parseJsonSafe(s.jsonByKey[saveKey]);
        return Array.isArray(parsed?.seen_beat_ids) && parsed.seen_beat_ids.includes(expectedBeatId);
      },
      deadline,
      remainingMs
    );

  const firstDeadline = Math.min(stepDeadline, Date.now() + 3000);
  let seenPoll = await checkSeen(firstDeadline);
  if (!seenPoll.matched) {
    await sendFrameSyncedEscape();
    seenPoll = await checkSeen(Math.max(stepDeadline, Date.now() + 3000));
  }
  if (!seenPoll.matched) {
    const parsed = parseJsonSafe(seenPoll.state?.jsonByKey?.[saveKey]);
    const seenList = Array.isArray(parsed?.seen_beat_ids)
      ? parsed.seen_beat_ids.join(', ')
      : 'none';
    throw new Error(
      `Beat sheet "${expectedBeatId}" was not dismissed after two frame-synced Escape taps (seen_beat_ids=[${seenList}])`
    );
  }
}

async function dispatchTouchDrag(cdp, start, end, steps, timeoutMs) {
  const stepCount = Math.max(2, steps);
  await cdp.send('Input.dispatchTouchEvent', {
    type: 'touchStart',
    touchPoints: [{
      x: Math.round(start.x),
      y: Math.round(start.y),
      id: 1,
      radiusX: 4,
      radiusY: 4,
      force: 1,
    }],
  }, timeoutMs);
  await delay(40);
  for (let i = 1; i <= stepCount; i += 1) {
    const t = i / stepCount;
    const x = start.x + (end.x - start.x) * t;
    const y = start.y + (end.y - start.y) * t;
    await cdp.send('Input.dispatchTouchEvent', {
      type: 'touchMove',
      touchPoints: [{
        x: Math.round(x),
        y: Math.round(y),
        id: 1,
        radiusX: 4,
        radiusY: 4,
        force: 1,
      }],
    }, timeoutMs);
    await delay(25);
  }
  await cdp.send('Input.dispatchTouchEvent', {
    type: 'touchEnd',
    touchPoints: [],
  }, timeoutMs);
}

function formatTransitionFailureDiff(transition) {
  return transition.dimensionMismatch
    ? `dimension mismatch ${transition.diff.widthA}x${transition.diff.heightA} vs ${transition.diff.widthB}x${transition.diff.heightB}`
    : `diff=${(transition.diff.diffRatio * 100).toFixed(1)}%`;
}

async function waitForRegionChange(cdp, baselineDecoded, cssRect, stepDeadline, remainingMs, minDiffRatio) {
  let latest = null;
  let lastDiff = { diffRatio: 0, meanDelta: 0, maxDelta: 0, dimensionMismatch: false };
  while (Date.now() < stepDeadline) {
    await waitFrames(cdp, 2, remainingMs());
    latest = await capturePng(cdp, remainingMs());
    lastDiff = comparePngRegions(baselineDecoded, latest.decoded, cssRect);
    if (lastDiff.dimensionMismatch) {
      return { changed: false, dimensionMismatch: true, png: latest, diff: lastDiff };
    }
    if (lastDiff.diffRatio >= minDiffRatio) {
      return { changed: true, dimensionMismatch: false, png: latest, diff: lastDiff };
    }
    await delay(120);
  }
  return { changed: false, dimensionMismatch: Boolean(lastDiff.dimensionMismatch), png: latest, diff: lastDiff };
}

async function awaitIdbfsSync(cdp, timeoutMs) {
  const evalResult = await cdp.send(
    'Runtime.evaluate',
    {
      expression: `(async () => {
        const deadline = Date.now() + ${Math.max(500, Math.floor(timeoutMs))};
        while (Date.now() < deadline) {
          const ref = globalThis.__labradorIdbfsSync;
          if (!ref) return true;
          if (typeof ref.then === 'function') {
            let timerId = null;
            const settled = await Promise.race([
              Promise.resolve(ref).then(() => true, () => false),
              new Promise((r) => {
                timerId = setTimeout(() => r(false), Math.max(50, deadline - Date.now()));
              })
            ]);
            if (timerId !== null) clearTimeout(timerId);
            return settled === true;
          }
          if (ref.promise && typeof ref.promise.then === 'function') {
            let timerId = null;
            const settled = await Promise.race([
              Promise.resolve(ref.promise).then(() => true, () => false),
              new Promise((r) => {
                timerId = setTimeout(() => r(false), Math.max(50, deadline - Date.now()));
              })
            ]);
            if (timerId !== null) clearTimeout(timerId);
            if (!settled) return false;
            continue;
          }
          if (!ref.inFlight && !ref.pending) return true;
          await new Promise((r) => setTimeout(r, 40));
        }
        return false;
      })()`,
      awaitPromise: true,
      returnByValue: true,
    },
    timeoutMs + 2000
  );
  if (evalResult.exceptionDetails) {
    return false;
  }
  return evalResult.result?.value === true;
}

async function readIdbfsState(cdp, timeoutMs) {
  const evalResult = await cdp.send(
    'Runtime.evaluate',
    {
      expression: `(async () => {
        if (!('indexedDB' in window)) {
          return { supported: false, dbNames: [], dbName: '', keys: [], jsonByKey: {}, error: 'indexedDB unsupported' };
        }
        let dbNames = [];
        try {
          if (typeof indexedDB.databases === 'function') {
            const list = await indexedDB.databases();
            dbNames = list.map((d) => d && d.name).filter((n) => typeof n === 'string');
          }
        } catch (_err) {
          dbNames = [];
        }
        const preferred = ['/save', '/user_saves'];
        let dbName = preferred.find((name) => dbNames.includes(name)) || '';
        if (!dbName && dbNames.length > 0) {
          dbName = dbNames.find((name) => /save/i.test(name)) || '';
        }
        if (!dbName) {
          return { supported: true, dbNames, dbName: '', keys: [], jsonByKey: {}, error: '' };
        }
        const openDb = () => new Promise((resolve, reject) => {
          const req = indexedDB.open(dbName);
          req.onsuccess = () => resolve(req.result);
          req.onerror = () => reject(req.error || new Error('indexedDB.open failed'));
        });
        let db = null;
        try {
          db = await openDb();
          if (!db.objectStoreNames.contains('FILE_DATA')) {
            return { supported: true, dbNames, dbName, keys: [], jsonByKey: {}, error: 'FILE_DATA store missing' };
          }
          const tx = db.transaction('FILE_DATA', 'readonly');
          const store = tx.objectStore('FILE_DATA');
          const keys = await new Promise((resolve, reject) => {
            const req = store.getAllKeys();
            req.onsuccess = () => resolve((req.result || []).map(String));
            req.onerror = () => reject(req.error || new Error('getAllKeys failed'));
          });
          const jsonByKey = {};
          const decoder = new TextDecoder('utf-8');
          for (const key of keys) {
            if (!key.endsWith('.json')) continue;
            const entry = await new Promise((resolve, reject) => {
              const req = store.get(key);
              req.onsuccess = () => resolve(req.result);
              req.onerror = () => reject(req.error || new Error('get failed'));
            });
            if (entry && entry.contents) {
              const bytes = entry.contents instanceof Uint8Array
                ? entry.contents
                : new Uint8Array(entry.contents);
              jsonByKey[key] = decoder.decode(bytes);
            }
          }
          return { supported: true, dbNames, dbName, keys, jsonByKey, error: '' };
        } catch (err) {
          return { supported: true, dbNames, dbName, keys: [], jsonByKey: {}, error: String(err) };
        } finally {
          if (db) {
            try { db.close(); } catch (_err) {}
          }
        }
      })()`,
      awaitPromise: true,
      returnByValue: true,
    },
    timeoutMs
  );
  return evalResult.result?.value || {
    supported: false,
    dbNames: [],
    dbName: '',
    keys: [],
    jsonByKey: {},
    error: 'No result from IndexedDB probe',
  };
}

function parseJsonSafe(raw) {
  try {
    return JSON.parse(raw);
  } catch {
    return null;
  }
}

async function waitForIdbfsPredicate(cdp, predicate, stepDeadline, remainingMs) {
  let latest = null;
  while (Date.now() < stepDeadline) {
    latest = await readIdbfsState(cdp, remainingMs());
    if (predicate(latest)) {
      return { matched: true, state: latest };
    }
    await delay(180);
  }
  return { matched: false, state: latest };
}

async function waitForSwState(cdp, requireActivatedAndCached, stepDeadline, remainingMs) {
  let swInfo = {
    supported: false,
    count: 0,
    state: '',
    scriptURL: '',
    cacheName: '',
    cachedPaths: [],
    missingPaths: [...REQUIRED_SW_CACHE_PATHS],
  };

  while (Date.now() < stepDeadline) {
    const swEval = await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(async () => {
          if (!('serviceWorker' in navigator)) {
            return {
              supported: false, count: 0, state: '', scriptURL: '',
              cacheName: '', cachedPaths: [], missingPaths: ${JSON.stringify(REQUIRED_SW_CACHE_PATHS)}
            };
          }
          const regs = await navigator.serviceWorker.getRegistrations();
          let state = '';
          let scriptURL = '';
          for (const reg of regs) {
            const worker = ${requireActivatedAndCached ? 'reg.active' : '(reg.active || reg.waiting || reg.installing)'};
            const url = worker ? worker.scriptURL : '';
            if (url.includes('sw.js')) {
              state = worker.state;
              scriptURL = url;
              break;
            }
          }
          let cacheName = '';
          let cachedPaths = [];
          const required = ${JSON.stringify(REQUIRED_SW_CACHE_PATHS)};
          let missingPaths = required.slice();
          if (${requireActivatedAndCached ? 'true' : 'false'} && 'caches' in window) {
            const names = await caches.keys();
            cacheName = names.find((n) => n.startsWith('manaclub-pwa-')) || '';
            if (cacheName) {
              const cache = await caches.open(cacheName);
              const reqs = await cache.keys();
              const pathSet = new Set(reqs.map((r) => {
                try { return new URL(r.url).pathname; } catch (_e) { return ''; }
              }));
              cachedPaths = Array.from(pathSet).filter(Boolean).sort();
              missingPaths = required.filter((p) => !pathSet.has(p));
            }
          }
          return { supported: true, count: regs.length, state, scriptURL, cacheName, cachedPaths, missingPaths };
        })()`,
        awaitPromise: true,
        returnByValue: true,
      },
      remainingMs()
    );
    swInfo = swEval.result?.value || swInfo;
    if (requireActivatedAndCached) {
      if (swInfo.supported &&
          swInfo.state === 'activated' &&
          swInfo.scriptURL.includes('sw.js') &&
          swInfo.cacheName &&
          swInfo.missingPaths.length === 0) {
        return swInfo;
      }
    } else if (swInfo.count >= 1 && swInfo.scriptURL.includes('sw.js')) {
      return swInfo;
    }
    await delay(200);
  }
  return swInfo;
}

const FULL_E2E_BOOTSTRAP_SCRIPT = `(() => {
  if (window.__mcE2eObserverInstalled) return;
  window.__mcE2eObserverInstalled = true;
  window.__mcE2eCspViolations = [];
  window.addEventListener('securitypolicyviolation', (event) => {
    const item = {
      effectiveDirective: event.effectiveDirective || '',
      violatedDirective: event.violatedDirective || '',
      blockedURI: event.blockedURI || '',
      sourceFile: event.sourceFile || '',
      lineNumber: event.lineNumber || 0,
      columnNumber: event.columnNumber || 0,
      sample: event.sample || '',
      disposition: event.disposition || ''
    };
    window.__mcE2eCspViolations.push(item);
    if (typeof window.__mcE2eReportCsp === 'function') {
      try {
        window.__mcE2eReportCsp(JSON.stringify(item));
      } catch (_err) {}
    }
  }, true);

  const splash = {
    sawStatus: false,
    sawFrame: false,
    sawVisiblePortrait: false,
    frameRect: null,
    sawProgressBar: false,
    progressAttrs: null,
    progressValues: [],
    sawOfflineBadgeVisible: false,
    statusHiddenAtDomReady: false
  };
  window.__mcE2eSplash = splash;

  const recordProgress = (prog) => {
    if (!prog) return;
    const val = Number(prog.value);
    if (Number.isFinite(val) && (splash.progressValues.length === 0 || splash.progressValues[splash.progressValues.length - 1] !== val)) {
      if (splash.progressValues.length < 32) {
        splash.progressValues.push(val);
      }
    }
  };

  const inspectSplash = () => {
    const status = document.getElementById('status');
    const frame = status ? status.querySelector('.mc-splash-frame') : null;
    const prog = document.getElementById('status-progress');
    const badge = document.getElementById('status-offline-badge');
    if (status) {
      splash.sawStatus = true;
    }
    if (frame) {
      splash.sawFrame = true;
      const r = frame.getBoundingClientRect();
      if (status && !status.hidden && r.width > 0 && r.height > 0) {
        splash.frameRect = { width: Math.round(r.width), height: Math.round(r.height) };
        if (r.height > r.width) {
          splash.sawVisiblePortrait = true;
        }
      }
    }
    if (prog) {
      splash.sawProgressBar = true;
      splash.progressAttrs = {
        role: prog.getAttribute('role') || '',
        max: Number(prog.getAttribute('max')),
        ariaValueMin: prog.getAttribute('aria-valuemin') || '',
        ariaValueMax: prog.getAttribute('aria-valuemax') || '',
        ariaValueNow: prog.getAttribute('aria-valuenow') || ''
      };
      recordProgress(prog);
    }
    if (badge && !badge.hidden) {
      splash.sawOfflineBadgeVisible = true;
    }
  };

  const attachObservers = () => {
    const status = document.getElementById('status');
    if (status) {
      splash.statusHiddenAtDomReady = status.hidden === true;
    }
    inspectSplash();
    const observer = new MutationObserver(() => {
      inspectSplash();
    });
    if (status) {
      observer.observe(status, { attributes: true, attributeFilter: ['hidden', 'class'] });
    }
    const prog = document.getElementById('status-progress');
    if (prog) {
      observer.observe(prog, { attributes: true, attributeFilter: ['value', 'aria-valuenow', 'aria-valuetext'] });
    }
    const badge = document.getElementById('status-offline-badge');
    if (badge) {
      observer.observe(badge, { attributes: true, attributeFilter: ['hidden'] });
    }
    window.__mcE2eSplashObserver = observer;
  };

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', attachObservers, { once: true });
  } else {
    attachObservers();
  }
})();`;

function validateCspDirectives(csp, { requireFrameAncestors, forbidFrameAncestors }) {
  const issues = [];
  if (!csp || !csp.trim()) {
    issues.push('missing CSP value');
    return issues;
  }
  const normalized = csp.toLowerCase();
  if (!/default-src[^;]*'self'/.test(normalized)) {
    issues.push("missing default-src 'self'");
  }
  if (!/script-src[^;]*'self'/.test(normalized) || !/script-src[^;]*'wasm-unsafe-eval'/.test(normalized)) {
    issues.push("missing script-src 'self' 'wasm-unsafe-eval'");
  }
  if (!/style-src[^;]*'self'/.test(normalized)) {
    issues.push("missing style-src 'self'");
  }
  if (normalized.includes("'unsafe-inline'")) {
    issues.push("contains forbidden 'unsafe-inline'");
  }
  if (normalized.includes("'unsafe-eval'")) {
    issues.push("contains forbidden 'unsafe-eval'");
  }
  if (requireFrameAncestors && !/frame-ancestors[^;]*'none'/.test(normalized)) {
    issues.push("missing frame-ancestors 'none'");
  }
  if (forbidFrameAncestors && normalized.includes('frame-ancestors')) {
    issues.push('meta CSP should not contain frame-ancestors');
  }
  return issues;
}

async function harvestPageCspViolations(cdp, collector, timeoutMs) {
  try {
    const res = await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const list = Array.isArray(window.__mcE2eCspViolations) ? window.__mcE2eCspViolations.splice(0) : [];
          return {
            installed: Boolean(window.__mcE2eObserverInstalled),
            items: list
          };
        })()`,
        returnByValue: true,
      },
      timeoutMs
    );
    if (res.exceptionDetails) {
      const details = res.exceptionDetails;
      const errMsg = details.exception
        ? formatRemoteObject(details.exception)
        : (details.text || 'CSP harvest evaluation exception');
      return { ok: false, installed: false, error: errMsg };
    }
    const val = res.result?.value;
    if (val && Array.isArray(val.items)) {
      for (const item of val.items) {
        collector(item);
      }
    }
    return { ok: true, installed: Boolean(val?.installed), error: '' };
  } catch (err) {
    return { ok: false, installed: false, error: err?.message || String(err) };
  }
}

async function inspectInitialCspAndDom(cdp, timeoutMs) {
  const res = await cdp.send(
    'Runtime.evaluate',
    {
      expression: `(() => {
        const meta = document.querySelector('meta[http-equiv="Content-Security-Policy"]');
        const inlineStyles = document.querySelectorAll('style').length;
        const inlineScripts = document.querySelectorAll('script:not([src])').length;
        const styleAttrs = document.querySelectorAll('[style]').length;
        const inlineHandlers = [];
        for (const el of document.querySelectorAll('*')) {
          for (const attr of el.attributes) {
            if (/^on/i.test(attr.name)) {
              inlineHandlers.push(el.tagName.toLowerCase() + '[' + attr.name + ']');
            }
          }
        }
        return {
          observerInstalled: Boolean(window.__mcE2eObserverInstalled),
          metaCsp: meta ? (meta.getAttribute('content') || '') : '',
          inlineStyles,
          inlineScripts,
          styleAttrs,
          inlineHandlers: inlineHandlers.slice(0, 8)
        };
      })()`,
      returnByValue: true,
    },
    timeoutMs
  );
  return res.result?.value || {
    observerInstalled: false,
    metaCsp: '',
    inlineStyles: -1,
    inlineScripts: -1,
    styleAttrs: -1,
    inlineHandlers: [],
  };
}

function rectsOverlap(a, b) {
  return a.x < b.x + b.width &&
    a.x + a.width > b.x &&
    a.y < b.y + b.height &&
    a.y + a.height > b.y;
}

async function runFullE2eChecks({
  cdp,
  cleanTitlePng,
  metrics,
  deadline,
  remainingMs,
  runtimeExceptions,
  consoleErrors,
  logErrors,
  isCrashed,
  hasHeadersCsp,
  getDocumentCspHeader,
  getCspViolations,
  getCspConsoleIssues,
  recordCspViolation,
  setOfflinePhase,
  getOfflineStats,
  record,
}) {
  const stepBudget = (ms) => Math.min(deadline, Date.now() + ms);
  const cspHarvestErrors = [];
  const harvestCsp = async (label) => {
    const harvest = await harvestPageCspViolations(cdp, recordCspViolation, remainingMs());
    if (!harvest.ok) {
      cspHarvestErrors.push(`${label}: ${harvest.error}`);
    }
    return harvest;
  };
  const formatTransitionFailureDiff = (transition) => (
    transition.dimensionMismatch
      ? `dimension mismatch ${transition.diff.widthA}x${transition.diff.heightA} vs ${transition.diff.widthB}x${transition.diff.heightB}`
      : `diff=${(transition.diff.diffRatio * 100).toFixed(1)}%`
  );

  // Capture initial CSP meta/DOM hygiene before any modal CSSOM styling runs.
  const initialCspDom = await inspectInitialCspAndDom(cdp, remainingMs());

  // 0. Portrait boot splash progress bar & clean hide once WASM initializes.
  try {
    const splashEval = await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const observed = window.__mcE2eSplash || null;
          const status = document.getElementById('status');
          const prog = document.getElementById('status-progress');
          const pct = document.getElementById('status-pct');
          const text = document.getElementById('status-text');
          const retry = document.getElementById('status-retry');
          const progRect = prog ? prog.getBoundingClientRect() : null;
          const frame = status ? status.querySelector('.mc-splash-frame') : null;
          const frameAspect = frame ? getComputedStyle(frame).aspectRatio : '';
          return {
            observed,
            hasStatus: Boolean(status),
            statusHidden: Boolean(status && status.hidden),
            statusDisplay: status ? getComputedStyle(status).display : '',
            statusError: Boolean(status && status.classList.contains('error')),
            hasProgress: Boolean(prog),
            progressRole: prog ? (prog.getAttribute('role') || '') : '',
            progressMax: prog ? Number(prog.getAttribute('max')) : NaN,
            progressValue: prog ? Number(prog.value) : NaN,
            progressValueMin: prog ? (prog.getAttribute('aria-valuemin') || '') : '',
            progressValueMax: prog ? (prog.getAttribute('aria-valuemax') || '') : '',
            progressValueNow: prog ? (prog.getAttribute('aria-valuenow') || '') : '',
            progressWidth: progRect ? Math.round(progRect.width) : -1,
            progressHeight: progRect ? Math.round(progRect.height) : -1,
            pctText: pct ? (pct.textContent || '').trim() : '',
            statusText: text ? (text.textContent || '').trim() : '',
            retryHidden: Boolean(retry && retry.hidden),
            frameAspect,
            activeId: document.activeElement ? document.activeElement.id : ''
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    );
    const s = splashEval.result?.value || {};
    const obs = s.observed || {};
    const issues = [];
    if (!s.hasStatus || !s.hasProgress) issues.push('missing #status or #status-progress');
    if (s.progressRole !== 'progressbar') issues.push(`role="${s.progressRole}"`);
    if (s.progressMax !== 100) issues.push(`max=${s.progressMax}`);
    if (s.progressValueMin !== '0' || s.progressValueMax !== '100') {
      issues.push(`aria range=${s.progressValueMin}..${s.progressValueMax}`);
    }
    if (s.progressValue !== 100 || s.progressValueNow !== '100') {
      issues.push(`final progress=${s.progressValue} (aria-valuenow="${s.progressValueNow}")`);
    }
    if (s.pctText !== '100%') issues.push(`pctText="${s.pctText}"`);
    if (!s.statusHidden || s.statusDisplay !== 'none') {
      issues.push(`status not hidden (hidden=${s.statusHidden}, display="${s.statusDisplay}")`);
    }
    if (s.statusError) issues.push('status has error class');
    if (s.progressWidth !== 0 || s.progressHeight !== 0) {
      issues.push(`progress rect=${s.progressWidth}x${s.progressHeight} (expected 0x0)`);
    }
    if (s.statusText !== '') issues.push(`statusText="${s.statusText}"`);
    if (!s.retryHidden) issues.push('#status-retry not hidden');
    if (!obs.sawFrame) issues.push('missing .mc-splash-frame');
    if (obs.statusHiddenAtDomReady) {
      issues.push('#status was already hidden at DOMContentLoaded');
    }
    if (obs.sawVisiblePortrait !== true) {
      issues.push(`splash not visibly rendered in portrait (sawVisiblePortrait=${Boolean(obs.sawVisiblePortrait)}, rect=${JSON.stringify(obs.frameRect)}, aspect="${s.frameAspect}")`);
    }
    const rectInfo = obs.frameRect ? `${obs.frameRect.width}x${obs.frameRect.height}` : `aspect=${s.frameAspect || '?'}`;
    const valuesInfo = Array.isArray(obs.progressValues) ? obs.progressValues.join('->') : '';
    record(
      'Portrait boot splash',
      issues.length === 0,
      issues.length === 0
        ? `frame=${rectInfo}, role=progressbar (${valuesInfo || '100'}), hidden display=none, rect=0x0`
        : issues.join('; ')
    );
  } catch (err) {
    record('Portrait boot splash', false, err?.message || String(err));
  }

  // 1. Campaign flow: TitleState -> StarterPickerState -> ClubOverworldState -> DuelState (mulligan keep + turn 1 checkpoint).
  let inDuelTurn1 = false;
  let saveKey = '';
  let resumeKey = '';
  let duelPhase = '';
  let duelTurn = 0;

  try {
    const newGamePt = metrics.logicalToCss(
      TITLE_NEW_GAME_BTN.x + TITLE_NEW_GAME_BTN.w * 0.5,
      TITLE_NEW_GAME_BTN.y + TITLE_NEW_GAME_BTN.h * 0.5 + metrics.eh
    );
    await dispatchMouseTap(cdp, newGamePt.x, newGamePt.y, remainingMs());
    const starterTransition = await waitForRegionChange(
      cdp, cleanTitlePng.decoded, null, stepBudget(6000), remainingMs, 0.12
    );
    if (!starterTransition.changed) {
      throw new Error(
        `TitleState -> StarterPickerState tap(${Math.round(newGamePt.x)},${Math.round(newGamePt.y)}) did not change frame (${formatTransitionFailureDiff(starterTransition)})`
      );
    }

    await delay(150);
    const startPt = metrics.logicalToCss(
      STARTER_START_BTN_WITH_BACK.x + STARTER_START_BTN_WITH_BACK.w * 0.5,
      STARTER_START_BTN_WITH_BACK.y + STARTER_START_BTN_WITH_BACK.h * 0.5 + metrics.eh
    );
    await dispatchMouseTap(cdp, startPt.x, startPt.y, remainingMs());
    const hubTransition = await waitForRegionChange(
      cdp, starterTransition.png.decoded, null, stepBudget(7000), remainingMs, 0.15
    );
    if (!hubTransition.changed) {
      throw new Error(
        `StarterPickerState -> ClubOverworldState tap(${Math.round(startPt.x)},${Math.round(startPt.y)}) did not change frame (${formatTransitionFailureDiff(hubTransition)})`
      );
    }

    const savePoll = await waitForIdbfsPredicate(
      cdp,
      (s) => s.keys.some((k) => /\/save_[^/]+\.json$/.test(k) && Boolean(s.jsonByKey[k])),
      stepBudget(6000),
      remainingMs
    );
    if (!savePoll.matched) {
      throw new Error(
        `Campaign save JSON did not appear in IDBFS after starting adventure (db="${savePoll.state?.dbName || 'none'}", keys=[${(savePoll.state?.keys || []).join(', ')}])`
      );
    }
    saveKey = savePoll.state.keys.find((k) => /\/save_[^/]+\.json$/.test(k)) || '';

    // Wait out ClubOverworldState activation/fade-in, reliably dismiss any
    // auto-triggered Clubhouse Beat Sheet (beat_hub_welcome), then cycle to club 0.
    await dismissOverworldBeatSheet(cdp, 'beat_hub_welcome', saveKey, stepBudget(6000), remainingMs);
    const preClubPng = await capturePng(cdp, remainingMs());
    const nextClubPt = metrics.logicalToCss(
      OVERWORLD_HUD_NEXT_BTN.x + OVERWORLD_HUD_NEXT_BTN.w * 0.5,
      OVERWORLD_HUD_NEXT_BTN.y + OVERWORLD_HUD_NEXT_BTN.h * 0.5
    );
    await dispatchMouseTap(cdp, nextClubPt.x, nextClubPt.y, remainingMs());
    const clubTransition = await waitForRegionChange(
      cdp, preClubPng.decoded, null, stepBudget(6000), remainingMs, 0.08
    );
    if (!clubTransition.changed) {
      throw new Error(
        `ClubOverworldState Hub -> Club 0 tap(${Math.round(nextClubPt.x)},${Math.round(nextClubPt.y)}) did not change frame (${formatTransitionFailureDiff(clubTransition)})`
      );
    }

    // Wait out fade-in, reliably dismiss any auto-triggered club beat sheet
    // (beat_founders_banner), tap member_slots[0] tile (2,3), and wait for dialogue.
    await dismissOverworldBeatSheet(cdp, 'beat_founders_banner', saveKey, stepBudget(6000), remainingMs);
    const preDialoguePng = await capturePng(cdp, remainingMs());
    const npcTilePt = metrics.logicalToCss(
      OVERWORLD_FIRST_MEMBER_TILE.x + OVERWORLD_FIRST_MEMBER_TILE.w * 0.5,
      OVERWORLD_FIRST_MEMBER_TILE.y + OVERWORLD_FIRST_MEMBER_TILE.h * 0.5
    );
    await dispatchMouseTap(cdp, npcTilePt.x, npcTilePt.y, remainingMs());
    const dlgBandCss = metrics.logicalRectToCss(OVERWORLD_DLG_BAND, metrics.eh);
    const dialogueTransition = await waitForRegionChange(
      cdp, preDialoguePng.decoded, dlgBandCss, stepBudget(8000), remainingMs, 0.15
    );
    if (!dialogueTransition.changed) {
      throw new Error(
        `Tapping NPC tile (2,3) at (${Math.round(npcTilePt.x)},${Math.round(npcTilePt.y)}) did not open dialogue panel (${formatTransitionFailureDiff(dialogueTransition)})`
      );
    }

    // Tap DUEL button in dialogue panel.
    await delay(120);
    const duelBtnPt = metrics.logicalToCss(
      OVERWORLD_DLG_DUEL_BTN.x + OVERWORLD_DLG_DUEL_BTN.w * 0.5,
      OVERWORLD_DLG_DUEL_BTN.y + OVERWORLD_DLG_DUEL_BTN.h * 0.5 + metrics.eh
    );
    await dispatchMouseTap(cdp, duelBtnPt.x, duelBtnPt.y, remainingMs());
    const duelTransition = await waitForRegionChange(
      cdp, dialogueTransition.png.decoded, null, stepBudget(8000), remainingMs, 0.15
    );
    if (!duelTransition.changed) {
      throw new Error(
        `Dialogue DUEL button tap(${Math.round(duelBtnPt.x)},${Math.round(duelBtnPt.y)}) did not enter DuelState (${formatTransitionFailureDiff(duelTransition)})`
      );
    }

    // Wait for initial duel checkpoint (mulligan phase), then tap KEEP.
    const initialResumePoll = await waitForIdbfsPredicate(
      cdp,
      (s) => s.keys.some((k) => /\/resume_[^/]+\.json$/.test(k) && Boolean(s.jsonByKey[k])),
      stepBudget(6000),
      remainingMs
    );
    if (!initialResumePoll.matched) {
      throw new Error('DuelState entry did not write resume_*.json checkpoint to IDBFS');
    }

    await delay(250);
    const mullDy = Math.floor(metrics.eh * 0.5);
    const mullKeepPt = metrics.logicalToCss(
      DUEL_MULL_KEEP_BTN.x + DUEL_MULL_KEEP_BTN.w * 0.5,
      DUEL_MULL_KEEP_BTN.y + DUEL_MULL_KEEP_BTN.h * 0.5 + mullDy
    );
    await dispatchMouseTap(cdp, mullKeepPt.x, mullKeepPt.y, remainingMs());

    // Wait for player mulligan_kept and AI advance to turn 1 checkpoint.
    const turn1Poll = await waitForIdbfsPredicate(
      cdp,
      (s) => {
        const key = s.keys.find((k) => /\/resume_[^/]+\.json$/.test(k));
        if (!key || !s.jsonByKey[key]) return false;
        const parsed = parseJsonSafe(s.jsonByKey[key]);
        const match = parsed?.match_state;
        const p0 = Array.isArray(match?.players) ? match.players[0] : null;
        return Boolean(p0 && p0.mulligan_kept === true && match.phase && match.phase !== 'mulligan');
      },
      stepBudget(9000),
      remainingMs
    );
    const turn1SyncOk = await awaitIdbfsSync(cdp, Math.min(3000, remainingMs()));
    if (!turn1SyncOk) {
      throw new Error('IDBFS sync timed out after reaching turn-1 checkpoint');
    }

    const finalState = turn1Poll.state || await readIdbfsState(cdp, remainingMs());
    resumeKey = finalState.keys.find((k) => /\/resume_[^/]+\.json$/.test(k)) || '';
    const resumeObj = resumeKey ? parseJsonSafe(finalState.jsonByKey[resumeKey]) : null;
    duelPhase = resumeObj?.match_state?.phase || '';
    duelTurn = Number(resumeObj?.match_state?.turn_number ?? 0);
    const kept = Boolean(resumeObj?.match_state?.players?.[0]?.mulligan_kept);

    if (!turn1Poll.matched) {
      throw new Error(
        `Mulligan KEEP did not reach active turn-1 checkpoint (kept=${kept}, phase="${duelPhase}", turn=${duelTurn})`
      );
    }

    inDuelTurn1 = true;
    record(
      'Campaign flow -> DuelState',
      true,
      `Title->Starter->Hub->Club->Duel, kept=true, phase=${duelPhase}, turn=${duelTurn}, save=${saveKey}, resume=${resumeKey}`
    );
  } catch (err) {
    record('Campaign flow -> DuelState', false, err?.message || String(err));
  }

  // 2. Touch-drag gesture validation (touch-action: none + Input.dispatchTouchEvent) inside DuelState.
  try {
    if (!inDuelTurn1) {
      throw new Error('Cannot validate touch-drag: campaign flow did not reach active turn-1 DuelState');
    }
    // Wait out the 1.6s post-mulligan toast before snapshotting the pre-drag baseline.
    await delay(1800);
    await waitFrames(cdp, 2, remainingMs());
    const preExceptions = runtimeExceptions.length;
    const preDragPng = await capturePng(cdp, remainingMs());
    await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const c = document.getElementById('canvas') || document.querySelector('canvas');
          const style = c ? getComputedStyle(c) : null;
          window.__mcE2eTouch = {
            touchAction: style ? style.touchAction : '',
            start: 0,
            move: 0,
            end: 0,
            cancel: 0,
            scrollBeforeX: window.scrollX,
            scrollBeforeY: window.scrollY,
            docScrollBeforeTop: document.documentElement.scrollTop
          };
          if (c) {
            const onStart = () => { window.__mcE2eTouch.start += 1; };
            const onMove = () => { window.__mcE2eTouch.move += 1; };
            const onEnd = () => { window.__mcE2eTouch.end += 1; };
            const onCancel = () => { window.__mcE2eTouch.cancel += 1; };
            c.addEventListener('touchstart', onStart, { passive: true });
            c.addEventListener('touchmove', onMove, { passive: true });
            c.addEventListener('touchend', onEnd, { passive: true });
            c.addEventListener('touchcancel', onCancel, { passive: true });
            window.__mcE2eTouchCleanup = () => {
              c.removeEventListener('touchstart', onStart);
              c.removeEventListener('touchmove', onMove);
              c.removeEventListener('touchend', onEnd);
              c.removeEventListener('touchcancel', onCancel);
            };
          }
        })()`,
        returnByValue: true,
      },
      remainingMs()
    );

    const dragStart = metrics.logicalToCss(
      metrics.duelHandCenterLogical.x,
      metrics.duelHandCenterLogical.y
    );
    const dragEnd = metrics.logicalToCss(
      metrics.duelDragTargetLogical.x,
      metrics.duelDragTargetLogical.y
    );
    await cdp.send('Input.dispatchTouchEvent', {
      type: 'touchStart',
      touchPoints: [{ x: dragStart.x, y: dragStart.y, id: 1 }],
    }, remainingMs());
    // Let Labrador's rAF Touch::poll() latch press_pos_ inside the hand card before moving.
    await waitFrames(cdp, 2, remainingMs());
    const dragSteps = 8;
    for (let i = 1; i <= dragSteps; i += 1) {
      const f = i / dragSteps;
      const mx = dragStart.x + (dragEnd.x - dragStart.x) * f;
      const my = dragStart.y + (dragEnd.y - dragStart.y) * f;
      await cdp.send('Input.dispatchTouchEvent', {
        type: 'touchMove',
        touchPoints: [{ x: mx, y: my, id: 1 }],
      }, remainingMs());
      await delay(20);
    }
    await waitFrames(cdp, 2, remainingMs());
    const midDragPng = await capturePng(cdp, remainingMs());
    await cdp.send('Input.dispatchTouchEvent', {
      type: 'touchEnd',
      touchPoints: [],
    }, remainingMs());
    await waitFrames(cdp, 3, remainingMs());

    const touchEval = await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const data = window.__mcE2eTouch || {};
          data.scrollAfterX = window.scrollX;
          data.scrollAfterY = window.scrollY;
          data.docScrollAfterTop = document.documentElement.scrollTop;
          if (typeof window.__mcE2eTouchCleanup === 'function') {
            window.__mcE2eTouchCleanup();
          }
          delete window.__mcE2eTouchCleanup;
          return data;
        })()`,
        returnByValue: true,
      },
      remainingMs()
    );
    const t = touchEval.result?.value || {};
    const postDragPng = await capturePng(cdp, remainingMs());
    const postDragStats = analyzePngBuffer(postDragPng.buffer);
    const midDragDiff = comparePngRegions(preDragPng.decoded, midDragPng.decoded, null);
    const postDragDiff = comparePngRegions(preDragPng.decoded, postDragPng.decoded, null);
    const newExceptions = runtimeExceptions.length - preExceptions;
    const dragDimMismatch = Boolean(midDragDiff.dimensionMismatch || postDragDiff.dimensionMismatch);
    const touchChanged = !dragDimMismatch && midDragDiff.diffRatio >= 0.01;
    const touchOk = !isCrashed() &&
      inDuelTurn1 &&
      t.touchAction === 'none' &&
      t.start >= 1 &&
      t.move >= 3 &&
      t.end >= 1 &&
      t.scrollAfterX === t.scrollBeforeX &&
      t.scrollAfterY === t.scrollBeforeY &&
      t.docScrollAfterTop === t.docScrollBeforeTop &&
      !postDragStats.isSolidOrBlank &&
      touchChanged &&
      newExceptions === 0;
    record(
      'Touch-drag & touch-action',
      touchOk,
      `touchAction="${t.touchAction}", events(start=${t.start},move=${t.move},end=${t.end},cancel=${t.cancel}), diff(mid=${(midDragDiff.diffRatio * 100).toFixed(1)}%,post=${(postDragDiff.diffRatio * 100).toFixed(1)}%${dragDimMismatch ? ',dimMismatch=true' : ''}), scrollDelta=(${(t.scrollAfterX || 0) - (t.scrollBeforeX || 0)},${(t.scrollAfterY || 0) - (t.scrollBeforeY || 0)}), blank=${postDragStats.isSolidOrBlank}, newExc=${newExceptions}`
    );
  } catch (err) {
    record('Touch-drag & touch-action', false, err?.message || String(err));
  }

  // 3. IndexedDB persistence & Page.reload Resume/Continue rendering.
  try {
    const preReloadSyncOk = await awaitIdbfsSync(cdp, Math.min(3500, remainingMs()));
    if (!preReloadSyncOk) {
      throw new Error('IDBFS sync timed out before reload verification');
    }
    const dbState = await readIdbfsState(cdp, remainingMs());
    const foundSaveKey = dbState.keys.find((k) => /\/save_[^/]+\.json$/.test(k)) || '';
    const foundResumeKey = dbState.keys.find((k) => /\/resume_[^/]+\.json$/.test(k)) || '';
    const saveJson = foundSaveKey ? parseJsonSafe(dbState.jsonByKey[foundSaveKey]) : null;
    const resumeJson = foundResumeKey ? parseJsonSafe(dbState.jsonByKey[foundResumeKey]) : null;

    if (dbState.error) {
      throw new Error(`IndexedDB error (${dbState.dbName}): ${dbState.error}`);
    }
    if (!dbState.dbName || !foundSaveKey || !foundResumeKey || !saveJson || !resumeJson) {
      throw new Error(
        `Missing valid IDBFS save/resume data (dbNames=[${dbState.dbNames.join(', ')}], db="${dbState.dbName}", keys=[${dbState.keys.join(', ')}])`
      );
    }

    await harvestCsp('before IDBFS reload');
    await waitForPageLoad(
      cdp,
      () => cdp.send('Page.reload', { ignoreCache: false }, remainingMs()),
      Math.min(12000, remainingMs())
    );
    const reloadStatus = await waitForStatusHidden(cdp, stepBudget(15000), remainingMs, isCrashed);
    if (!reloadStatus.hidden) {
      throw new Error(`Post-reload #status remained visible (${reloadStatus.className}): "${reloadStatus.text}"`);
    }
    await waitFrames(cdp, 6, remainingMs());
    await delay(300);

    const reloadedPng = await capturePng(cdp, remainingMs());
    const reloadedStats = analyzePngBuffer(reloadedPng.buffer);
    const resumeDiff = comparePngRegions(
      cleanTitlePng.decoded,
      reloadedPng.decoded,
      metrics.logicalRectToCss(TITLE_RESUME_BTN, metrics.midEh)
    );
    const discardDiff = comparePngRegions(
      cleanTitlePng.decoded,
      reloadedPng.decoded,
      metrics.logicalRectToCss(TITLE_RESUME_DISCARD_BTN, metrics.midEh)
    );
    const continueDiff = comparePngRegions(
      cleanTitlePng.decoded,
      reloadedPng.decoded,
      metrics.logicalRectToCss(TITLE_CONTINUE_BTN, metrics.eh)
    );

    const resumeBtnPt = metrics.logicalToCss(
      TITLE_RESUME_BTN.x + TITLE_RESUME_BTN.w * 0.5,
      TITLE_RESUME_BTN.y + TITLE_RESUME_BTN.h * 0.5 + metrics.midEh
    );
    await dispatchMouseTap(cdp, resumeBtnPt.x, resumeBtnPt.y, remainingMs());
    const resumedDuelTransition = await waitForRegionChange(
      cdp, reloadedPng.decoded, null, stepBudget(8000), remainingMs, 0.15
    );
    const resumedStats = resumedDuelTransition.png
      ? analyzePngBuffer(resumedDuelTransition.png.buffer)
      : { isSolidOrBlank: true };
    const reloadDimMismatch = Boolean(
      resumeDiff.dimensionMismatch ||
      discardDiff.dimensionMismatch ||
      continueDiff.dimensionMismatch ||
      resumedDuelTransition.dimensionMismatch
    );

    const dbOk = !reloadedStats.isSolidOrBlank &&
      !reloadDimMismatch &&
      resumeDiff.diffRatio >= 0.12 &&
      discardDiff.diffRatio >= 0.08 &&
      continueDiff.diffRatio >= 0.08 &&
      resumedDuelTransition.changed &&
      !resumedStats.isSolidOrBlank;
    record(
      'IDBFS reload Resume/Continue',
      dbOk,
      `db="${dbState.dbName}" [save v${saveJson.schema_version}, resume v${resumeJson.schema_version} ${resumeJson.match_state?.phase || '?'}], diff(resume=${(resumeDiff.diffRatio * 100).toFixed(1)}%, discard=${(discardDiff.diffRatio * 100).toFixed(1)}%, continue=${(continueDiff.diffRatio * 100).toFixed(1)}%, resumedDuel=${(resumedDuelTransition.diff.diffRatio * 100).toFixed(1)}%${reloadDimMismatch ? ', dimMismatch=true' : ''}), uniqueColors=${reloadedStats.uniqueColors}`
    );
  } catch (err) {
    record('IDBFS reload Resume/Continue', false, err?.message || String(err));
  }

  // 4. Offline PWA reload with sw.js active.
  let offlineEmulationEnabled = false;
  try {
    const swReady = await waitForSwState(cdp, true, stepBudget(12000), remainingMs);
    if (!swReady.supported || swReady.state !== 'activated' || !swReady.cacheName || swReady.missingPaths.length > 0) {
      throw new Error(
        `sw.js not ready for offline test (state="${swReady.state}", cache="${swReady.cacheName}", missing=[${swReady.missingPaths.join(', ')}])`
      );
    }

    setOfflinePhase(true);
    await cdp.send('Network.emulateNetworkConditions', {
      offline: true,
      latency: 0,
      downloadThroughput: -1,
      uploadThroughput: -1,
    }, remainingMs());
    offlineEmulationEnabled = true;
    await delay(100);

    await harvestCsp('before offline reload');
    await waitForPageLoad(
      cdp,
      () => cdp.send('Page.reload', { ignoreCache: false }, remainingMs()),
      Math.min(12000, remainingMs())
    );
    const offlineStatus = await waitForStatusHidden(cdp, stepBudget(15000), remainingMs, isCrashed);
    const offlineCanvas = await getCanvasMetrics(cdp, remainingMs());
    await waitFrames(cdp, 6, remainingMs());
    await delay(250);
    const offlinePng = await capturePng(cdp, remainingMs());
    const offlineStats = analyzePngBuffer(offlinePng.buffer);
    const offlineBadge = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: 'Boolean(window.__mcE2eSplash && window.__mcE2eSplash.sawOfflineBadgeVisible)',
        returnByValue: true,
      },
      remainingMs()
    )).result?.value === true;
    const offErrs = getOfflineStats();

    const offlineOk = !isCrashed() &&
      offlineStatus.exists &&
      offlineStatus.hidden &&
      offlineCanvas.exists &&
      offlineCanvas.width > 0 &&
      offlineCanvas.height > 0 &&
      !offlineStats.isSolidOrBlank &&
      offErrs.runtimeExceptions.length === 0 &&
      offErrs.consoleErrors.length === 0 &&
      offErrs.logErrors.length === 0 &&
      offErrs.failedEssentialRequests.length === 0 &&
      offErrs.serverBlockedRequests.length === 0 &&
      offErrs.swNonCacheResponses.length === 0 &&
      offErrs.swResponses >= 3;
    const offlineErrDetail = [
      `offlineExc=${offErrs.runtimeExceptions.length}`,
      `offlineConsoleErr=${offErrs.consoleErrors.length}`,
      `offlineLogErr=${offErrs.logErrors.length}` +
        (offErrs.logErrors.length > 0 ? ` [${offErrs.logErrors.slice(0, 2).join('; ')}]` : ''),
      `offlineEssentialNet=${offErrs.failedEssentialRequests.length}` +
        (offErrs.failedEssentialRequests.length > 0 ? ` [${offErrs.failedEssentialRequests.slice(0, 2).join('; ')}]` : ''),
      `offlineServerHits=${offErrs.serverBlockedRequests.length}` +
        (offErrs.serverBlockedRequests.length > 0 ? ` [${offErrs.serverBlockedRequests.slice(0, 4).join('; ')}]` : ''),
      `swUpdateBlocked=${offErrs.swUpdateChecks.length}`,
      `offlineSwNonCache=${offErrs.swNonCacheResponses.length}` +
        (offErrs.swNonCacheResponses.length > 0 ? ` [${offErrs.swNonCacheResponses.slice(0, 2).join('; ')}]` : ''),
    ].join(', ');
    record(
      'Offline PWA reload (sw.js)',
      offlineOk,
      `cache="${swReady.cacheName}" (${swReady.cachedPaths.length} entries), swServed=${offErrs.swResponses}, statusHidden=${offlineStatus.hidden}, offlineBadge=${offlineBadge}, ${offlineStats.width}x${offlineStats.height}, uniqueColors=${offlineStats.uniqueColors}, ${offlineErrDetail}`
    );
  } catch (err) {
    record('Offline PWA reload (sw.js)', false, err?.message || String(err));
  } finally {
    if (offlineEmulationEnabled) {
      try {
        await cdp.send('Network.emulateNetworkConditions', {
          offline: false,
          latency: 0,
          downloadThroughput: -1,
          uploadThroughput: -1,
        }, Math.min(5000, remainingMs()));
      } catch {
        // Ignore teardown error.
      }
    }
    setOfflinePhase(false);
  }

  // 5. Bridge modal (window.ManaClubBridge.requestPasteText / copyText), Copy/Paste buttons, keyboard isolation, and focus return.
  const modalActionIssues = [];
  let step5CleanupError = null;
  try {
    let openState = {};
    let typedState = {};
    let cancelBtnState = {};
    let escPasteState = {};
    let postCloseKeyState = {};
    let copyOpenState = {};
    let copyClosedByEscape = false;
    let copyActiveAfterEscape = '';
    const pastePayload = 'MC1:E2E_TEST_DECK_CODE';
    const copyPayload = 'MC1:E2E_COPY_FALLBACK';
    try {
      const bridgeSetup = await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const bridge = window.ManaClubBridge;
          const backdrop = document.getElementById('mc-modal-backdrop');
          const actions = document.getElementById('mc-modal-actions');
          const copyBtn = document.getElementById('mc-modal-copy');
          const pasteBtn = document.getElementById('mc-modal-paste');
          const textarea = document.getElementById('mc-modal-textarea');
          const submit = document.getElementById('mc-modal-submit');
          const cancel = document.getElementById('mc-modal-cancel');
          const canvas = document.getElementById('canvas');
          if (!bridge || typeof bridge.requestPasteText !== 'function' || typeof bridge.copyText !== 'function') {
            return { ok: false, reason: 'window.ManaClubBridge missing paste/copy methods' };
          }
          if (!backdrop || !actions || !copyBtn || !pasteBtn || !textarea || !submit || !cancel || !canvas) {
            return { ok: false, reason: 'Required modal, action button, or canvas DOM elements missing' };
          }
          window.__mcE2eStubClipboard = (methodName, impl) => {
            const clip = navigator.clipboard;
            if (!clip) return null;
            const ownDesc = Object.getOwnPropertyDescriptor(clip, methodName);
            const proto = Object.getPrototypeOf(clip);
            const protoDesc = proto ? Object.getOwnPropertyDescriptor(proto, methodName) : undefined;
            try {
              Object.defineProperty(clip, methodName, {
                configurable: true,
                writable: true,
                value: impl
              });
              return () => {
                try {
                  if (ownDesc) Object.defineProperty(clip, methodName, ownDesc);
                  else delete clip[methodName];
                } catch (_e) {}
              };
            } catch (_e) {
              if (proto && protoDesc && protoDesc.configurable) {
                Object.defineProperty(proto, methodName, {
                  configurable: true,
                  writable: true,
                  value: impl
                });
                return () => {
                  try {
                    Object.defineProperty(proto, methodName, protoDesc);
                  } catch (_e2) {}
                };
              }
              return null;
            }
          };
          window.__mcE2eCanvasKeys = [];
          window.__mcE2eWindowKeys = [];
          window.__mcE2eCanvasKeyListener = (event) => {
            window.__mcE2eCanvasKeys.push({ type: event.type, key: event.key, targetId: event.target && event.target.id });
          };
          window.__mcE2eWindowKeyListener = (event) => {
            window.__mcE2eWindowKeys.push({ type: event.type, key: event.key, targetId: event.target && event.target.id });
          };
          for (const evtName of ['keydown', 'keyup', 'keypress']) {
            canvas.addEventListener(evtName, window.__mcE2eCanvasKeyListener);
            window.addEventListener(evtName, window.__mcE2eWindowKeyListener);
          }
          window.__mcE2ePasteSubmitted = null;
          window.__mcE2ePasteCanceledFired = false;
          bridge.requestPasteText('Import Deck Code', '', (text) => {
            window.__mcE2ePasteSubmitted = text;
          });
          return {
            ok: true,
            copyInsideActions: actions.contains(copyBtn),
            pasteInsideActions: actions.contains(pasteBtn),
            copyType: copyBtn.type,
            pasteType: pasteBtn.type,
            copyLabel: (copyBtn.textContent || '').trim(),
            pasteLabel: (pasteBtn.textContent || '').trim()
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    );
    const setupVal = bridgeSetup.result?.value || {};
    if (!setupVal.ok) {
      throw new Error(setupVal.reason || 'Bridge setup failed');
    }
    if (!setupVal.copyInsideActions || !setupVal.pasteInsideActions) {
      modalActionIssues.push('Copy/Paste buttons not inside #mc-modal-actions');
    }
    if (setupVal.copyType !== 'button' || setupVal.pasteType !== 'button') {
      modalActionIssues.push(`button types copy="${setupVal.copyType}", paste="${setupVal.pasteType}"`);
    }
    if (setupVal.copyLabel !== 'Copy' || setupVal.pasteLabel !== 'Paste') {
      modalActionIssues.push(`button labels copy="${setupVal.copyLabel}", paste="${setupVal.pasteLabel}"`);
    }

    await delay(80);
    openState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const copyBtn = document.getElementById('mc-modal-copy');
          const pasteBtn = document.getElementById('mc-modal-paste');
          const copyRect = copyBtn.getBoundingClientRect();
          const pasteRect = pasteBtn.getBoundingClientRect();
          return {
            hidden: document.getElementById('mc-modal-backdrop').hidden,
            activeId: document.activeElement ? document.activeElement.id : '',
            maxLength: document.getElementById('mc-modal-textarea').maxLength,
            copyVisible: !copyBtn.hidden && getComputedStyle(copyBtn).display !== 'none' && copyRect.width > 0 && copyRect.height > 0,
            pasteVisible: !pasteBtn.hidden && getComputedStyle(pasteBtn).display !== 'none' && pasteRect.width > 0 && pasteRect.height > 0
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};
    if (!openState.copyVisible || !openState.pasteVisible) {
      modalActionIssues.push(`paste-mode visibility copy=${openState.copyVisible}, paste=${openState.pasteVisible}`);
    }

    await cdp.send('Input.insertText', { text: pastePayload.slice(0, -1) }, remainingMs());
    await dispatchKeyTap(cdp, { key: 'E', code: 'KeyE', text: 'E', vk: 69 }, remainingMs());
    await dispatchKeyTap(cdp, { key: 'ArrowDown', code: 'ArrowDown', vk: 40 }, remainingMs());
    await delay(40);

    const typedStateVal = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const val = document.getElementById('mc-modal-textarea').value;
          const leakedCanvasKeys = (window.__mcE2eCanvasKeys || []).length;
          const leakedWindowKeys = (window.__mcE2eWindowKeys || []).length;
          document.getElementById('mc-modal-submit').click();
          return {
            val,
            leakedCanvasKeys,
            leakedWindowKeys,
            hiddenAfterSubmit: document.getElementById('mc-modal-backdrop').hidden,
            activeAfterSubmit: document.activeElement ? document.activeElement.id : '',
            submitted: window.__mcE2ePasteSubmitted
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};
    typedState = typedStateVal;
    if (typedState.leakedCanvasKeys !== 0 || typedState.leakedWindowKeys !== 0) {
      modalActionIssues.push(`textarea focus leaked keys (canvas=${typedState.leakedCanvasKeys}, window=${typedState.leakedWindowKeys})`);
    }

    // Exercise synchronous DOM Copy/Paste buttons inside #mc-modal-actions + focus-on-button keyboard isolation.
    const saveExportPayload = '{"schema_version":7,"pack_id":"demo"}';
    await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          window.__mcE2ePasteCanceledFired = false;
          window.ManaClubBridge.requestPasteText('Import Save Backup', ${JSON.stringify(saveExportPayload)}, () => {
            window.__mcE2ePasteCanceledFired = true;
          });
        })()`,
        returnByValue: true,
      },
      remainingMs()
    );
    await waitFrames(cdp, 2, remainingMs());
    await delay(60);

    const btnCoords = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const copyBtn = document.getElementById('mc-modal-copy');
          const pasteBtn = document.getElementById('mc-modal-paste');
          copyBtn.scrollIntoView({ block: 'center' });
          pasteBtn.scrollIntoView({ block: 'center' });
          const cr = copyBtn.getBoundingClientRect();
          const pr = pasteBtn.getBoundingClientRect();
          return {
            copy: { x: cr.left + cr.width * 0.5, y: cr.top + cr.height * 0.5 },
            paste: { x: pr.left + pr.width * 0.5, y: pr.top + pr.height * 0.5 }
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};

    // Paste success via real tap on #mc-modal-paste.
    const pasteTargetText = 'MC1:CLIPBOARD_PASTE_OK';
    const pasteStubOk = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          if (typeof window.__mcE2eRestoreClip === 'function') window.__mcE2eRestoreClip();
          window.__mcE2eRestoreClip = window.__mcE2eStubClipboard('readText', () => Promise.resolve(${JSON.stringify(pasteTargetText)}));
          return Boolean(window.__mcE2eRestoreClip);
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value === true;
    if (pasteStubOk) {
      await dispatchMouseTap(cdp, btnCoords.paste.x, btnCoords.paste.y, remainingMs());
      await delay(50);
    }
    const pasteOkState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          if (typeof window.__mcE2eRestoreClip === 'function') { window.__mcE2eRestoreClip(); window.__mcE2eRestoreClip = null; }
          const toast = document.getElementById('mc-transfer-toast');
          return {
            val: document.getElementById('mc-modal-textarea').value,
            toastVisible: Boolean(toast && !toast.hidden),
            toastOk: Boolean(toast && toast.classList.contains('ok')),
            toastText: toast ? (toast.textContent || '').trim() : ''
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};
    if (!pasteStubOk) {
      modalActionIssues.push('could not stub navigator.clipboard.readText');
    } else if (pasteOkState.val !== pasteTargetText || !pasteOkState.toastVisible || !pasteOkState.toastOk) {
      modalActionIssues.push(`#mc-modal-paste success failed (${JSON.stringify(pasteOkState)})`);
    }

    // Paste oversize rejection (>8192 bytes) and blocked fallback.
    const pasteEdgeState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(async () => {
          const pasteBtn = document.getElementById('mc-modal-paste');
          const textarea = document.getElementById('mc-modal-textarea');
          const toast = document.getElementById('mc-transfer-toast');
          const hint = document.getElementById('mc-modal-hint');
          const beforeVal = textarea.value;
          let restore = window.__mcE2eStubClipboard('readText', () => Promise.resolve('A'.repeat(8193)));
          try {
            pasteBtn.click();
            await new Promise((r) => setTimeout(r, 30));
          } finally {
            if (restore) restore();
          }
          const oversizeKept = textarea.value === beforeVal;
          const oversizeToast = toast && !toast.hidden && !toast.classList.contains('ok') ? (toast.textContent || '').trim() : '';

          restore = window.__mcE2eStubClipboard('readText', () => Promise.reject(new Error('E2E paste blocked')));
          try {
            pasteBtn.click();
            await new Promise((r) => setTimeout(r, 30));
          } finally {
            if (restore) restore();
          }
          const fallbackHint = hint && !hint.hidden ? (hint.textContent || '').trim() : '';
          return { oversizeKept, oversizeToast, fallbackHint };
        })()`,
        awaitPromise: true,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};
    if (!pasteEdgeState.oversizeKept || !/too large/i.test(pasteEdgeState.oversizeToast || '')) {
      modalActionIssues.push(`#mc-modal-paste oversize check failed (${JSON.stringify(pasteEdgeState)})`);
    }
    if (!/clipboard blocked/i.test(pasteEdgeState.fallbackHint || '')) {
      modalActionIssues.push(`#mc-modal-paste fallback hint missing ("${pasteEdgeState.fallbackHint}")`);
    }

    // Copy success via real tap on #mc-modal-copy.
    const copyStubOk = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          window.__mcE2eCopiedText = null;
          window.__mcE2eRestoreClip = window.__mcE2eStubClipboard('writeText', (t) => {
            window.__mcE2eCopiedText = t;
            return Promise.resolve();
          });
          return Boolean(window.__mcE2eRestoreClip);
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value === true;
    if (copyStubOk) {
      await dispatchMouseTap(cdp, btnCoords.copy.x, btnCoords.copy.y, remainingMs());
      await delay(50);
    }
    const copyBtnOkState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          if (typeof window.__mcE2eRestoreClip === 'function') { window.__mcE2eRestoreClip(); window.__mcE2eRestoreClip = null; }
          const toast = document.getElementById('mc-transfer-toast');
          return {
            copied: window.__mcE2eCopiedText,
            expected: document.getElementById('mc-modal-textarea').value,
            toastVisible: Boolean(toast && !toast.hidden),
            toastOk: Boolean(toast && toast.classList.contains('ok'))
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};
    if (!copyStubOk) {
      modalActionIssues.push('could not stub navigator.clipboard.writeText');
    } else if (copyBtnOkState.copied !== copyBtnOkState.expected || !copyBtnOkState.toastVisible || !copyBtnOkState.toastOk) {
      modalActionIssues.push(`#mc-modal-copy success failed (${JSON.stringify(copyBtnOkState)})`);
    }

    // Copy blocked fallback + button-focus keyboard isolation (ArrowDown, KeyW must not reach canvas/window).
    const copyFallbackAndFocus = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(async () => {
          const copyBtn = document.getElementById('mc-modal-copy');
          const textarea = document.getElementById('mc-modal-textarea');
          const hint = document.getElementById('mc-modal-hint');
          const restore = window.__mcE2eStubClipboard('writeText', () => Promise.reject(new Error('E2E copy blocked')));
          try {
            copyBtn.click();
            await new Promise((r) => setTimeout(r, 30));
          } finally {
            if (restore) restore();
          }
          const selAll = textarea.selectionStart === 0 && textarea.selectionEnd === textarea.value.length;
          const fallbackHint = hint && !hint.hidden ? (hint.textContent || '').trim() : '';
          copyBtn.focus();
          window.__mcE2eCanvasKeys = [];
          window.__mcE2eWindowKeys = [];
          return {
            selAll,
            fallbackHint,
            focusedId: document.activeElement ? document.activeElement.id : ''
          };
        })()`,
        awaitPromise: true,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};
    if (!copyFallbackAndFocus.selAll || !/clipboard blocked/i.test(copyFallbackAndFocus.fallbackHint || '')) {
      modalActionIssues.push(`#mc-modal-copy fallback failed (${JSON.stringify(copyFallbackAndFocus)})`);
    }
    await dispatchKeyTap(cdp, { key: 'ArrowDown', code: 'ArrowDown', vk: 40 }, remainingMs());
    await dispatchKeyTap(cdp, { key: 'w', code: 'KeyW', text: 'w', vk: 87 }, remainingMs());
    await delay(40);
    const btnKeyIsolation = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => ({
          canvasKeys: (window.__mcE2eCanvasKeys || []).length,
          windowKeys: (window.__mcE2eWindowKeys || []).length
        }))()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};
    if (btnKeyIsolation.canvasKeys !== 0 || btnKeyIsolation.windowKeys !== 0) {
      modalActionIssues.push(`action-button focus leaked keys (canvas=${btnKeyIsolation.canvasKeys}, window=${btnKeyIsolation.windowKeys})`);
    }

    cancelBtnState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          document.getElementById('mc-modal-cancel').click();
          return {
            closedByCancelBtn: document.getElementById('mc-modal-backdrop').hidden === true,
            activeAfterCancelBtn: document.activeElement ? document.activeElement.id : '',
            cancelBtnFiredSubmit: Boolean(window.__mcE2ePasteCanceledFired)
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};

    // Test Escape cancel on requestPasteText.
    await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          window.ManaClubBridge.requestPasteText('Import Deck Code', 'MC1:CANCEL_CHECK', () => {
            window.__mcE2ePasteCanceledFired = true;
          });
        })()`,
        returnByValue: true,
      },
      remainingMs()
    );
    await delay(80);
    await dispatchKeyTap(cdp, { key: 'Escape', code: 'Escape', vk: 27 }, remainingMs());
    await delay(80);

    escPasteState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const backdrop = document.getElementById('mc-modal-backdrop');
          const closedByEscape = backdrop.hidden === true;
          const activeAfterEscape = document.activeElement ? document.activeElement.id : '';
          if (!closedByEscape) {
            document.getElementById('mc-modal-cancel').click();
          }
          window.__mcE2eCanvasKeys = [];
          window.__mcE2eWindowKeys = [];
          return {
            closedByEscape,
            activeAfterEscape,
            cancelCallbackFired: Boolean(window.__mcE2ePasteCanceledFired)
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};

    // Confirm keys are no longer swallowed after closing modal.
    await delay(40);
    await dispatchKeyTap(cdp, { key: 'ArrowDown', code: 'ArrowDown', vk: 40 }, remainingMs());
    await delay(40);
    postCloseKeyState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => ({
          activeId: document.activeElement ? document.activeElement.id : '',
          arrowKeys: (window.__mcE2eCanvasKeys || []).filter((k) => k.type === 'keydown' && k.key === 'ArrowDown' && k.targetId === 'canvas').length
        }))()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};

    // Exercise copyText fallback modal path (forcing clipboard rejection deterministically if configurable).
    copyOpenState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(async () => {
          const restore = window.__mcE2eStubClipboard('writeText', () => Promise.reject(new Error('E2E forced fallback')));
          try {
            window.ManaClubBridge.copyText(${JSON.stringify(copyPayload)});
            await new Promise((r) => setTimeout(r, 100));
            const backdrop = document.getElementById('mc-modal-backdrop');
            const textarea = document.getElementById('mc-modal-textarea');
            const copyBtn = document.getElementById('mc-modal-copy');
            const pasteBtn = document.getElementById('mc-modal-paste');
            return {
              opened: backdrop.hidden === false,
              readOnly: textarea.readOnly === true,
              val: textarea.value,
              copyVisible: !copyBtn.hidden && getComputedStyle(copyBtn).display !== 'none',
              pasteHidden: pasteBtn.hidden === true && getComputedStyle(pasteBtn).display === 'none',
              forcedFallback: Boolean(restore)
            };
          } finally {
            if (restore) restore();
          }
        })()`,
        awaitPromise: true,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};
    if (copyOpenState.opened && (!copyOpenState.copyVisible || !copyOpenState.pasteHidden)) {
      modalActionIssues.push(`read-only copy-modal button state wrong (copyVisible=${copyOpenState.copyVisible}, pasteHidden=${copyOpenState.pasteHidden})`);
    }

    if (copyOpenState.opened) {
      await dispatchKeyTap(cdp, { key: 'Escape', code: 'Escape', vk: 27 }, remainingMs());
      await delay(80);
      const copyAfter = (await cdp.send(
        'Runtime.evaluate',
        {
          expression: `(() => {
            const backdrop = document.getElementById('mc-modal-backdrop');
            const closed = backdrop.hidden === true;
            const activeId = document.activeElement ? document.activeElement.id : '';
            if (!closed) {
              document.getElementById('mc-modal-cancel').click();
            }
            return { closed, activeId };
          })()`,
          returnByValue: true,
        },
        remainingMs()
      )).result?.value || {};
      copyClosedByEscape = copyAfter.closed === true;
      copyActiveAfterEscape = copyAfter.activeId || '';
    }
    } finally {
      try {
        await cdp.send(
          'Runtime.evaluate',
          {
            expression: `(() => {
              if (typeof window.__mcE2eRestoreClip === 'function') {
                try { window.__mcE2eRestoreClip(); } catch (_e) {}
                window.__mcE2eRestoreClip = null;
              }
              const backdrop = document.getElementById('mc-modal-backdrop');
              const cancel = document.getElementById('mc-modal-cancel');
              if (backdrop && !backdrop.hidden && cancel) {
                cancel.click();
              }
              const canvas = document.getElementById('canvas');
              for (const evtName of ['keydown', 'keyup', 'keypress']) {
                if (canvas && window.__mcE2eCanvasKeyListener) {
                  canvas.removeEventListener(evtName, window.__mcE2eCanvasKeyListener);
                }
                if (window.__mcE2eWindowKeyListener) {
                  window.removeEventListener(evtName, window.__mcE2eWindowKeyListener);
                }
              }
              const toast = document.getElementById('mc-transfer-toast');
              if (toast && !toast.hidden) toast.click();
              delete window.__mcE2eCanvasKeyListener;
              delete window.__mcE2eWindowKeyListener;
              delete window.__mcE2eCanvasKeys;
              delete window.__mcE2eWindowKeys;
              delete window.__mcE2eStubClipboard;
              delete window.__mcE2eRestoreClip;
              delete window.__mcE2eCopiedText;
              delete window.__mcE2ePasteSubmitted;
              delete window.__mcE2ePasteCanceledFired;
            })()`,
            returnByValue: true,
          },
          Math.min(5000, remainingMs())
        );
      } catch (cleanupErr) {
        step5CleanupError = cleanupErr?.message || String(cleanupErr);
      }
    }

    const issues = [];
    if (step5CleanupError) {
      issues.push(`cleanup failed: ${step5CleanupError}`);
      modalActionIssues.push(`cleanup failed: ${step5CleanupError}`);
    }
    if (openState.hidden !== false) issues.push('paste modal did not open');
    if (openState.maxLength !== 8192) issues.push(`textarea maxLength=${openState.maxLength} (expected 8192)`);
    if (openState.activeId !== 'mc-modal-textarea') issues.push(`open focus="${openState.activeId}"`);
    if (typedState.val !== pastePayload) issues.push(`textarea mismatch="${typedState.val}"`);
    if (typedState.leakedCanvasKeys !== 0) issues.push(`keys leaked to canvas while open=${typedState.leakedCanvasKeys}`);
    if (typedState.leakedWindowKeys !== 0) issues.push(`keys leaked to window while open=${typedState.leakedWindowKeys}`);
    if (!typedState.hiddenAfterSubmit) issues.push('submit did not close modal');
    if (typedState.submitted !== pastePayload) issues.push(`callback got="${typedState.submitted}"`);
    if (typedState.activeAfterSubmit !== 'canvas') issues.push(`submit focus="${typedState.activeAfterSubmit}"`);
    if (!cancelBtnState.closedByCancelBtn || cancelBtnState.cancelBtnFiredSubmit || cancelBtnState.activeAfterCancelBtn !== 'canvas') {
      issues.push(`cancel button check failed (${JSON.stringify(cancelBtnState)})`);
    }
    if (!escPasteState.closedByEscape) issues.push('Escape did not close paste modal');
    if (escPasteState.cancelCallbackFired) issues.push('Escape fired submit callback');
    if (escPasteState.activeAfterEscape !== 'canvas') issues.push(`paste Escape focus="${escPasteState.activeAfterEscape}"`);
    if (!(postCloseKeyState.arrowKeys >= 1)) issues.push('ArrowDown did not reach #canvas after close');
    if (!copyOpenState.opened || !copyOpenState.readOnly || copyOpenState.val !== copyPayload) {
      issues.push(`copy fallback mismatch (opened=${copyOpenState.opened}, readOnly=${copyOpenState.readOnly}, val="${copyOpenState.val}")`);
    } else if (!copyClosedByEscape || copyActiveAfterEscape !== 'canvas') {
      issues.push(`copy Escape failed (closed=${copyClosedByEscape}, focus="${copyActiveAfterEscape}")`);
    }

    record(
      'Bridge modal (paste/copy/focus)',
      issues.length === 0,
      issues.length === 0
        ? `submit MC1 ok, Escape closed paste+copy, focus->canvas, ArrowDown->canvas (${postCloseKeyState.arrowKeys})`
        : issues.join('; ')
    );
    record(
      'Modal Copy/Paste & key isolation',
      modalActionIssues.length === 0,
      modalActionIssues.length === 0
        ? '#mc-modal-actions Copy/Paste ok (paste+oversize+fallback, copy+fallback), 0 leaked keys (textarea+btn)'
        : modalActionIssues.join('; ')
    );
  } catch (err) {
    const errMsg = err?.message || String(err);
    const detail = step5CleanupError ? `${errMsg}; cleanup failed: ${step5CleanupError}` : errMsg;
    record('Bridge modal (paste/copy/focus)', false, detail);
    record('Modal Copy/Paste & key isolation', false, detail);
  }

  // 5b. Visually hidden .sr-only ARIA live regions & ManaClubBridge.announce normalization/dedup.
  try {
    const ariaResult = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const polite = document.getElementById('mc-aria-polite');
          const assertive = document.getElementById('mc-aria-assertive');
          const mainEl = document.querySelector('main');
          const backdrop = document.getElementById('mc-modal-backdrop');
          const bridge = window.ManaClubBridge;
          if (!polite || !assertive) {
            return { ok: false, reason: 'missing #mc-aria-polite or #mc-aria-assertive' };
          }
          const describe = (el) => {
            const st = getComputedStyle(el);
            return {
              hasSrOnly: el.classList.contains('sr-only'),
              role: el.getAttribute('role') || '',
              ariaLive: el.getAttribute('aria-live') || '',
              ariaAtomic: el.getAttribute('aria-atomic') || '',
              outsideMain: Boolean(!mainEl || !mainEl.contains(el)),
              outsideModal: Boolean(!backdrop || !backdrop.contains(el)),
              position: st.position,
              width: st.width,
              height: st.height,
              overflow: st.overflow,
              pointerEvents: st.pointerEvents,
              clipPath: st.clipPath || ''
            };
          };
          const politeMeta = describe(polite);
          const assertiveMeta = describe(assertive);
          const hasAnnounce = Boolean(bridge && typeof bridge.announce === 'function');
          let politeAccepted = false;
          let politeRepeatSuppressed = false;
          let assertiveAccepted = false;
          let politeText = '';
          let assertiveText = '';
          const prevPolite = polite.textContent;
          const prevAssertive = assertive.textContent;
          try {
            if (hasAnnounce) {
              politeAccepted = bridge.announce('  Turn\\n1\\tMain  Phase  ', false);
              politeText = polite.textContent || '';
              politeRepeatSuppressed = bridge.announce('Turn 1 Main Phase', false) === false;
              assertiveAccepted = bridge.announce('Turn 1 Main Phase', true);
              assertiveText = assertive.textContent || '';
            }
          } finally {
            polite.textContent = prevPolite;
            assertive.textContent = prevAssertive;
          }
          return {
            ok: true,
            politeMeta,
            assertiveMeta,
            hasAnnounce,
            politeAccepted,
            politeRepeatSuppressed,
            assertiveAccepted,
            politeText,
            assertiveText
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || { ok: false, reason: 'no evaluation result' };

    const issues = [];
    if (!ariaResult.ok) {
      issues.push(ariaResult.reason || 'ARIA probe failed');
    } else {
      const checkRegion = (label, meta, expectedRole, expectedLive) => {
        if (!meta.hasSrOnly) issues.push(`${label} missing .sr-only class`);
        if (meta.role !== expectedRole) issues.push(`${label} role="${meta.role}" (expected "${expectedRole}")`);
        if (meta.ariaLive !== expectedLive) issues.push(`${label} aria-live="${meta.ariaLive}" (expected "${expectedLive}")`);
        if (meta.ariaAtomic !== 'true') issues.push(`${label} aria-atomic="${meta.ariaAtomic}" (expected "true")`);
        if (!meta.outsideMain) issues.push(`${label} must sit outside <main>`);
        if (!meta.outsideModal) issues.push(`${label} must sit outside #mc-modal-backdrop`);
        if (meta.position !== 'absolute') issues.push(`${label} position="${meta.position}"`);
        if (meta.width !== '1px' || meta.height !== '1px') issues.push(`${label} size=${meta.width}x${meta.height}`);
        if (meta.overflow !== 'hidden') issues.push(`${label} overflow="${meta.overflow}"`);
        if (meta.pointerEvents !== 'none') issues.push(`${label} pointer-events="${meta.pointerEvents}"`);
      };
      checkRegion('#mc-aria-polite', ariaResult.politeMeta, 'status', 'polite');
      checkRegion('#mc-aria-assertive', ariaResult.assertiveMeta, 'alert', 'assertive');
      if (!ariaResult.hasAnnounce) {
        issues.push('window.ManaClubBridge.announce missing');
      } else {
        if (!ariaResult.politeAccepted || ariaResult.politeText !== 'Turn 1 Main Phase') {
          issues.push(`polite announce mismatch (accepted=${ariaResult.politeAccepted}, text="${ariaResult.politeText}")`);
        }
        if (!ariaResult.politeRepeatSuppressed) {
          issues.push('polite repeat within 250ms was not suppressed');
        }
        if (!ariaResult.assertiveAccepted || ariaResult.assertiveText !== 'Turn 1 Main Phase') {
          issues.push(`assertive independence failed (accepted=${ariaResult.assertiveAccepted}, text="${ariaResult.assertiveText}")`);
        }
      }
    }

    record(
      'ARIA live regions (.sr-only)',
      issues.length === 0,
      issues.length === 0
        ? 'polite(role=status) + assertive(role=alert) .sr-only outside <main>/modal, announce normalized & deduped'
        : issues.join('; ')
    );
  } catch (err) {
    record('ARIA live regions (.sr-only)', false, err?.message || String(err));
  }

  // 5c. #mc-modal keyboard focus trap (Tab / Shift+Tab wrap, focusin recovery, aria-hidden, Escape -> #canvas).
  let trapCleanupError = null;
  try {
    const trapIssues = [];
    try {
      const openPaste = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const modal = document.getElementById('mc-modal');
          const backdrop = document.getElementById('mc-modal-backdrop');
          const mainEl = document.querySelector('main');
          const canvas = document.getElementById('canvas');
          const textarea = document.getElementById('mc-modal-textarea');
          if (!modal || !backdrop || !mainEl || !canvas || !textarea) {
            return { ok: false, reason: 'missing modal/main/canvas/textarea' };
          }
          window.__mcE2eTrapCanvasKeys = [];
          window.__mcE2eTrapWindowKeys = [];
          window.__mcE2eTrapCanvasFn = (ev) => {
            window.__mcE2eTrapCanvasKeys.push({ type: ev.type, key: ev.key });
          };
          window.__mcE2eTrapWindowFn = (ev) => {
            window.__mcE2eTrapWindowKeys.push({ type: ev.type, key: ev.key });
          };
          for (const evtName of ['keydown', 'keyup', 'keypress']) {
            canvas.addEventListener(evtName, window.__mcE2eTrapCanvasFn);
            window.addEventListener(evtName, window.__mcE2eTrapWindowFn);
          }
          window.ManaClubBridge.requestPasteText('Focus Trap Probe', 'MC1:TRAP', () => {});
          return {
            ok: true,
            modalTabIndex: modal.getAttribute('tabindex'),
            modalRole: modal.getAttribute('role'),
            ariaModal: modal.getAttribute('aria-modal')
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || { ok: false, reason: 'no evaluation result' };

    if (!openPaste.ok) {
      throw new Error(openPaste.reason || 'focus trap setup failed');
    }
    await delay(80);

    const readFocus = async () => (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const modal = document.getElementById('mc-modal');
          const mainEl = document.querySelector('main');
          const backdrop = document.getElementById('mc-modal-backdrop');
          const textarea = document.getElementById('mc-modal-textarea');
          const active = document.activeElement;
          return {
            activeId: active ? (active.id || active.tagName.toLowerCase()) : '',
            insideModal: Boolean(modal && active && modal.contains(active)),
            mainAriaHidden: mainEl ? mainEl.getAttribute('aria-hidden') : null,
            modalHidden: Boolean(backdrop && backdrop.hidden),
            describedBy: textarea ? textarea.getAttribute('aria-describedby') : null
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};

    if (openPaste.modalTabIndex !== '-1' || openPaste.modalRole !== 'dialog' || openPaste.ariaModal !== 'true') {
      trapIssues.push(`#mc-modal attrs invalid (${JSON.stringify(openPaste)})`);
    }

    const startState = await readFocus();
    if (startState.modalHidden || startState.activeId !== 'mc-modal-textarea' || !startState.insideModal) {
      trapIssues.push(`paste initial focus invalid (${JSON.stringify(startState)})`);
    }
    if (startState.mainAriaHidden !== 'true') {
      trapIssues.push(`<main> aria-hidden="${startState.mainAriaHidden}" while modal open`);
    }
    if (startState.describedBy !== 'mc-modal-hint') {
      trapIssues.push(`textarea aria-describedby="${startState.describedBy}" (expected "mc-modal-hint")`);
    }

    const expectedPasteOrder = [
      'mc-modal-copy',
      'mc-modal-paste',
      'mc-modal-cancel',
      'mc-modal-submit',
      'mc-modal-textarea',
    ];
    for (const expectedId of expectedPasteOrder) {
      await dispatchKeyTap(cdp, { key: 'Tab', code: 'Tab', vk: 9 }, remainingMs());
      await delay(30);
      const snap = await readFocus();
      if (!snap.insideModal || snap.activeId !== expectedId) {
        trapIssues.push(`Tab expected "${expectedId}", got "${snap.activeId}" (inside=${snap.insideModal})`);
        break;
      }
    }

    // Shift+Tab from textarea wraps backward to submit, then cancel.
    await dispatchKeyTap(cdp, { key: 'Tab', code: 'Tab', vk: 9, modifiers: 8 }, remainingMs());
    await delay(30);
    const shiftWrap = await readFocus();
    if (!shiftWrap.insideModal || shiftWrap.activeId !== 'mc-modal-submit') {
      trapIssues.push(`Shift+Tab wrap expected "mc-modal-submit", got "${shiftWrap.activeId}" (inside=${shiftWrap.insideModal})`);
    }
    await dispatchKeyTap(cdp, { key: 'Tab', code: 'Tab', vk: 9, modifiers: 8 }, remainingMs());
    await delay(30);
    const shiftPrev = await readFocus();
    if (!shiftPrev.insideModal || shiftPrev.activeId !== 'mc-modal-cancel') {
      trapIssues.push(`Shift+Tab prev expected "mc-modal-cancel", got "${shiftPrev.activeId}" (inside=${shiftPrev.insideModal})`);
    }

    // Escape attempt via programmatic focus(#canvas) must be pulled back into #mc-modal.
    const recovery = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const canvas = document.getElementById('canvas');
          const modal = document.getElementById('mc-modal');
          canvas.focus();
          return {
            activeId: document.activeElement ? document.activeElement.id : '',
            insideModal: Boolean(modal && modal.contains(document.activeElement))
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};
    if (!recovery.insideModal) {
      trapIssues.push(`focusin trap failed to recover focus (got "${recovery.activeId}")`);
    }

    // Check zero leaked Tab/Shift+Tab/Escape keydowns while modal is open (Escape keyUp fires on #canvas after close).
    const leakedBeforeEsc = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => ({
          canvas: (window.__mcE2eTrapCanvasKeys || []).length,
          window: (window.__mcE2eTrapWindowKeys || []).length
        }))()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};
    if (leakedBeforeEsc.canvas !== 0 || leakedBeforeEsc.window !== 0) {
      trapIssues.push(`paste focus-trap leaked keys (canvas=${leakedBeforeEsc.canvas}, window=${leakedBeforeEsc.window})`);
    }

    // Escape closes modal, clears aria-hidden on <main>, and returns focus to #canvas.
    await dispatchKeyTap(cdp, { key: 'Escape', code: 'Escape', vk: 27 }, remainingMs());
    await delay(60);
    const afterPasteClose = await readFocus();
    if (!afterPasteClose.modalHidden) {
      trapIssues.push('Escape did not close paste modal during focus-trap check');
    }
    if (afterPasteClose.mainAriaHidden !== null) {
      trapIssues.push(`<main> aria-hidden="${afterPasteClose.mainAriaHidden}" after close`);
    }
    if (afterPasteClose.activeId !== 'canvas') {
      trapIssues.push(`focus after Escape="${afterPasteClose.activeId}" (expected "canvas")`);
    }

    // Read-only mode must skip hidden #mc-modal-paste and still wrap Tab back to textarea.
    const roOpened = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(async () => {
          window.__mcE2eTrapCanvasKeys = [];
          window.__mcE2eTrapWindowKeys = [];
          const clip = navigator.clipboard;
          const ownDesc = clip ? Object.getOwnPropertyDescriptor(clip, 'writeText') : undefined;
          const proto = clip ? Object.getPrototypeOf(clip) : null;
          const protoDesc = proto ? Object.getOwnPropertyDescriptor(proto, 'writeText') : undefined;
          let restore = null;
          if (clip) {
            try {
              Object.defineProperty(clip, 'writeText', {
                configurable: true,
                writable: true,
                value: () => Promise.reject(new Error('trap ro fallback'))
              });
              restore = () => {
                try {
                  if (ownDesc) Object.defineProperty(clip, 'writeText', ownDesc);
                  else delete clip.writeText;
                } catch (_e) {}
              };
            } catch (_e) {
              if (proto && protoDesc && protoDesc.configurable) {
                Object.defineProperty(proto, 'writeText', {
                  configurable: true,
                  writable: true,
                  value: () => Promise.reject(new Error('trap ro fallback'))
                });
                restore = () => {
                  try { Object.defineProperty(proto, 'writeText', protoDesc); } catch (_e2) {}
                };
              }
            }
          }
          try {
            window.ManaClubBridge.copyText('MC1:RO_TRAP');
            await new Promise((r) => setTimeout(r, 100));
            const backdrop = document.getElementById('mc-modal-backdrop');
            return Boolean(backdrop && !backdrop.hidden);
          } finally {
            if (restore) restore();
          }
        })()`,
        awaitPromise: true,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value === true;
    if (!roOpened) {
      trapIssues.push('read-only copy fallback modal failed to open');
    } else {
      const expectedRoOrder = [
        'mc-modal-copy',
        'mc-modal-cancel',
        'mc-modal-submit',
        'mc-modal-textarea',
      ];
      for (const expectedId of expectedRoOrder) {
        await dispatchKeyTap(cdp, { key: 'Tab', code: 'Tab', vk: 9 }, remainingMs());
        await delay(30);
        const snap = await readFocus();
        if (!snap.insideModal || snap.activeId !== expectedId) {
          trapIssues.push(`RO Tab expected "${expectedId}", got "${snap.activeId}" (inside=${snap.insideModal})`);
          break;
        }
      }
      const leakedRo = (await cdp.send(
        'Runtime.evaluate',
        {
          expression: `(() => ({
            canvas: (window.__mcE2eTrapCanvasKeys || []).length,
            window: (window.__mcE2eTrapWindowKeys || []).length
          }))()`,
          returnByValue: true,
        },
        remainingMs()
      )).result?.value || {};
      if (leakedRo.canvas !== 0 || leakedRo.window !== 0) {
        trapIssues.push(`RO focus-trap leaked keys (canvas=${leakedRo.canvas}, window=${leakedRo.window})`);
      }
      await dispatchKeyTap(cdp, { key: 'Escape', code: 'Escape', vk: 27 }, remainingMs());
      await delay(60);
      const afterRoClose = await readFocus();
      if (!afterRoClose.modalHidden || afterRoClose.activeId !== 'canvas' || afterRoClose.mainAriaHidden !== null) {
        trapIssues.push(`RO close state invalid (${JSON.stringify(afterRoClose)})`);
      }
    }

    const leaked = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => ({
          leakedKeydowns: (window.__mcE2eTrapCanvasKeys || []).filter((k) => k.type === 'keydown').length +
            (window.__mcE2eTrapWindowKeys || []).filter((k) => k.type === 'keydown').length
        }))()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};
    if (leaked.leakedKeydowns !== 0) {
      trapIssues.push(`focus-trap leaked keydowns=${leaked.leakedKeydowns}`);
    }
    } finally {
      try {
        await cdp.send(
          'Runtime.evaluate',
          {
            expression: `(() => {
              const canvas = document.getElementById('canvas');
              for (const evtName of ['keydown', 'keyup', 'keypress']) {
                if (canvas && window.__mcE2eTrapCanvasFn) {
                  canvas.removeEventListener(evtName, window.__mcE2eTrapCanvasFn);
                }
                if (window.__mcE2eTrapWindowFn) {
                  window.removeEventListener(evtName, window.__mcE2eTrapWindowFn);
                }
              }
              delete window.__mcE2eTrapCanvasFn;
              delete window.__mcE2eTrapWindowFn;
              delete window.__mcE2eTrapCanvasKeys;
              delete window.__mcE2eTrapWindowKeys;
              const backdrop = document.getElementById('mc-modal-backdrop');
              const cancel = document.getElementById('mc-modal-cancel');
              if (backdrop && !backdrop.hidden && cancel) {
                cancel.click();
              }
            })()`,
            returnByValue: true,
          },
          Math.min(5000, remainingMs())
        );
      } catch (cleanupErr) {
        trapCleanupError = cleanupErr?.message || String(cleanupErr);
      }
    }
    if (trapCleanupError) {
      trapIssues.push(`cleanup failed: ${trapCleanupError}`);
    }

    record(
      'Modal focus trap (Tab/Shift+Tab)',
      trapIssues.length === 0,
      trapIssues.length === 0
        ? 'paste+RO Tab/Shift+Tab wrap ok, focusin recovery ok, aria-hidden toggled, Escape->#canvas, 0 leaked keys'
        : trapIssues.join('; ')
    );
  } catch (err) {
    const errMsg = err?.message || String(err);
    record(
      'Modal focus trap (Tab/Shift+Tab)',
      false,
      trapCleanupError ? `${errMsg}; cleanup failed: ${trapCleanupError}` : errMsg
    );
  }

  // 6. Landscape 844x390 #mc-rotate-overlay appearance & "Continue Anyway" dismissal.
  let landscapeApplied = false;
  try {
    const portraitOverlay = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          try { window.sessionStorage.removeItem('manaclub_rotate_dismissed'); } catch (_e) {}
          const el = document.getElementById('mc-rotate-overlay');
          if (!el) return { exists: false, display: '' };
          el.classList.remove('dismissed');
          el.hidden = false;
          return { exists: true, display: getComputedStyle(el).display };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || { exists: false, display: '' };

    await cdp.send('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 }, remainingMs());
    await cdp.send('Emulation.setDeviceMetricsOverride', LANDSCAPE_VIEWPORT, remainingMs());
    landscapeApplied = true;
    await waitFrames(cdp, 3, remainingMs());
    await delay(100);

    const landscapeState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const el = document.getElementById('mc-rotate-overlay');
          const btn = document.getElementById('mc-rotate-dismiss');
          const canvas = document.getElementById('canvas');
          const elRect = el ? el.getBoundingClientRect() : null;
          const btnRect = btn ? btn.getBoundingClientRect() : null;
          window.__mcE2eRotateKeys = 0;
          window.__mcE2eRotateKeyListener = () => { window.__mcE2eRotateKeys += 1; };
          if (canvas) canvas.addEventListener('keydown', window.__mcE2eRotateKeyListener);
          window.addEventListener('keydown', window.__mcE2eRotateKeyListener);
          if (btn) btn.focus();
          return {
            innerWidth: window.innerWidth,
            innerHeight: window.innerHeight,
            isLandscape: matchMedia('(orientation: landscape)').matches,
            isCoarse: matchMedia('(pointer: coarse)').matches,
            exists: Boolean(el),
            hidden: Boolean(el && el.hidden),
            dismissed: Boolean(el && el.classList.contains('dismissed')),
            display: el ? getComputedStyle(el).display : '',
            rect: elRect ? { w: Math.round(elRect.width), h: Math.round(elRect.height) } : null,
            btnExists: Boolean(btn),
            btnLabel: btn ? (btn.textContent || '').trim() : '',
            btnRect: btnRect ? {
              x: btnRect.left + btnRect.width * 0.5,
              y: btnRect.top + btnRect.height * 0.5,
              w: Math.round(btnRect.width),
              h: Math.round(btnRect.height)
            } : null
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};

    await dispatchKeyTap(cdp, { key: 'ArrowDown', code: 'ArrowDown', vk: 40 }, remainingMs());
    await delay(30);
    const rotateLeakedKeys = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const count = window.__mcE2eRotateKeys || 0;
          const canvas = document.getElementById('canvas');
          if (canvas && window.__mcE2eRotateKeyListener) canvas.removeEventListener('keydown', window.__mcE2eRotateKeyListener);
          if (window.__mcE2eRotateKeyListener) window.removeEventListener('keydown', window.__mcE2eRotateKeyListener);
          delete window.__mcE2eRotateKeyListener;
          delete window.__mcE2eRotateKeys;
          return count;
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value ?? -1;

    let afterDismiss = { hidden: false, dismissed: false, display: '', sessionFlag: '', activeId: '' };
    if (landscapeState.btnExists && landscapeState.btnRect && landscapeState.btnRect.w > 0 && landscapeState.btnRect.h > 0) {
      await dispatchMouseTap(cdp, landscapeState.btnRect.x, landscapeState.btnRect.y, remainingMs());
      await waitFrames(cdp, 2, remainingMs());
      await delay(60);
      afterDismiss = (await cdp.send(
        'Runtime.evaluate',
        {
          expression: `(() => {
            const el = document.getElementById('mc-rotate-overlay');
            let sessionFlag = '';
            try { sessionFlag = window.sessionStorage.getItem('manaclub_rotate_dismissed') || ''; } catch (_e) {}
            return {
              hidden: Boolean(el && el.hidden),
              dismissed: Boolean(el && el.classList.contains('dismissed')),
              display: el ? getComputedStyle(el).display : '',
              sessionFlag,
              activeId: document.activeElement ? document.activeElement.id : ''
            };
          })()`,
          returnByValue: true,
        },
        remainingMs()
      )).result?.value || afterDismiss;
    }

    const issues = [];
    if (!portraitOverlay.exists) issues.push('#mc-rotate-overlay missing');
    else if (portraitOverlay.display !== 'none') issues.push(`visible in portrait (display="${portraitOverlay.display}")`);
    if (!landscapeState.isLandscape || !landscapeState.isCoarse) {
      issues.push(`media query mismatch (landscape=${landscapeState.isLandscape}, coarse=${landscapeState.isCoarse})`);
    }
    if (landscapeState.hidden || landscapeState.dismissed || landscapeState.display !== 'flex') {
      issues.push(`overlay not shown at 844x390 (hidden=${landscapeState.hidden}, dismissed=${landscapeState.dismissed}, display="${landscapeState.display}")`);
    }
    if (!landscapeState.rect || landscapeState.rect.w < 800 || landscapeState.rect.h < 350) {
      issues.push(`overlay rect=${JSON.stringify(landscapeState.rect)}`);
    }
    if (landscapeState.btnLabel !== 'Continue Anyway') {
      issues.push(`dismiss button label="${landscapeState.btnLabel}"`);
    }
    if (rotateLeakedKeys !== 0) {
      issues.push(`overlay leaked keydown=${rotateLeakedKeys}`);
    }
    if (!afterDismiss.hidden || !afterDismiss.dismissed || afterDismiss.display !== 'none') {
      issues.push(`Continue Anyway did not dismiss (hidden=${afterDismiss.hidden}, dismissed=${afterDismiss.dismissed}, display="${afterDismiss.display}")`);
    }
    if (afterDismiss.sessionFlag !== '1') {
      issues.push(`sessionStorage flag="${afterDismiss.sessionFlag}"`);
    }
    if (afterDismiss.activeId !== 'canvas') {
      issues.push(`post-dismiss focus="${afterDismiss.activeId}"`);
    }

    record(
      'Landscape rotate overlay (844x390)',
      issues.length === 0,
      issues.length === 0
        ? `portrait=none, 844x390=${landscapeState.display} (${landscapeState.rect.w}x${landscapeState.rect.h}), "Continue Anyway" dismissed, sessionStorage=1, focus->canvas`
        : issues.join('; ')
    );
  } catch (err) {
    record('Landscape rotate overlay (844x390)', false, err?.message || String(err));
  } finally {
    if (landscapeApplied) {
      try {
        await cdp.send('Emulation.setDeviceMetricsOverride', {
          ...VIEWPORT,
          screenOrientation: PORTRAIT_ORIENTATION,
        }, Math.min(5000, remainingMs()));
        await cdp.send('Emulation.setTouchEmulationEnabled', { enabled: false }, Math.min(5000, remainingMs()));
        await waitFrames(cdp, 2, Math.min(5000, remainingMs()));
      } catch {
        // Ignore viewport teardown errors.
      }
    }
  }

  // 7. #mc-sw-toast safe placement (must stay in top safe zone clear of bottom PASS/CTRL thumb zone).
  try {
    const bottomBarCss = metrics.logicalRectToCss(metrics.duelBottomBarLogical);
    const ctrlBtnCss = metrics.logicalRectToCss(metrics.duelCtrlBtnLogical);
    const passBtnCss = metrics.logicalRectToCss(metrics.duelPassBtnLogical);

    const toastState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const toast = document.getElementById('mc-sw-toast');
          const notices = document.getElementById('mc-top-notices');
          const canvas = document.getElementById('canvas');
          if (!toast || !notices || !canvas) {
            return { ok: false, reason: 'missing #mc-sw-toast, #mc-top-notices, or #canvas' };
          }
          const prevHidden = toast.hidden;
          const prevDisabled = toast.disabled;
          const prevText = toast.textContent;
          try {
            toast.disabled = false;
            if (!toast.textContent || !toast.textContent.trim()) {
              toast.textContent = 'Update available — Tap to reload';
            }
            toast.hidden = false;
            const tr = toast.getBoundingClientRect();
            const toastStyle = getComputedStyle(toast);
            const noticesStyle = getComputedStyle(notices);
            const hitAt = (rect) => {
              const el = document.elementFromPoint(rect.x + rect.width * 0.5, rect.y + rect.height * 0.5);
              return el ? { id: el.id || '', tag: el.tagName.toLowerCase(), inNotices: notices.contains(el), isToast: el === toast || toast.contains(el) } : null;
            };
            return {
              ok: true,
              insideNotices: notices.contains(toast),
              innerWidth: window.innerWidth,
              innerHeight: window.innerHeight,
              toastRect: { x: tr.left, y: tr.top, width: tr.width, height: tr.height, bottom: tr.bottom, right: tr.right },
              toastDisplay: toastStyle.display,
              toastVisibility: toastStyle.visibility,
              toastPointerEvents: toastStyle.pointerEvents,
              noticesPointerEvents: noticesStyle.pointerEvents,
              toastCenterHit: hitAt({ x: tr.left, y: tr.top, width: tr.width, height: tr.height }),
              ctrlCenterHit: hitAt(${JSON.stringify(ctrlBtnCss)}),
              passCenterHit: hitAt(${JSON.stringify(passBtnCss)})
            };
          } finally {
            toast.hidden = prevHidden;
            toast.disabled = prevDisabled;
            toast.textContent = prevText;
          }
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || { ok: false, reason: 'no evaluation result' };

    const issues = [];
    if (!toastState.ok) {
      issues.push(toastState.reason || 'toast probe failed');
    } else {
      const tr = toastState.toastRect;
      if (!toastState.insideNotices) issues.push('#mc-sw-toast not inside #mc-top-notices');
      if (toastState.toastDisplay === 'none' || toastState.toastVisibility === 'hidden') {
        issues.push(`toast hidden style (display="${toastState.toastDisplay}", visibility="${toastState.toastVisibility}")`);
      }
      if (tr.width <= 0 || tr.height <= 0) {
        issues.push(`toast empty rect (${Math.round(tr.width)}x${Math.round(tr.height)})`);
      }
      if (tr.x < 0 || tr.y < 0 || tr.right > toastState.innerWidth || tr.bottom > toastState.innerHeight) {
        issues.push(`toast outside viewport ${JSON.stringify(tr)} vs ${toastState.innerWidth}x${toastState.innerHeight}`);
      }
      if (tr.bottom > toastState.innerHeight * 0.25) {
        issues.push(`toast bottom=${Math.round(tr.bottom)}px exceeds top quarter (${Math.round(toastState.innerHeight * 0.25)}px)`);
      }
      if (rectsOverlap(tr, bottomBarCss) || tr.bottom >= bottomBarCss.y) {
        issues.push(`toast bottom=${Math.round(tr.bottom)}px overlaps bottom bar y=${Math.round(bottomBarCss.y)}px`);
      }
      if (rectsOverlap(tr, ctrlBtnCss)) {
        issues.push(`toast overlaps CTRL rect ${JSON.stringify(ctrlBtnCss)}`);
      }
      if (rectsOverlap(tr, passBtnCss)) {
        issues.push(`toast overlaps PASS rect ${JSON.stringify(passBtnCss)}`);
      }
      if (toastState.noticesPointerEvents !== 'none') {
        issues.push(`#mc-top-notices pointer-events="${toastState.noticesPointerEvents}" (expected "none")`);
      }
      if (toastState.toastPointerEvents !== 'auto') {
        issues.push(`#mc-sw-toast pointer-events="${toastState.toastPointerEvents}" (expected "auto")`);
      }
      if (!toastState.toastCenterHit || !toastState.toastCenterHit.isToast) {
        issues.push(`toast center not tappable (${JSON.stringify(toastState.toastCenterHit)})`);
      }
      if (!toastState.ctrlCenterHit || toastState.ctrlCenterHit.inNotices) {
        issues.push(`CTRL hit blocked by notices (${JSON.stringify(toastState.ctrlCenterHit)})`);
      }
      if (!toastState.passCenterHit || toastState.passCenterHit.inNotices) {
        issues.push(`PASS hit blocked by notices (${JSON.stringify(toastState.passCenterHit)})`);
      }
    }

    record(
      '#mc-sw-toast safe placement',
      issues.length === 0,
      issues.length === 0
        ? `top=${Math.round(toastState.toastRect.y)}..${Math.round(toastState.toastRect.bottom)}px, bottomBarY=${Math.round(bottomBarCss.y)}px (gap=${Math.round(bottomBarCss.y - toastState.toastRect.bottom)}px), CTRL/PASS unobstructed`
        : issues.join('; ')
    );
  } catch (err) {
    record('#mc-sw-toast safe placement', false, err?.message || String(err));
  }

  // 8. Lifecycle visibilitychange (hidden -> visible) & lightweight beforeunload checkpointing without console errors.
  try {
    const preSyncOk = await awaitIdbfsSync(cdp, Math.min(3000, remainingMs()));
    const preExceptions = runtimeExceptions.length;
    const preConsoleErrors = consoleErrors.length;
    const preLogErrors = logErrors.length;
    const preDb = await readIdbfsState(cdp, remainingMs());

    const lifecycleResult = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(async () => {
          const waitSettled = async (ms) => {
            await new Promise((resolve) => setTimeout(resolve, ms));
            const ref = globalThis.__labradorIdbfsSync;
            if (ref && ref.promise && typeof ref.promise.then === 'function') {
              await Promise.race([ref.promise, new Promise((resolve) => setTimeout(resolve, 2000))]);
            }
          };
          const hasFs = typeof FS !== 'undefined' && typeof FS.syncfs === 'function';
          const hasIdbfs = (() => {
            try {
              if (!hasFs || typeof IDBFS === 'undefined' || typeof FS.analyzePath !== 'function') {
                return false;
              }
              const analysis = FS.analyzePath('/save');
              const node = analysis && analysis.object;
              return Boolean(node && node.mount && node.mount.type === IDBFS);
            } catch (_err) {
              return false;
            }
          })();

          let syncCalls = 0;
          let syncPopulateTrue = 0;
          let activeSpyCallbacks = 0;
          let spyWaiters = [];
          const origSyncfs = hasFs ? FS.syncfs : null;
          const ownVisDesc = Object.getOwnPropertyDescriptor(document, 'visibilityState');

          const waitSpyCallbacks = () => {
            if (activeSpyCallbacks === 0) return Promise.resolve();
            return Promise.race([
              new Promise((resolve) => { spyWaiters.push(resolve); }),
              new Promise((resolve) => setTimeout(resolve, 2000))
            ]);
          };

          if (hasFs) {
            FS.syncfs = function (populate, callback) {
              syncCalls += 1;
              if (populate) syncPopulateTrue += 1;
              activeSpyCallbacks += 1;
              const wrappedCb = function () {
                activeSpyCallbacks = Math.max(0, activeSpyCallbacks - 1);
                if (activeSpyCallbacks === 0 && spyWaiters.length > 0) {
                  const waiters = spyWaiters.splice(0);
                  for (const w of waiters) w();
                }
                if (typeof callback === 'function') {
                  return callback.apply(this, arguments);
                }
                return undefined;
              };
              return origSyncfs.call(this, populate, wrappedCb);
            };
          }

          try {
            Object.defineProperty(document, 'visibilityState', {
              configurable: true,
              get: () => 'hidden'
            });
            const beforeHiddenCalls = syncCalls;
            const stateBeforeHidden = globalThis.__labradorIdbfsSync;
            const hadPendingBeforeHidden = Boolean(stateBeforeHidden && stateBeforeHidden.pending);
            document.dispatchEvent(new Event('visibilitychange'));
            await waitSettled(120);
            await waitSpyCallbacks();
            const hiddenSyncCalls = syncCalls - beforeHiddenCalls;
            const stateAfterHidden = globalThis.__labradorIdbfsSync;
            const hiddenSetPending = !hadPendingBeforeHidden && Boolean(stateAfterHidden && stateAfterHidden.pending);

            if (ownVisDesc) {
              Object.defineProperty(document, 'visibilityState', ownVisDesc);
            } else {
              delete document.visibilityState;
            }
            const restoredVisibilityState = document.visibilityState;
            document.dispatchEvent(new Event('visibilitychange'));
            await waitSettled(80);

            const beforeBuCalls = syncCalls;
            const stateBeforeBu = globalThis.__labradorIdbfsSync;
            const hadPendingBeforeBu = Boolean(stateBeforeBu && stateBeforeBu.pending);
            const buEvent = new Event('beforeunload', { cancelable: true });
            window.dispatchEvent(buEvent);
            const beforeUnloadPrevented = buEvent.defaultPrevented;
            await waitSettled(120);
            await waitSpyCallbacks();
            const beforeUnloadSyncCalls = syncCalls - beforeBuCalls;
            const stateAfterBu = globalThis.__labradorIdbfsSync;
            const beforeUnloadSetPending = !hadPendingBeforeBu && Boolean(stateAfterBu && stateAfterBu.pending);

            return {
              hasIdbfs,
              syncCalls,
              syncPopulateTrue,
              hiddenSyncCalls,
              hiddenSetPending,
              beforeUnloadSyncCalls,
              beforeUnloadSetPending,
              beforeUnloadPrevented,
              restoredVisibilityState
            };
          } finally {
            if (hasFs) {
              FS.syncfs = origSyncfs;
            }
            if (ownVisDesc) {
              Object.defineProperty(document, 'visibilityState', ownVisDesc);
            } else {
              delete document.visibilityState;
            }
          }
        })()`,
        awaitPromise: true,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};

    const postSyncOk = await awaitIdbfsSync(cdp, Math.min(3000, remainingMs()));
    const postDb = await readIdbfsState(cdp, remainingMs());
    const newExceptions = runtimeExceptions.length - preExceptions;
    const newConsoleErrors = consoleErrors.length - preConsoleErrors;
    const newLogErrors = logErrors.length - preLogErrors;

    const preHasSave = preDb.keys.some((k) => /\/save_[^/]+\.json$/.test(k) && Boolean(preDb.jsonByKey[k]));
    const preHasResume = preDb.keys.some((k) => /\/resume_[^/]+\.json$/.test(k) && Boolean(preDb.jsonByKey[k]));
    const postHasSave = postDb.keys.some((k) => /\/save_[^/]+\.json$/.test(k) && Boolean(postDb.jsonByKey[k]));
    const postHasResume = postDb.keys.some((k) => /\/resume_[^/]+\.json$/.test(k) && Boolean(postDb.jsonByKey[k]));

    const issues = [];
    if (isCrashed()) issues.push('target crashed');
    if (!preSyncOk) issues.push('pre-lifecycle IDBFS sync timed out');
    if (!postSyncOk) issues.push('post-lifecycle IDBFS sync timed out');
    if (lifecycleResult.restoredVisibilityState !== 'visible') {
      issues.push(`visibilityState="${lifecycleResult.restoredVisibilityState}"`);
    }
    if (lifecycleResult.beforeUnloadPrevented) {
      issues.push('beforeunload called preventDefault()');
    }
    if (!lifecycleResult.hasIdbfs) {
      issues.push('IDBFS not mounted on /save or global FS/IDBFS unavailable');
    } else {
      if (lifecycleResult.hiddenSyncCalls < 1 && !lifecycleResult.hiddenSetPending) {
        issues.push(`visibilitychange(hidden) did not trigger IDBFS flush (calls=${lifecycleResult.hiddenSyncCalls}, setPending=${lifecycleResult.hiddenSetPending})`);
      }
      if (lifecycleResult.beforeUnloadSyncCalls < 1 && !lifecycleResult.beforeUnloadSetPending) {
        issues.push(`beforeunload did not trigger IDBFS flush (calls=${lifecycleResult.beforeUnloadSyncCalls}, setPending=${lifecycleResult.beforeUnloadSetPending})`);
      }
      if (lifecycleResult.syncPopulateTrue > 0) {
        issues.push(`unexpected syncfs(true) calls=${lifecycleResult.syncPopulateTrue}`);
      }
    }
    if (postDb.error) issues.push(`post-lifecycle IDBFS error: ${postDb.error}`);
    if (preHasSave && !postHasSave) issues.push('save_*.json missing after lifecycle events');
    if (preHasResume && !postHasResume) issues.push('resume_*.json missing after lifecycle events');
    if (newExceptions > 0) issues.push(`exceptions=${newExceptions} [${runtimeExceptions.slice(preExceptions, preExceptions + 2).join('; ')}]`);
    if (newConsoleErrors > 0) issues.push(`consoleErrors=${newConsoleErrors} [${consoleErrors.slice(preConsoleErrors, preConsoleErrors + 2).join('; ')}]`);
    if (newLogErrors > 0) issues.push(`logErrors=${newLogErrors} [${logErrors.slice(preLogErrors, preLogErrors + 2).join('; ')}]`);

    record(
      'Lifecycle visibilitychange flush',
      issues.length === 0,
      issues.length === 0
        ? `hasIdbfs=${lifecycleResult.hasIdbfs}, hiddenSync=${lifecycleResult.hiddenSyncCalls}, beforeUnloadSync=${lifecycleResult.beforeUnloadSyncCalls}, prevented=false, save=${postHasSave}, resume=${postHasResume}, 0 errors`
        : issues.join('; ')
    );
  } catch (err) {
    record('Lifecycle visibilitychange flush', false, err?.message || String(err));
  }

  // 8b. Pack ZIP import DOM controls, ManaClubBridge hooks, and dragenter/dragleave overlay toggle.
  try {
    const preExceptions = runtimeExceptions.length;
    const preConsoleErrors = consoleErrors.length;
    const preLogErrors = logErrors.length;
    const preCspHarvestErrors = cspHarvestErrors.length;
    await harvestCsp('before zip import UI');
    const preCspViolations = getCspViolations().length;
    const preCspConsoleIssues = getCspConsoleIssues().length;

    const zipUiState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const zipInput = document.getElementById('mc-zip-input');
          const overlay = document.getElementById('mc-drop-overlay');
          const bridge = window.ManaClubBridge;
          const modalBackdrop = document.getElementById('mc-modal-backdrop');
          if (!zipInput || !overlay) {
            return { ok: false, reason: 'missing #mc-zip-input or #mc-drop-overlay' };
          }
          const makeDragEvent = (type, relatedTarget = null) => {
            let ev;
            try {
              const dt = new DataTransfer();
              dt.items.add(new File(['PK'], 'probe.zip', { type: 'application/zip' }));
              ev = new DragEvent(type, { bubbles: true, cancelable: true, dataTransfer: dt, relatedTarget });
            } catch (_err) {
              ev = new Event(type, { bubbles: true, cancelable: true });
              Object.defineProperty(ev, 'dataTransfer', {
                value: { types: ['Files'], files: [], dropEffect: 'none' },
              });
              Object.defineProperty(ev, 'relatedTarget', { value: relatedTarget });
            }
            return ev;
          };

          const initialHidden = overlay.hidden;
          const initialDisplay = getComputedStyle(overlay).display;
          const modalWasOpen = Boolean(modalBackdrop && !modalBackdrop.hidden);
          let enterPrevented = false;
          let afterEnterHidden = true;
          let afterEnterDisplay = '';
          let afterLeaveHidden = false;
          let afterLeaveDisplay = '';
          try {
            const enterEv = makeDragEvent('dragenter');
            window.dispatchEvent(enterEv);
            enterPrevented = enterEv.defaultPrevented;
            afterEnterHidden = overlay.hidden;
            afterEnterDisplay = getComputedStyle(overlay).display;

            const leaveEv = makeDragEvent('dragleave', null);
            window.dispatchEvent(leaveEv);
            afterLeaveHidden = overlay.hidden;
            afterLeaveDisplay = getComputedStyle(overlay).display;
          } finally {
            window.dispatchEvent(new Event('blur'));
          }

          return {
            ok: true,
            inputTag: zipInput.tagName.toLowerCase(),
            inputType: zipInput.getAttribute('type') || '',
            inputAccept: zipInput.getAttribute('accept') || '',
            inputHidden: zipInput.hidden,
            hasRequestImport: Boolean(bridge && typeof bridge.requestImportPackZip === 'function'),
            hasPollImport: Boolean(bridge && typeof bridge.pollPackZipImport === 'function'),
            initialPollValue: bridge && typeof bridge.pollPackZipImport === 'function' ? bridge.pollPackZipImport() : undefined,
            modalWasOpen,
            initialHidden,
            initialDisplay,
            enterPrevented,
            afterEnterHidden,
            afterEnterDisplay,
            afterLeaveHidden,
            afterLeaveDisplay,
            finalHidden: overlay.hidden,
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || { ok: false, reason: 'no evaluation result' };

    await harvestCsp('after zip import UI');
    const newExceptions = runtimeExceptions.length - preExceptions;
    const newConsoleErrors = consoleErrors.length - preConsoleErrors;
    const newLogErrors = logErrors.length - preLogErrors;
    const newCspViolations = getCspViolations().length - preCspViolations;
    const newCspConsoleIssues = getCspConsoleIssues().length - preCspConsoleIssues;
    const newCspHarvestErrors = cspHarvestErrors.length - preCspHarvestErrors;

    const issues = [];
    if (!zipUiState.ok) {
      issues.push(zipUiState.reason || 'zip import UI probe failed');
    } else {
      if (zipUiState.inputTag !== 'input' || zipUiState.inputType !== 'file') {
        issues.push(`#mc-zip-input expected <input type="file">, got <${zipUiState.inputTag} type="${zipUiState.inputType}">`);
      }
      if (!zipUiState.inputAccept.toLowerCase().includes('.zip')) {
        issues.push(`#mc-zip-input accept="${zipUiState.inputAccept}" missing .zip`);
      }
      if (!zipUiState.inputHidden) {
        issues.push('#mc-zip-input should be hidden');
      }
      if (!zipUiState.hasRequestImport) {
        issues.push('window.ManaClubBridge.requestImportPackZip is not a function');
      }
      if (!zipUiState.hasPollImport) {
        issues.push('window.ManaClubBridge.pollPackZipImport is not a function');
      } else if (zipUiState.initialPollValue !== null) {
        issues.push(`pollPackZipImport() expected null when empty, got ${JSON.stringify(zipUiState.initialPollValue)}`);
      }
      if (zipUiState.modalWasOpen) {
        issues.push('#mc-modal-backdrop was still open before drag test');
      }
      if (!zipUiState.initialHidden || zipUiState.initialDisplay !== 'none') {
        issues.push(`#mc-drop-overlay initially visible (hidden=${zipUiState.initialHidden}, display="${zipUiState.initialDisplay}")`);
      }
      if (!zipUiState.enterPrevented) {
        issues.push('dragenter did not call preventDefault()');
      }
      if (zipUiState.afterEnterHidden || zipUiState.afterEnterDisplay !== 'flex') {
        issues.push(`dragenter did not show #mc-drop-overlay (hidden=${zipUiState.afterEnterHidden}, display="${zipUiState.afterEnterDisplay}")`);
      }
      if (!zipUiState.afterLeaveHidden || zipUiState.afterLeaveDisplay !== 'none') {
        issues.push(`dragleave did not hide #mc-drop-overlay (hidden=${zipUiState.afterLeaveHidden}, display="${zipUiState.afterLeaveDisplay}")`);
      }
      if (!zipUiState.finalHidden) {
        issues.push('#mc-drop-overlay remained visible after cleanup');
      }
    }
    if (newExceptions > 0) issues.push(`exceptions=${newExceptions} [${runtimeExceptions.slice(preExceptions, preExceptions + 2).join('; ')}]`);
    if (newConsoleErrors > 0) issues.push(`consoleErrors=${newConsoleErrors} [${consoleErrors.slice(preConsoleErrors, preConsoleErrors + 2).join('; ')}]`);
    if (newLogErrors > 0) issues.push(`logErrors=${newLogErrors} [${logErrors.slice(preLogErrors, preLogErrors + 2).join('; ')}]`);
    if (newCspViolations > 0) issues.push(`cspViolations=${newCspViolations}`);
    if (newCspConsoleIssues > 0) issues.push(`cspConsoleIssues=${newCspConsoleIssues}`);
    if (newCspHarvestErrors > 0) issues.push(`cspHarvestErrors=${newCspHarvestErrors} [${cspHarvestErrors.slice(preCspHarvestErrors, preCspHarvestErrors + 2).join('; ')}]`);

    record(
      'Pack ZIP import DOM & drag overlay',
      issues.length === 0,
      issues.length === 0
        ? `#mc-zip-input(accept="${zipUiState.inputAccept}"), bridge hooks ok, dragenter=flex -> dragleave=none, 0 errors/CSP`
        : issues.join('; ')
    );
  } catch (err) {
    record('Pack ZIP import DOM & drag overlay', false, err?.message || String(err));
  }

  // 8c. WebGL context-lost / restored recovery overlay.
  try {
    const preExceptions = runtimeExceptions.length;
    const preConsoleErrors = consoleErrors.length;
    const preLogErrors = logErrors.length;
    const preCspHarvestErrors = cspHarvestErrors.length;
    await harvestCsp('before context-lost overlay');
    const preCspViolations = getCspViolations().length;
    const preCspConsoleIssues = getCspConsoleIssues().length;

    const ctxState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const overlay = document.getElementById('mc-context-lost-overlay');
          const title = document.getElementById('mc-context-lost-title');
          const text = document.getElementById('mc-context-lost-text');
          const reloadBtn = document.getElementById('mc-context-lost-reload');
          const mainEl = document.querySelector('main');
          const mod = window.Module;
          if (!overlay || !title || !text || !reloadBtn) {
            return { ok: false, reason: 'missing #mc-context-lost-* elements' };
          }
          if (!mod || typeof mod.onContextLost !== 'function' || typeof mod.onContextRestored !== 'function') {
            return { ok: false, reason: 'Module.onContextLost / onContextRestored missing' };
          }
          const initialHidden = overlay.hidden;
          const initialDisplay = getComputedStyle(overlay).display;
          let lostHidden = true;
          let lostActiveClass = false;
          let lostDisplay = '';
          let lostMainAriaHidden = null;
          let lostFocusedReload = false;
          let restoredHidden = false;
          let restoredActiveClass = true;
          let restoredDisplay = '';
          let restoredMainAriaHidden = null;
          try {
            mod.onContextLost();
            lostHidden = overlay.hidden;
            lostActiveClass = overlay.classList.contains('mc-context-lost-active');
            lostDisplay = getComputedStyle(overlay).display;
            lostMainAriaHidden = mainEl ? mainEl.getAttribute('aria-hidden') : null;
            lostFocusedReload = document.activeElement === reloadBtn;

            mod.onContextRestored();
            restoredHidden = overlay.hidden;
            restoredActiveClass = overlay.classList.contains('mc-context-lost-active');
            restoredDisplay = getComputedStyle(overlay).display;
            restoredMainAriaHidden = mainEl ? mainEl.getAttribute('aria-hidden') : null;
          } finally {
            if (typeof mod.onContextRestored === 'function') {
              mod.onContextRestored();
            }
          }
          return {
            ok: true,
            initialHidden,
            initialDisplay,
            lostHidden,
            lostActiveClass,
            lostDisplay,
            lostMainAriaHidden,
            lostFocusedReload,
            restoredHidden,
            restoredActiveClass,
            restoredDisplay,
            restoredMainAriaHidden,
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || { ok: false, reason: 'no evaluation result' };

    await harvestCsp('after context-lost overlay');
    const newExceptions = runtimeExceptions.length - preExceptions;
    const newConsoleErrors = consoleErrors.length - preConsoleErrors;
    const newLogErrors = logErrors.length - preLogErrors;
    const newCspViolations = getCspViolations().length - preCspViolations;
    const newCspConsoleIssues = getCspConsoleIssues().length - preCspConsoleIssues;
    const newCspHarvestErrors = cspHarvestErrors.length - preCspHarvestErrors;

    const issues = [];
    if (!ctxState.ok) {
      issues.push(ctxState.reason || 'context-lost overlay probe failed');
    } else {
      if (!ctxState.initialHidden || ctxState.initialDisplay !== 'none') {
        issues.push(`initially visible (hidden=${ctxState.initialHidden}, display="${ctxState.initialDisplay}")`);
      }
      if (ctxState.lostHidden || !ctxState.lostActiveClass || ctxState.lostDisplay !== 'flex') {
        issues.push(`onContextLost did not show overlay (hidden=${ctxState.lostHidden}, active=${ctxState.lostActiveClass}, display="${ctxState.lostDisplay}")`);
      }
      if (ctxState.lostMainAriaHidden !== 'true') {
        issues.push(`main aria-hidden="${ctxState.lostMainAriaHidden}" during context loss (expected "true")`);
      }
      if (!ctxState.lostFocusedReload) {
        issues.push('focus did not move to #mc-context-lost-reload');
      }
      if (!ctxState.restoredHidden || ctxState.restoredActiveClass || ctxState.restoredDisplay !== 'none') {
        issues.push(`onContextRestored did not hide overlay (hidden=${ctxState.restoredHidden}, active=${ctxState.restoredActiveClass}, display="${ctxState.restoredDisplay}")`);
      }
      if (ctxState.restoredMainAriaHidden === 'true') {
        issues.push('main aria-hidden remained "true" after context restore');
      }
    }
    if (newExceptions > 0) issues.push(`exceptions=${newExceptions} [${runtimeExceptions.slice(preExceptions, preExceptions + 2).join('; ')}]`);
    if (newConsoleErrors > 0) issues.push(`consoleErrors=${newConsoleErrors} [${consoleErrors.slice(preConsoleErrors, preConsoleErrors + 2).join('; ')}]`);
    if (newLogErrors > 0) issues.push(`logErrors=${newLogErrors} [${logErrors.slice(preLogErrors, preLogErrors + 2).join('; ')}]`);
    if (newCspViolations > 0) issues.push(`cspViolations=${newCspViolations}`);
    if (newCspConsoleIssues > 0) issues.push(`cspConsoleIssues=${newCspConsoleIssues}`);
    if (newCspHarvestErrors > 0) issues.push(`cspHarvestErrors=${newCspHarvestErrors} [${cspHarvestErrors.slice(preCspHarvestErrors, preCspHarvestErrors + 2).join('; ')}]`);

    record(
      'WebGL context-lost/restored overlay',
      issues.length === 0,
      issues.length === 0
        ? 'hidden -> onContextLost(flex, focus=#mc-context-lost-reload, aria-hidden=true) -> onContextRestored(none), 0 errors/CSP'
        : issues.join('; ')
    );
  } catch (err) {
    record('WebGL context-lost/restored overlay', false, err?.message || String(err));
  }

  // 8d. ZIP validator rejects uppercase .PNG extension and >200:1 DEFLATE compression ratio.
  try {
    const preExceptions = runtimeExceptions.length;
    const preConsoleErrors = consoleErrors.length;
    const preLogErrors = logErrors.length;
    const preCspHarvestErrors = cspHarvestErrors.length;
    await harvestCsp('before zip validator negative checks');
    const preCspViolations = getCspViolations().length;
    const preCspConsoleIssues = getCspConsoleIssues().length;

    const zipValState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(async () => {
          const zipMod = await import('./shell_zip.js');
          if (!zipMod || typeof zipMod.handlePackZipFile !== 'function') {
            return { ok: false, reason: 'shell_zip.js missing handlePackZipFile export' };
          }
          const crcTable = new Uint32Array(256);
          for (let n = 0; n < 256; n += 1) {
            let c = n;
            for (let k = 0; k < 8; k += 1) {
              c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
            }
            crcTable[n] = c >>> 0;
          }
          const crc32 = (bytes) => {
            let c = 0xffffffff;
            for (let i = 0; i < bytes.length; i += 1) {
              c = crcTable[(c ^ bytes[i]) & 0xff] ^ (c >>> 8);
            }
            return (c ^ 0xffffffff) >>> 0;
          };
          const enc = new TextEncoder();
          const concatBytes = (parts) => {
            let total = 0;
            for (const p of parts) total += p.byteLength;
            const out = new Uint8Array(total);
            let off = 0;
            for (const p of parts) {
              out.set(p, off);
              off += p.byteLength;
            }
            return out;
          };
          const buildZip = (entries) => {
            const localParts = [];
            const cdParts = [];
            let offset = 0;
            for (const entry of entries) {
              const nameBytes = enc.encode(entry.name);
              const comp = entry.compBytes;
              const method = entry.method || 0;
              const lh = new Uint8Array(30 + nameBytes.length);
              const lv = new DataView(lh.buffer);
              lv.setUint32(0, 0x04034b50, true);
              lv.setUint16(4, 20, true);
              lv.setUint16(6, 0, true);
              lv.setUint16(8, method, true);
              lv.setUint32(14, entry.crc >>> 0, true);
              lv.setUint32(18, comp.byteLength >>> 0, true);
              lv.setUint32(22, entry.uncompSize >>> 0, true);
              lv.setUint16(26, nameBytes.length, true);
              lh.set(nameBytes, 30);

              const cd = new Uint8Array(46 + nameBytes.length);
              const cv = new DataView(cd.buffer);
              cv.setUint32(0, 0x02014b50, true);
              cv.setUint16(4, 20, true);
              cv.setUint16(6, 20, true);
              cv.setUint16(8, 0, true);
              cv.setUint16(10, method, true);
              cv.setUint32(16, entry.crc >>> 0, true);
              cv.setUint32(20, comp.byteLength >>> 0, true);
              cv.setUint32(24, entry.uncompSize >>> 0, true);
              cv.setUint16(28, nameBytes.length, true);
              cv.setUint32(42, offset >>> 0, true);
              cd.set(nameBytes, 46);

              localParts.push(lh, comp);
              cdParts.push(cd);
              offset += lh.byteLength + comp.byteLength;
            }
            const cdBytes = concatBytes(cdParts);
            const eocd = new Uint8Array(22);
            const ev = new DataView(eocd.buffer);
            ev.setUint32(0, 0x06054b50, true);
            ev.setUint16(8, entries.length, true);
            ev.setUint16(10, entries.length, true);
            ev.setUint32(12, cdBytes.byteLength >>> 0, true);
            ev.setUint32(16, offset >>> 0, true);
            return concatBytes([...localParts, cdBytes, eocd]);
          };
          const runCase = async (fileName, zipBytes) => {
            const events = [];
            let mkdirCalls = 0;
            let writeFileCalls = 0;
            let inFlight = false;
            const fakeFs = {
              mkdir: () => { mkdirCalls += 1; },
              writeFile: () => { writeFileCalls += 1; },
              stat: () => { throw new Error('ENOENT'); },
              lstat: () => { throw new Error('ENOENT'); },
              isDir: () => false,
            };
            const file = new File([zipBytes], fileName, { type: 'application/zip' });
            await zipMod.handlePackZipFile(file, {
              FS: fakeFs,
              enqueuePackZipEvent: (evt) => events.push(evt),
              setZipImportInFlight: (v) => { inFlight = Boolean(v); },
              isZipImportInFlight: () => inFlight,
              flushIdbfsDefensively: () => Promise.resolve(),
              announceAria: () => false,
              showTransferToast: () => {},
              rmTreeFs: () => {},
            });
            return { events, mkdirCalls, writeFileCalls, inFlight };
          };

          const manifestBytes = enc.encode('{}');
          const upperBytes = buildZip([
            { name: 'pack.json', method: 0, compBytes: manifestBytes, uncompSize: manifestBytes.byteLength, crc: crc32(manifestBytes) },
            { name: 'art/Card.PNG', method: 0, compBytes: new Uint8Array([1, 2, 3, 4]), uncompSize: 4, crc: crc32(new Uint8Array([1, 2, 3, 4])) },
          ]);
          const upperResult = await runCase('uppercase_ext.zip', upperBytes);

          const rawZeros = new Uint8Array(131072);
          let deflateResult;
          if (typeof CompressionStream === 'function') {
            const cs = new CompressionStream('deflate-raw');
            const writer = cs.writable.getWriter();
            const writeDone = writer.write(rawZeros).then(() => writer.close());
            const compressed = new Uint8Array(await new Response(cs.readable).arrayBuffer());
            await writeDone;
            const ratioBytes = buildZip([
              { name: 'pack.json', method: 0, compBytes: manifestBytes, uncompSize: manifestBytes.byteLength, crc: crc32(manifestBytes) },
              { name: 'art/bomb.png', method: 8, compBytes: compressed, uncompSize: rawZeros.byteLength, crc: crc32(rawZeros) },
            ]);
            deflateResult = await runCase('ratio_bomb.zip', ratioBytes);
            deflateResult.ratio = Math.round(rawZeros.byteLength / Math.max(1, compressed.byteLength));
          } else {
            // Fallback synthetic 201:1 header if CompressionStream is unavailable.
            const tiny = new Uint8Array([0x03, 0x00]);
            const ratioBytes = buildZip([
              { name: 'pack.json', method: 0, compBytes: manifestBytes, uncompSize: manifestBytes.byteLength, crc: crc32(manifestBytes) },
              { name: 'art/bomb.png', method: 8, compBytes: tiny, uncompSize: 131072, crc: crc32(rawZeros) },
            ]);
            deflateResult = await runCase('ratio_bomb.zip', ratioBytes);
            deflateResult.ratio = Math.round(131072 / tiny.byteLength);
          }

          return { ok: true, upperResult, deflateResult };
        })()`,
        awaitPromise: true,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || { ok: false, reason: 'no evaluation result' };

    await harvestCsp('after zip validator negative checks');
    const newExceptions = runtimeExceptions.length - preExceptions;
    const newConsoleErrors = consoleErrors.length - preConsoleErrors;
    const newLogErrors = logErrors.length - preLogErrors;
    const newCspViolations = getCspViolations().length - preCspViolations;
    const newCspConsoleIssues = getCspConsoleIssues().length - preCspConsoleIssues;
    const newCspHarvestErrors = cspHarvestErrors.length - preCspHarvestErrors;

    const issues = [];
    if (!zipValState.ok) {
      issues.push(zipValState.reason || 'zip validator probe failed');
    } else {
      const up = zipValState.upperResult;
      const upEvt = up?.events?.[0];
      if (!upEvt || upEvt.ok !== false) {
        issues.push(`uppercase .PNG was not rejected (${JSON.stringify(upEvt)})`);
      } else if (!/extension/i.test(String(upEvt.error || ''))) {
        issues.push(`uppercase .PNG unexpected error: "${upEvt.error}"`);
      }
      if ((up?.mkdirCalls || 0) !== 0 || (up?.writeFileCalls || 0) !== 0) {
        issues.push(`uppercase .PNG touched FS (mkdir=${up.mkdirCalls}, writeFile=${up.writeFileCalls})`);
      }
      if (up?.inFlight) {
        issues.push('uppercase .PNG left zipImportInFlight=true');
      }

      const df = zipValState.deflateResult;
      const dfEvt = df?.events?.[0];
      if (!dfEvt || dfEvt.ok !== false) {
        issues.push(`>200:1 DEFLATE bomb was not rejected (${JSON.stringify(dfEvt)})`);
      } else if (!/compression ratio/i.test(String(dfEvt.error || ''))) {
        issues.push(`>200:1 DEFLATE unexpected error: "${dfEvt.error}"`);
      }
      if ((df?.mkdirCalls || 0) !== 0 || (df?.writeFileCalls || 0) !== 0) {
        issues.push(`>200:1 DEFLATE touched FS (mkdir=${df.mkdirCalls}, writeFile=${df.writeFileCalls})`);
      }
      if (df?.inFlight) {
        issues.push('>200:1 DEFLATE left zipImportInFlight=true');
      }
    }
    if (newExceptions > 0) issues.push(`exceptions=${newExceptions} [${runtimeExceptions.slice(preExceptions, preExceptions + 2).join('; ')}]`);
    if (newConsoleErrors > 0) issues.push(`consoleErrors=${newConsoleErrors} [${consoleErrors.slice(preConsoleErrors, preConsoleErrors + 2).join('; ')}]`);
    if (newLogErrors > 0) issues.push(`logErrors=${newLogErrors} [${logErrors.slice(preLogErrors, preLogErrors + 2).join('; ')}]`);
    if (newCspViolations > 0) issues.push(`cspViolations=${newCspViolations}`);
    if (newCspConsoleIssues > 0) issues.push(`cspConsoleIssues=${newCspConsoleIssues}`);
    if (newCspHarvestErrors > 0) issues.push(`cspHarvestErrors=${newCspHarvestErrors} [${cspHarvestErrors.slice(preCspHarvestErrors, preCspHarvestErrors + 2).join('; ')}]`);

    record(
      'ZIP validation (ext & ratio bomb)',
      issues.length === 0,
      issues.length === 0
        ? `rejected art/Card.PNG + ${zipValState.deflateResult?.ratio}:1 DEFLATE bomb before FS write, 0 errors/CSP`
        : issues.join('; ')
    );
  } catch (err) {
    record('ZIP validation (ext & ratio bomb)', false, err?.message || String(err));
  }

  // 9. Strict CSP zero violations across initial boot, campaign, reloads, offline PWA, modal, landscape, toast, and lifecycle checks.
  await harvestCsp('final CSP check');
  const cspViolations = getCspViolations();
  const cspConsoleIssues = getCspConsoleIssues();
  const docCspHeader = getDocumentCspHeader();
  const cspIssues = [];
  if (!initialCspDom.observerInstalled) {
    cspIssues.push('securitypolicyviolation listener did not install on boot');
  }
  for (const problem of validateCspDirectives(initialCspDom.metaCsp, { requireFrameAncestors: false, forbidFrameAncestors: true })) {
    cspIssues.push(`meta CSP ${problem}`);
  }
  if (hasHeadersCsp) {
    for (const problem of validateCspDirectives(docCspHeader, { requireFrameAncestors: true, forbidFrameAncestors: false })) {
      cspIssues.push(`header CSP ${problem}`);
    }
  }
  if (initialCspDom.inlineStyles !== 0) cspIssues.push(`inline <style> count=${initialCspDom.inlineStyles}`);
  if (initialCspDom.inlineScripts !== 0) cspIssues.push(`inline <script> count=${initialCspDom.inlineScripts}`);
  if (initialCspDom.styleAttrs !== 0) cspIssues.push(`inline style="" attrs=${initialCspDom.styleAttrs}`);
  if ((initialCspDom.inlineHandlers || []).length > 0) {
    cspIssues.push(`inline on* handlers=[${initialCspDom.inlineHandlers.join(', ')}]`);
  }
  if (cspViolations.length > 0) {
    const sample = cspViolations.slice(0, 2).map((v) => `${v.effectiveDirective || v.violatedDirective} (${v.blockedURI || v.sample || 'inline'})`).join('; ');
    cspIssues.push(`securitypolicyviolation=${cspViolations.length} [${sample}]`);
  }
  if (cspConsoleIssues.length > 0) {
    cspIssues.push(`cspConsole=${cspConsoleIssues.length} [${cspConsoleIssues.slice(0, 2).join('; ')}]`);
  }
  if (cspHarvestErrors.length > 0) {
    cspIssues.push(`cspHarvestErrors=${cspHarvestErrors.length} [${cspHarvestErrors.slice(0, 2).join('; ')}]`);
  }
  record(
    'Strict CSP (0 violations)',
    cspIssues.length === 0,
    cspIssues.length === 0
      ? `meta+header(${hasHeadersCsp ? 'frame-ancestors none' : 'meta-only'}), 0 inline styles/scripts/handlers, 0 violations, 0 CSP console issues`
      : cspIssues.join('; ')
  );
}

async function runStudioE2eCheck({
  cdp,
  baseUrl,
  deadline,
  remainingMs,
  runtimeExceptions,
  consoleErrors,
  logErrors,
  getCspViolations,
  getCspConsoleIssues,
  recordCspViolation,
  getStudioCspHeader,
  hasStudioHeadersCsp,
  record,
}) {
  const preExceptions = runtimeExceptions.length;
  const preConsoleErrors = consoleErrors.length;
  const preLogErrors = logErrors.length;
  const preCspViolations = getCspViolations().length;
  const preCspConsoleIssues = getCspConsoleIssues().length;
  const issues = [];

  try {
    await waitForPageLoad(
      cdp,
      () => cdp.send('Page.navigate', { url: `${baseUrl}/studio/` }, remainingMs()),
      Math.min(10000, remainingMs())
    );

    // Wait for Studio WASM worker pill to transition to ready (or error).
    const studioDeadline = Math.min(deadline, Date.now() + 20000);
    let readyState = null;
    while (Date.now() < studioDeadline) {
      const ev = await cdp.send(
        'Runtime.evaluate',
        {
          expression: `(() => {
            const pill = document.getElementById('studio-worker-pill');
            const summary = document.getElementById('diag-summary');
            const cards = document.getElementById('stat-cards');
            const meta = document.querySelector('meta[http-equiv="Content-Security-Policy"]');
            const inlineHandlers = [];
            for (const el of document.querySelectorAll('*')) {
              for (const attr of el.attributes) {
                if (/^on/i.test(attr.name)) {
                  inlineHandlers.push(el.tagName.toLowerCase() + ':' + attr.name);
                }
              }
            }
            return {
              pillClass: pill ? pill.className : '',
              pillText: pill ? (pill.textContent || '').trim() : '',
              summaryText: summary ? (summary.textContent || '').trim() : '',
              cardsCount: cards ? Number(cards.textContent) : 0,
              metaCsp: meta ? (meta.getAttribute('content') || '') : '',
              inlineStyles: document.querySelectorAll('style').length,
              inlineScripts: Array.from(document.querySelectorAll('script')).filter((s) => !s.hasAttribute('src')).length,
              styleAttrs: document.querySelectorAll('[style]').length,
              inlineHandlers,
            };
          })()`,
          returnByValue: true,
        },
        remainingMs()
      );
      readyState = ev.result?.value || null;
      if (readyState && (readyState.pillClass.includes('ready') || readyState.pillClass.includes('error'))) {
        if (readyState.pillClass.includes('error') || readyState.summaryText.includes('PASS')) {
          break;
        }
      }
      await delay(150);
    }

    if (!readyState || !readyState.pillClass.includes('ready')) {
      issues.push(`worker did not reach ready state (${readyState ? `${readyState.pillClass}: ${readyState.pillText}` : 'no DOM state'})`);
    } else {
      // Exercise Starter Scaffold modal -> submit -> Validate flow against ManaClubStudioCore.wasm.
      await cdp.send(
        'Runtime.evaluate',
        {
          expression: `(() => {
            document.getElementById('btn-scaffold').click();
            const idInput = document.getElementById('scaffold-pack-id');
            const nameInput = document.getElementById('scaffold-display-name');
            idInput.value = 'e2e_starter';
            nameInput.value = 'E2E Starter Pack';
            document.getElementById('form-scaffold').requestSubmit();
          })()`,
          returnByValue: true,
        },
        remainingMs()
      );

      let postState = null;
      const scaffoldDeadline = Math.min(deadline, Date.now() + 15000);
      while (Date.now() < scaffoldDeadline) {
        const ev = await cdp.send(
          'Runtime.evaluate',
          {
            expression: `(() => {
              const badge = document.getElementById('studio-pack-badge');
              const summary = document.getElementById('diag-summary');
              const cards = Number((document.getElementById('stat-cards')?.textContent || '0').trim());
              const decks = Number((document.getElementById('stat-decks')?.textContent || '0').trim());
              const puzzles = Number((document.getElementById('stat-puzzles')?.textContent || '0').trim());
              return {
                badgeText: badge ? (badge.textContent || '').trim() : '',
                summaryText: summary ? (summary.textContent || '').trim() : '',
                cards,
                decks,
                puzzles,
              };
            })()`,
            returnByValue: true,
          },
          remainingMs()
        );
        postState = ev.result?.value || null;
        if (postState && postState.badgeText.includes('e2e_starter') && postState.summaryText.includes('PASS')) {
          break;
        }
        await delay(150);
      }

      if (!postState || !postState.badgeText.includes('e2e_starter')) {
        issues.push(`scaffold did not load e2e_starter (badge="${postState?.badgeText || ''}")`);
      }
      if (!postState || !postState.summaryText.includes('PASS')) {
        issues.push(`validation did not PASS (summary="${postState?.summaryText || ''}")`);
      }
      if (!postState || postState.cards <= 0 || postState.decks < 2 || postState.puzzles < 1) {
        issues.push(`unexpected stats (cards=${postState?.cards}, decks=${postState?.decks}, puzzles=${postState?.puzzles})`);
      }

      readyState = { ...readyState, postState };
    }

    if (readyState) {
      if (readyState.inlineStyles !== 0) issues.push(`inline <style> count=${readyState.inlineStyles}`);
      if (readyState.inlineScripts !== 0) issues.push(`inline <script> count=${readyState.inlineScripts}`);
      if (readyState.styleAttrs !== 0) issues.push(`inline style="" attrs=${readyState.styleAttrs}`);
      if ((readyState.inlineHandlers || []).length > 0) {
        issues.push(`inline on* handlers=[${readyState.inlineHandlers.join(', ')}]`);
      }
      for (const problem of validateCspDirectives(readyState.metaCsp, { requireFrameAncestors: false, forbidFrameAncestors: true })) {
        issues.push(`meta CSP ${problem}`);
      }
      if (!/worker-src[^;]*'self'/.test(String(readyState.metaCsp || '').toLowerCase())) {
        issues.push("meta CSP missing worker-src 'self'");
      }
    }
    const studioHeader = getStudioCspHeader();
    if (hasStudioHeadersCsp) {
      for (const problem of validateCspDirectives(studioHeader, { requireFrameAncestors: true, forbidFrameAncestors: false })) {
        issues.push(`header CSP ${problem}`);
      }
      if (!/worker-src[^;]*'self'/.test(String(studioHeader || '').toLowerCase())) {
        issues.push("header CSP missing worker-src 'self'");
      }
    }

    await harvestPageCspViolations(cdp, recordCspViolation, Math.min(3000, remainingMs()));

    const newExceptions = runtimeExceptions.length - preExceptions;
    const newConsoleErrors = consoleErrors.length - preConsoleErrors;
    const newLogErrors = logErrors.length - preLogErrors;
    const newCspViolations = getCspViolations().length - preCspViolations;
    const newCspConsoleIssues = getCspConsoleIssues().length - preCspConsoleIssues;

    if (newExceptions > 0) issues.push(`exceptions=${newExceptions} [${runtimeExceptions.slice(preExceptions, preExceptions + 2).join('; ')}]`);
    if (newConsoleErrors > 0) issues.push(`consoleErrors=${newConsoleErrors} [${consoleErrors.slice(preConsoleErrors, preConsoleErrors + 2).join('; ')}]`);
    if (newLogErrors > 0) issues.push(`logErrors=${newLogErrors} [${logErrors.slice(preLogErrors, preLogErrors + 2).join('; ')}]`);
    if (newCspViolations > 0) issues.push(`cspViolations=${newCspViolations}`);
    if (newCspConsoleIssues > 0) issues.push(`cspConsoleIssues=${newCspConsoleIssues}`);

    const st = readyState?.postState;
    record(
      'Browser Pack Studio (/studio/)',
      issues.length === 0,
      issues.length === 0
        ? `WASM ready, scaffolded e2e_starter, PASS (${st.cards} cards, ${st.decks} decks, ${st.puzzles} puzzles), 0 errors/CSP`
        : issues.join('; ')
    );
  } catch (err) {
    record('Browser Pack Studio (/studio/)', false, err?.message || String(err));
  }
}

async function run() {
  const startTime = Date.now();
  const options = parseArgs(process.argv.slice(2));
  const deadline = startTime + options.timeoutMs;
  const remainingMs = () => Math.max(1000, deadline - Date.now());

  if (typeof globalThis.WebSocket !== 'function') {
    throw new Error('Global WebSocket API is missing. Node.js 22+ is required.');
  }

  const indexPath = options.studioOnly
    ? path.join(options.dir, 'studio', 'index.html')
    : path.join(options.dir, 'index.html');
  if (!fs.existsSync(indexPath)) {
    throw new Error(
      `Web dist entry not found at "${indexPath}". Pass --dir <path> or build ManaClub_web_dist first.`
    );
  }

  const browserPath = locateBrowser();
  const results = [];
  const record = (name, passed, detail) => {
    results.push({ name, passed, detail });
  };

  let server = null;
  let browserProc = null;
  let userDataDir = null;
  let cdp = null;
  let cleaningUp = false;
  let offlinePhase = false;

  const runtimeExceptions = [];
  const consoleErrors = [];
  const logErrors = [];
  const failedRequests = [];
  const failedEssentialRequests = [];
  const offlineRuntimeExceptions = [];
  const offlineConsoleErrors = [];
  const offlineLogErrors = [];
  const offlineFailedEssentialRequests = [];
  const offlineSwNonCacheResponses = [];
  const cspViolations = [];
  const cspViolationSeen = new Set();
  const cspConsoleIssues = [];
  let documentCspHeader = '';
  let studioCspHeader = '';
  let hasHeadersCsp = false;
  let hasStudioHeadersCsp = false;
  let offlineSwResponses = 0;
  const requestUrlById = new Map();
  let targetCrashed = false;

  const recordCspViolation = (item) => {
    if (!item || typeof item !== 'object') {
      return;
    }
    const key = JSON.stringify(item);
    if (cspViolationSeen.has(key)) {
      return;
    }
    cspViolationSeen.add(key);
    cspViolations.push(item);
  };

  const cleanup = async () => {
    if (cleaningUp) {
      return;
    }
    cleaningUp = true;
    cdp?.close();
    await killBrowserProcess(browserProc);
    removeTempDir(userDataDir);
    await closeHttpServer(server);
  };

  const onSignal = () => {
    cleanup().finally(() => process.exit(1));
  };
  process.once('SIGINT', onSignal);
  process.once('SIGTERM', onSignal);

  try {
    const startedServer = await startStaticServer(options.dir);
    server = startedServer.server;
    const baseUrl = startedServer.baseUrl;
    hasHeadersCsp = startedServer.hasHeadersCsp;

    userDataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'manaclub-e2e-'));
    const chromeArgs = [
      '--headless=new',
      '--no-sandbox',
      '--disable-gpu-sandbox',
      '--disable-dev-shm-usage',
      '--use-gl=angle',
      '--use-angle=swiftshader',
      '--enable-unsafe-swiftshader',
      '--remote-debugging-port=0',
      `--user-data-dir=${userDataDir}`,
      'about:blank',
    ];

    browserProc = spawn(browserPath, chromeArgs, {
      stdio: ['ignore', 'ignore', 'pipe'],
      windowsHide: true,
    });

    const browserWsUrl = await waitForDevToolsEndpoint(
      browserProc,
      userDataDir,
      Math.min(15000, remainingMs())
    );
    const pageWsUrl = await resolvePageWebSocketUrl(browserWsUrl, Math.min(10000, remainingMs()));

    cdp = new CdpClient(pageWsUrl);
    await cdp.connect(Math.min(10000, remainingMs()));

    cdp.on('Inspector.targetCrashed', () => {
      targetCrashed = true;
      runtimeExceptions.push('Renderer process crashed (Inspector.targetCrashed)');
    });

    cdp.on('Runtime.exceptionThrown', (params) => {
      const details = params.exceptionDetails || {};
      const message = details.exception
        ? formatRemoteObject(details.exception)
        : (details.text || 'Uncaught exception');
      if (offlinePhase) {
        offlineRuntimeExceptions.push(message);
      } else {
        runtimeExceptions.push(message);
      }
    });

    cdp.on('Runtime.consoleAPICalled', (params) => {
      const text = (params.args || []).map(formatRemoteObject).join(' ');
      if ((params.type === 'error' || params.type === 'warning') && CSP_TEXT_PATTERN.test(text)) {
        cspConsoleIssues.push(`${params.type}: ${text}`);
      }
      if (params.type === 'error') {
        if (offlinePhase) {
          offlineConsoleErrors.push(text || 'console.error');
        } else {
          consoleErrors.push(text || 'console.error');
        }
      }
    });

    cdp.on('Log.entryAdded', (params) => {
      const entry = params.entry || {};
      const entryText = `${entry.source || 'log'}: ${entry.text || ''}${entry.url ? ` (${entry.url})` : ''}`;
      if ((entry.level === 'error' || entry.level === 'warning') &&
          !isBenignFaviconFailure(entry.url, 404) &&
          (entry.source === 'security' || CSP_TEXT_PATTERN.test(entry.text || ''))) {
        cspConsoleIssues.push(entryText);
      }
      if (entry.level === 'error') {
        if (isBenignFaviconFailure(entry.url, 404)) {
          return;
        }
        if (offlinePhase) {
          offlineLogErrors.push(entryText);
          return;
        }
        logErrors.push(entryText);
      }
    });

    cdp.on('Runtime.bindingCalled', (params) => {
      if (params.name === '__mcE2eReportCsp' && typeof params.payload === 'string') {
        const parsed = parseJsonSafe(params.payload);
        if (parsed) {
          recordCspViolation(parsed);
        }
      }
    });

    cdp.on('Network.requestWillBeSent', (params) => {
      if (params.requestId && params.request?.url) {
        requestUrlById.set(params.requestId, params.request.url);
      }
    });

    cdp.on('Network.responseReceived', (params) => {
      const response = params.response || {};
      const url = response.url || requestUrlById.get(params.requestId) || '';
      const status = response.status;
      if (url && status >= 200 && status < 300) {
        try {
          const parsedUrl = new URL(url);
          const baseOrigin = new URL(baseUrl).origin;
          if (parsedUrl.origin === baseOrigin &&
              response.headers && typeof response.headers === 'object') {
            for (const [k, v] of Object.entries(response.headers)) {
              if (k.toLowerCase() === 'content-security-policy' && typeof v === 'string') {
                if (!documentCspHeader && (parsedUrl.pathname === '/' || parsedUrl.pathname === '/index.html')) {
                  documentCspHeader = v;
                } else if (!studioCspHeader && (parsedUrl.pathname === '/studio/' || parsedUrl.pathname === '/studio/index.html')) {
                  studioCspHeader = v;
                }
                break;
              }
            }
          }
        } catch {
          // Ignore malformed response URLs.
        }
      }
      if (offlinePhase && response.fromServiceWorker === true && status >= 200 && status < 400) {
        if (response.serviceWorkerResponseSource === 'cache-storage') {
          offlineSwResponses += 1;
        } else {
          offlineSwNonCacheResponses.push(
            `${url || '(unknown)'} (source=${response.serviceWorkerResponseSource || 'unknown'})`
          );
        }
      }
      if (status >= 400 && !isBenignFaviconFailure(url, status)) {
        const info = `HTTP ${status} ${url}`;
        if (offlinePhase) {
          if (isEssentialRequestUrl(url, baseUrl)) {
            offlineFailedEssentialRequests.push(info);
          }
          return;
        }
        failedRequests.push(info);
        if (isEssentialRequestUrl(url, baseUrl)) {
          failedEssentialRequests.push(info);
        }
      }
    });

    cdp.on('Network.loadingFailed', (params) => {
      const url = requestUrlById.get(params.requestId) || '';
      if (isBenignFaviconFailure(url)) {
        return;
      }
      const info = `${params.errorText || 'load failed'} ${url}`.trim();
      if (offlinePhase) {
        if (isEssentialRequestUrl(url, baseUrl)) {
          offlineFailedEssentialRequests.push(info);
        }
        return;
      }
      failedRequests.push(info);
      if (isEssentialRequestUrl(url, baseUrl)) {
        failedEssentialRequests.push(info);
      }
    });

    await cdp.send('Page.enable', {}, remainingMs());
    await cdp.send('Runtime.enable', {}, remainingMs());
    await cdp.send('Log.enable', {}, remainingMs());
    await cdp.send('Network.enable', {}, remainingMs());

    if (options.fullE2e || options.studioOnly) {
      await cdp.send('Runtime.addBinding', { name: '__mcE2eReportCsp' }, remainingMs());
      await cdp.send('Page.addScriptToEvaluateOnNewDocument', { source: FULL_E2E_BOOTSTRAP_SCRIPT }, remainingMs());
    }

    hasStudioHeadersCsp = Boolean(
      startedServer.hasHeadersCsp &&
      loadHeadersRules(options.dir).rules.get('/studio/')?.['Content-Security-Policy']
    );

    if (options.studioOnly) {
      await cdp.send('Emulation.setDeviceMetricsOverride', { width: 1280, height: 800, deviceScaleFactor: 1, mobile: false }, remainingMs());
      await runStudioE2eCheck({
        cdp,
        baseUrl,
        deadline,
        remainingMs,
        runtimeExceptions,
        consoleErrors,
        logErrors,
        getCspViolations: () => cspViolations,
        getCspConsoleIssues: () => cspConsoleIssues,
        recordCspViolation,
        getStudioCspHeader: () => studioCspHeader,
        hasStudioHeadersCsp,
        record,
      });
    } else {
    await cdp.send('Emulation.setDeviceMetricsOverride', VIEWPORT, remainingMs());

    await waitForPageLoad(
      cdp,
      () => cdp.send('Page.navigate', { url: `${baseUrl}/index.html` }, remainingMs()),
      Math.min(10000, remainingMs())
    );

    // Check 2: #status becomes hidden (proving Module.onRuntimeInitialized ran).
    const statusState = await waitForStatusHidden(cdp, deadline, remainingMs, () => targetCrashed);
    record(
      'Runtime initialized (#status)',
      statusState.exists && statusState.hidden,
      statusState.hidden
        ? '#status hidden=true'
        : (statusState.exists
            ? `still visible (${statusState.className || 'status'}): "${statusState.text}"`
            : '#status element not found')
    );

    // Check 3: <canvas> exists with non-zero bounding box.
    const canvasInfo = await getCanvasMetrics(cdp, remainingMs());
    record(
      'Canvas dimensions',
      canvasInfo.exists && canvasInfo.width > 0 && canvasInfo.height > 0,
      canvasInfo.exists
        ? `CSS ${canvasInfo.width}x${canvasInfo.height}, buffer ${canvasInfo.bufWidth}x${canvasInfo.bufHeight}`
        : '<canvas> not found'
    );

    // Allow a few animation frames for WebGL2 to paint the initial scene.
    await waitFrames(cdp, 4, remainingMs());
    await delay(250);

    // Check 4: Screenshot is not blank / single solid color.
    const initialPng = await capturePng(cdp, remainingMs());
    if (options.screenshotPath) {
      fs.mkdirSync(path.dirname(options.screenshotPath), { recursive: true });
      fs.writeFileSync(options.screenshotPath, initialPng.buffer);
    }

    try {
      const stats = analyzePngBuffer(initialPng.buffer);
      record(
        'Rendered frame not blank',
        !stats.isSolidOrBlank,
        `${stats.width}x${stats.height}, uniqueColors=${stats.uniqueColors}, maxChannelRange=${stats.maxChannelRange}` +
        (options.screenshotPath ? ` (saved ${path.basename(options.screenshotPath)})` : '')
      );
    } catch (err) {
      record('Rendered frame not blank', false, `PNG decode failed: ${err.message}`);
    }

    // Check 5: manifest.webmanifest fetches with valid JSON containing name, display: "standalone", icons.
    const manifestEval = await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(async () => {
          try {
            const resp = await fetch('./manifest.webmanifest', { cache: 'no-store' });
            const text = await resp.text();
            if (!resp.ok) return { ok: false, reason: 'HTTP ' + resp.status };
            const json = JSON.parse(text);
            const hasName = typeof json.name === 'string' && json.name.trim().length > 0;
            const standalone = json.display === 'standalone';
            const validIcons = Array.isArray(json.icons) && json.icons.length > 0 &&
              json.icons.every((i) => i && typeof i.src === 'string' && i.src.length > 0 && typeof i.sizes === 'string' && i.sizes.length > 0);
            if (!hasName || !standalone || !validIcons) {
              return {
                ok: false,
                reason: 'fields invalid (name=' + JSON.stringify(json.name) + ', display=' + JSON.stringify(json.display) + ', icons=' + (Array.isArray(json.icons) ? json.icons.length : 'none') + ')'
              };
            }
            return { ok: true, name: json.name, display: json.display, iconCount: json.icons.length };
          } catch (err) {
            return { ok: false, reason: String(err) };
          }
        })()`,
        awaitPromise: true,
        returnByValue: true,
      },
      remainingMs()
    );
    const manifest = manifestEval.result?.value || { ok: false, reason: 'No result' };
    record(
      'Web manifest valid',
      manifest.ok === true,
      manifest.ok
        ? `name="${manifest.name}", display="${manifest.display}", icons=${manifest.iconCount}`
        : manifest.reason
    );

    // Check 6: Service Worker registered for sw.js.
    const swInfo = await waitForSwState(cdp, false, Math.min(deadline, Date.now() + 8000), remainingMs);
    record(
      'Service Worker registered',
      swInfo.supported && swInfo.count >= 1 && swInfo.scriptURL.includes('sw.js'),
      swInfo.scriptURL
        ? `${swInfo.state || 'registered'} (${swInfo.scriptURL})`
        : (swInfo.supported ? `registrations=${swInfo.count}` : 'serviceWorker unsupported')
    );

    // Optional WebGL2 cross-driver golden comparisons against D3D11 288x512 baselines.
    let goldenRestoreFailed = false;
    if (options.golden) {
      const titleRefPath = path.join(options.goldenDir, 'title_288x512.png');
      const settingsRefPath = path.join(options.goldenDir, 'settings_288x512.png');
      const starterRefPath = path.join(options.goldenDir, 'starter_picker_288x512.png');
      let goldenRestoreError = null;
      try {
        await cdp.send(
          'Emulation.setEmulatedMedia',
          { features: [{ name: 'prefers-reduced-motion', value: 'reduce' }] },
          remainingMs()
        );
        await cdp.send('Emulation.setDeviceMetricsOverride', GOLDEN_VIEWPORT, remainingMs());
        await waitForPageLoad(
          cdp,
          () => cdp.send('Page.navigate', { url: `${baseUrl}/index.html` }, remainingMs()),
          Math.min(10000, remainingMs())
        );
        const goldenStatus = await waitForStatusHidden(cdp, deadline, remainingMs, () => targetCrashed);
        if (!goldenStatus.exists || !goldenStatus.hidden) {
          throw new Error('Runtime did not initialize during --golden capture');
        }
        await waitFrames(cdp, 4, remainingMs());
        await delay(250);
        const titleGoldenPng = await capturePng(cdp, remainingMs());
        try {
          const cmp = compareWebglGolden(titleGoldenPng.buffer, titleRefPath);
          record('WebGL2 golden (TitleState)', cmp.passed, cmp.detail);
        } catch (err) {
          record('WebGL2 golden (TitleState)', false, err?.message || String(err));
        }

        const goldenMetrics = await getCanvasMetrics(cdp, remainingMs());
        if (!goldenMetrics.exists) {
          throw new Error('Canvas not found during multi-screen --golden capture');
        }
        const tapLogicalRect = async (rect) => {
          const pt = goldenMetrics.logicalToCss(
            rect.x + rect.w * 0.5,
            rect.y + rect.h * 0.5 + goldenMetrics.eh
          );
          await dispatchMouseTap(cdp, pt.x, pt.y, remainingMs());
          return pt;
        };

        // Navigate TitleState -> SettingsState via exact Title button rect.
        let lastFrameDecoded = titleGoldenPng.decoded;
        try {
          const settingsPt = await tapLogicalRect(TITLE_SETTINGS_BTN);
          const settingsTransition = await waitForRegionChange(
            cdp, lastFrameDecoded, null, Date.now() + Math.min(6000, remainingMs()), remainingMs, 0.10
          );
          if (!settingsTransition.changed) {
            throw new Error(
              `TitleState -> SettingsState tap(${Math.round(settingsPt.x)},${Math.round(settingsPt.y)}) did not change frame (${formatTransitionFailureDiff(settingsTransition)})`
            );
          }
          await waitFrames(cdp, 4, remainingMs());
          await delay(250);
          const settingsGoldenPng = await capturePng(cdp, remainingMs());
          lastFrameDecoded = settingsGoldenPng.decoded;
          const settingsCmp = compareWebglGolden(settingsGoldenPng.buffer, settingsRefPath);
          record('WebGL2 golden (SettingsState)', settingsCmp.passed, settingsCmp.detail);

          // Return from SettingsState -> TitleState via BACK button.
          const backPt = await tapLogicalRect(SETTINGS_BACK_BTN);
          const backTransition = await waitForRegionChange(
            cdp, lastFrameDecoded, null, Date.now() + Math.min(6000, remainingMs()), remainingMs, 0.10
          );
          if (!backTransition.changed) {
            throw new Error(
              `SettingsState -> TitleState tap(${Math.round(backPt.x)},${Math.round(backPt.y)}) did not change frame (${formatTransitionFailureDiff(backTransition)})`
            );
          }
          await waitFrames(cdp, 4, remainingMs());
          await delay(150);
          lastFrameDecoded = (await capturePng(cdp, remainingMs())).decoded;
        } catch (err) {
          record('WebGL2 golden (SettingsState)', false, err?.message || String(err));
        }

        // Navigate TitleState -> StarterPickerState via exact Title button rect.
        try {
          const newGamePt = await tapLogicalRect(TITLE_NEW_GAME_BTN);
          const starterTransition = await waitForRegionChange(
            cdp, lastFrameDecoded, null, Date.now() + Math.min(6000, remainingMs()), remainingMs, 0.10
          );
          if (!starterTransition.changed) {
            throw new Error(
              `TitleState -> StarterPickerState tap(${Math.round(newGamePt.x)},${Math.round(newGamePt.y)}) did not change frame (${formatTransitionFailureDiff(starterTransition)})`
            );
          }
          await waitFrames(cdp, 4, remainingMs());
          await delay(250);
          const starterGoldenPng = await capturePng(cdp, remainingMs());
          const starterCmp = compareWebglGolden(starterGoldenPng.buffer, starterRefPath);
          record('WebGL2 golden (StarterPickerState)', starterCmp.passed, starterCmp.detail);
        } catch (err) {
          record('WebGL2 golden (StarterPickerState)', false, err?.message || String(err));
        }
      } catch (err) {
        record('WebGL2 golden (TitleState)', false, err?.message || String(err));
      } finally {
        const restoreErrors = [];
        try {
          await cdp.send('Emulation.setEmulatedMedia', { features: [] }, remainingMs());
        } catch (err) {
          restoreErrors.push(`setEmulatedMedia: ${err?.message || String(err)}`);
        }
        try {
          await cdp.send('Emulation.setDeviceMetricsOverride', VIEWPORT, remainingMs());
        } catch (err) {
          restoreErrors.push(`setDeviceMetricsOverride: ${err?.message || String(err)}`);
        }
        if (options.fullE2e && restoreErrors.length === 0) {
          try {
            await waitForPageLoad(
              cdp,
              () => cdp.send('Page.navigate', { url: `${baseUrl}/index.html` }, remainingMs()),
              Math.min(10000, remainingMs())
            );
            const restoreStatus = await waitForStatusHidden(cdp, deadline, remainingMs, () => targetCrashed);
            if (!restoreStatus.exists || !restoreStatus.hidden) {
              throw new Error(`Runtime did not initialize after --golden teardown (hidden=${restoreStatus.hidden}, class="${restoreStatus.className}")`);
            }
            await waitFrames(cdp, 4, remainingMs());
            await delay(250);
          } catch (err) {
            restoreErrors.push(`reload: ${err?.message || String(err)}`);
          }
        }
        if (restoreErrors.length > 0) {
          goldenRestoreError = restoreErrors.join('; ');
        }
      }
      if (goldenRestoreError) {
        goldenRestoreFailed = true;
        record(
          'WebGL2 golden teardown',
          false,
          `Failed to restore viewport/media after --golden: ${goldenRestoreError}`
        );
      }
    }

    if (options.fullE2e && !goldenRestoreFailed) {
      await runFullE2eChecks({
        cdp,
        cleanTitlePng: initialPng,
        metrics: canvasInfo,
        deadline,
        remainingMs,
        runtimeExceptions,
        consoleErrors,
        logErrors,
        isCrashed: () => targetCrashed,
        hasHeadersCsp,
        getDocumentCspHeader: () => documentCspHeader,
        getCspViolations: () => cspViolations,
        getCspConsoleIssues: () => cspConsoleIssues,
        recordCspViolation,
        setOfflinePhase: (active) => {
          offlinePhase = active;
          startedServer.setOfflineMode(active);
          if (active) {
            offlineSwResponses = 0;
            offlineSwNonCacheResponses.length = 0;
            offlineRuntimeExceptions.length = 0;
            offlineConsoleErrors.length = 0;
            offlineLogErrors.length = 0;
            offlineFailedEssentialRequests.length = 0;
          }
        },
        getOfflineStats: () => ({
          runtimeExceptions: offlineRuntimeExceptions,
          consoleErrors: offlineConsoleErrors,
          logErrors: offlineLogErrors,
          failedEssentialRequests: offlineFailedEssentialRequests,
          swResponses: offlineSwResponses,
          swNonCacheResponses: offlineSwNonCacheResponses,
          serverBlockedRequests: startedServer.getOfflineBlockedRequests(),
          swUpdateChecks: startedServer.getOfflineSwUpdateChecks(),
        }),
        record,
      });
      await runStudioE2eCheck({
        cdp,
        baseUrl,
        deadline,
        remainingMs,
        runtimeExceptions,
        consoleErrors,
        logErrors,
        getCspViolations: () => cspViolations,
        getCspConsoleIssues: () => cspConsoleIssues,
        recordCspViolation,
        getStudioCspHeader: () => studioCspHeader,
        hasStudioHeadersCsp,
        record,
      });
    } else if (!goldenRestoreFailed) {
      // Check 7: Fast default input survival probe on TitleState.
      const tapX = canvasInfo.exists ? canvasInfo.centerX : VIEWPORT.width / 2;
      const tapY = canvasInfo.exists ? canvasInfo.centerY : VIEWPORT.height / 2;
      const preInputExceptions = runtimeExceptions.length;
      const preInputConsoleErrors = consoleErrors.length;

      await dispatchMouseTap(cdp, tapX, tapY, remainingMs());
      await delay(150);
      await dispatchKeyTap(cdp, { key: 'ArrowDown', code: 'ArrowDown', vk: 40 }, remainingMs());
      await delay(100);
      await dispatchKeyTap(cdp, { key: 'Enter', code: 'Enter', text: '\r', vk: 13 }, remainingMs());
      await delay(500);

      const postInputEval = await cdp.send(
        'Runtime.evaluate',
        {
          expression: `(() => {
            const el = document.getElementById('status');
            const hasCanvas = Boolean(document.querySelector('canvas'));
            return {
              hasCanvas,
              statusError: Boolean(el && !el.hidden && (el.className || '').includes('error')),
              statusText: el ? (el.textContent || '').trim() : ''
            };
          })()`,
          returnByValue: true,
        },
        remainingMs()
      );
      const postInput = postInputEval.result?.value || { hasCanvas: false, statusError: true, statusText: 'no response' };
      const newInputExceptions = runtimeExceptions.length - preInputExceptions;
      const newInputConsoleErrors = consoleErrors.length - preInputConsoleErrors;
      const inputOk = !targetCrashed &&
        postInput.hasCanvas &&
        !postInput.statusError &&
        newInputExceptions === 0 &&
        newInputConsoleErrors === 0;
      record(
        'Input tap/key survival',
        inputOk,
        inputOk
          ? `tap(${Math.round(tapX)},${Math.round(tapY)}) + ArrowDown + Enter OK`
          : `crashed=${targetCrashed}, hasCanvas=${postInput.hasCanvas}, statusError=${postInput.statusError} ("${postInput.statusText}"), newExceptions=${newInputExceptions}, newConsoleErrors=${newInputConsoleErrors}`
      );
    }

    // Check 1: Zero runtime exceptions, zero console errors, zero failed essential requests.
    const errorCount = runtimeExceptions.length + consoleErrors.length + failedEssentialRequests.length + logErrors.length;
    const errorParts = [];
    if (runtimeExceptions.length > 0) {
      errorParts.push(`exceptions=${runtimeExceptions.length} [${runtimeExceptions.slice(0, 2).join('; ')}]`);
    }
    if (consoleErrors.length > 0) {
      errorParts.push(`consoleErrors=${consoleErrors.length} [${consoleErrors.slice(0, 2).join('; ')}]`);
    }
    if (failedEssentialRequests.length > 0) {
      errorParts.push(`essentialNet=${failedEssentialRequests.length} [${failedEssentialRequests.slice(0, 2).join('; ')}]`);
    }
    if (logErrors.length > 0) {
      errorParts.push(`logErrors=${logErrors.length} [${logErrors.slice(0, 2).join('; ')}]`);
    }
    if (failedRequests.length > failedEssentialRequests.length) {
      const extra = failedRequests.length - failedEssentialRequests.length;
      errorParts.push(`otherFailedNet=${extra}`);
    }

    record(
      'Zero errors / failed assets',
      errorCount === 0,
      errorCount === 0
        ? (failedRequests.length === 0
            ? '0 exceptions, 0 console errors, 0 failed requests'
            : `0 essential errors (${failedRequests.length} non-essential failed: ${failedRequests.slice(0, 2).join('; ')})`)
        : errorParts.join('; ')
    );
    }
  } finally {
    process.removeListener('SIGINT', onSignal);
    process.removeListener('SIGTERM', onSignal);
    await cleanup();
  }

  const allPassed = printSummary(results, Date.now() - startTime);
  process.exitCode = allPassed ? 0 : 1;
}

run().catch((err) => {
  console.error(`\n[web_e2e_smoke] ERROR: ${err?.message || err}`);
  process.exitCode = 1;
});
