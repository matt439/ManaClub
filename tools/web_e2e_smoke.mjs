#!/usr/bin/env node
/**
 * Zero-dependency Node 22+ CDP Web E2E smoke test for ManaClub.
 *
 * Uses only Node built-ins (node:http, node:fs, node:path, node:os, node:zlib,
 * node:child_process, native global WebSocket) to serve a built web-dist bundle,
 * launch headless Chromium/Edge with SwiftShader WebGL2, and verify runtime,
 * PWA, rendering, and basic input survival at mobile portrait 390x844.
 *
 * Pass --full-e2e to additionally walk the campaign loop into DuelState,
 * verify IndexedDB save/resume persistence across Page.reload, test offline
 * PWA reload via sw.js, dispatch mobile touch-drag gestures, and exercise
 * window.ManaClubBridge clipboard/modal flows.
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
const DEFAULT_TIMEOUT_MS = 30000;
const DEFAULT_FULL_TIMEOUT_MS = 60000;
const VIEWPORT = {
  width: 390,
  height: 844,
  deviceScaleFactor: 2,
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
const STARTER_START_BTN_WITH_BACK = { x: 16, y: 412, w: 256, h: 42 };
const OVERWORLD_HUD_NEXT_BTN = { x: 256, y: 0, w: 32, h: 32 };
// In club rooms, boss occupies (4,2) and member_slots[0] is (2,3) at 32px tiles.
const OVERWORLD_FIRST_MEMBER_TILE = { x: 64, y: 96, w: 32, h: 32 };
const OVERWORLD_DLG_BAND = { x: 8, y: 340, w: 272, h: 160 };
const OVERWORLD_DLG_DUEL_BTN = { x: 16, y: 454, w: 124, h: 42 };
const DUEL_MULL_KEEP_BTN = { x: 30, y: 388, w: 108, h: 38 };

const REQUIRED_SW_CACHE_PATHS = [
  '/',
  '/index.html',
  '/ManaClub.js',
  '/ManaClub.wasm',
  '/ManaClub.data',
  '/manifest.webmanifest',
  '/icon-192.png',
  '/icon-512.png',
  '/apple-touch-icon.png',
];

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
          '  --full-e2e              Run deep campaign, IDBFS reload, offline PWA, touch-drag, and modal checks',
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
    } else {
      throw new Error(`Unknown argument "${arg}". Run with --help for usage.`);
    }
  }

  return {
    dir: path.resolve(dir),
    timeoutMs: timeoutMs ?? (fullE2e ? DEFAULT_FULL_TIMEOUT_MS : DEFAULT_TIMEOUT_MS),
    screenshotPath: screenshotPath ? path.resolve(screenshotPath) : null,
    fullE2e,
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

function startStaticServer(rootDir) {
  const normalizedRoot = path.resolve(rootDir);
  const rootPrefix = normalizedRoot.endsWith(path.sep)
    ? normalizedRoot
    : normalizedRoot + path.sep;

  const server = http.createServer((req, res) => {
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
    res.writeHead(200, {
      'Content-Type': contentType,
      'Content-Length': stat.size,
      'Cache-Control': 'no-cache',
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
      resolve({ server, port: addr.port, baseUrl: `http://127.0.0.1:${addr.port}` });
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
    return { sampled: 0, changed: 0, diffRatio: 1, meanDelta: 255, maxDelta: 255 };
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
    return { sampled: 0, changed: 0, diffRatio: 0, meanDelta: 0, maxDelta: 0 };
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
  };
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

  // Match compute_duel_layout_rects() in game/duel_layout.cpp.
  const duelCenterBarY = 123 + Math.floor(eh * 0.22);
  const duelDragThresholdY = duelCenterBarY + 17;
  const duelBannerBottomY = 292 + Math.floor(eh * 0.78) + 24;
  const duelBottomBarY = 454 + eh;
  const duelHandTopY = duelBannerBottomY + 2;
  const duelHandCenterY = duelHandTopY + Math.max(0, duelBottomBarY - duelHandTopY) * 0.5;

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
    cdp.on('Page.loadEventFired', onLoad);
    timer = setTimeout(onLoad, Math.max(1000, timeoutMs));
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
  await delay(50);
  await cdp.send('Input.dispatchMouseEvent', {
    type: 'mouseReleased',
    x,
    y,
    button: 'left',
    clickCount: 1,
  }, timeoutMs);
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
    ...(keySpec.text !== undefined ? { text: keySpec.text } : {}),
  }, timeoutMs);
  await delay(30);
  await cdp.send('Input.dispatchKeyEvent', {
    type: 'keyUp',
    ...base,
  }, timeoutMs);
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

async function waitForRegionChange(cdp, baselineDecoded, cssRect, stepDeadline, remainingMs, minDiffRatio) {
  let latest = null;
  let lastDiff = { diffRatio: 0, meanDelta: 0, maxDelta: 0 };
  while (Date.now() < stepDeadline) {
    await waitFrames(cdp, 2, remainingMs());
    latest = await capturePng(cdp, remainingMs());
    lastDiff = comparePngRegions(baselineDecoded, latest.decoded, cssRect);
    if (lastDiff.diffRatio >= minDiffRatio) {
      return { changed: true, png: latest, diff: lastDiff };
    }
    await delay(120);
  }
  return { changed: false, png: latest, diff: lastDiff };
}

async function awaitIdbfsSync(cdp, timeoutMs) {
  await cdp.send(
    'Runtime.evaluate',
    {
      expression: `(async () => {
        const deadline = Date.now() + ${Math.max(500, Math.floor(timeoutMs))};
        while (Date.now() < deadline) {
          const ref = globalThis.__labradorIdbfsSync;
          if (!ref) return true;
          if (typeof ref.then === 'function') {
            await Promise.race([ref, new Promise((r) => setTimeout(r, Math.max(50, deadline - Date.now())))]);
            return true;
          }
          if (ref.promise && typeof ref.promise.then === 'function') {
            await Promise.race([ref.promise, new Promise((r) => setTimeout(r, Math.max(50, deadline - Date.now())))]);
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

async function runFullE2eChecks({
  cdp,
  cleanTitlePng,
  metrics,
  deadline,
  remainingMs,
  runtimeExceptions,
  isCrashed,
  setOfflinePhase,
  getOfflineStats,
  record,
}) {
  const stepBudget = (ms) => Math.min(deadline, Date.now() + ms);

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
        `TitleState -> StarterPickerState tap(${Math.round(newGamePt.x)},${Math.round(newGamePt.y)}) did not change frame (diff=${(starterTransition.diff.diffRatio * 100).toFixed(1)}%)`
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
        `StarterPickerState -> ClubOverworldState tap(${Math.round(startPt.x)},${Math.round(startPt.y)}) did not change frame (diff=${(hubTransition.diff.diffRatio * 100).toFixed(1)}%)`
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

    // Wait out the 0.15s ClubOverworldState fade-in, then cycle from Hub into club 0.
    await delay(280);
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
        `ClubOverworldState Hub -> Club 0 tap(${Math.round(nextClubPt.x)},${Math.round(nextClubPt.y)}) did not change frame`
      );
    }

    // Wait out fade-in, tap member_slots[0] tile (2,3), and wait for walk + dialogue panel.
    await delay(300);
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
        `Tapping NPC tile (2,3) at (${Math.round(npcTilePt.x)},${Math.round(npcTilePt.y)}) did not open dialogue panel (diff=${(dialogueTransition.diff.diffRatio * 100).toFixed(1)}%)`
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
        `Dialogue DUEL button tap(${Math.round(duelBtnPt.x)},${Math.round(duelBtnPt.y)}) did not enter DuelState`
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
    await awaitIdbfsSync(cdp, Math.min(3000, remainingMs()));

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
    const touchChanged = midDragDiff.diffRatio >= 0.01 || postDragDiff.diffRatio >= 0.01;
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
      `touchAction="${t.touchAction}", events(start=${t.start},move=${t.move},end=${t.end},cancel=${t.cancel}), diff(mid=${(midDragDiff.diffRatio * 100).toFixed(1)}%,post=${(postDragDiff.diffRatio * 100).toFixed(1)}%), scrollDelta=(${(t.scrollAfterX || 0) - (t.scrollBeforeX || 0)},${(t.scrollAfterY || 0) - (t.scrollBeforeY || 0)}), blank=${postDragStats.isSolidOrBlank}, newExc=${newExceptions}`
    );
  } catch (err) {
    record('Touch-drag & touch-action', false, err?.message || String(err));
  }

  // 3. IndexedDB persistence & Page.reload Resume/Continue rendering.
  try {
    await awaitIdbfsSync(cdp, Math.min(3500, remainingMs()));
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
    const resumedStats = analyzePngBuffer(resumedDuelTransition.png.buffer);

    const dbOk = !reloadedStats.isSolidOrBlank &&
      resumeDiff.diffRatio >= 0.12 &&
      discardDiff.diffRatio >= 0.08 &&
      continueDiff.diffRatio >= 0.08 &&
      resumedDuelTransition.changed &&
      !resumedStats.isSolidOrBlank;
    record(
      'IDBFS reload Resume/Continue',
      dbOk,
      `db="${dbState.dbName}" [save v${saveJson.schema_version}, resume v${resumeJson.schema_version} ${resumeJson.match_state?.phase || '?'}], diff(resume=${(resumeDiff.diffRatio * 100).toFixed(1)}%, discard=${(discardDiff.diffRatio * 100).toFixed(1)}%, continue=${(continueDiff.diffRatio * 100).toFixed(1)}%, resumedDuel=${(resumedDuelTransition.diff.diffRatio * 100).toFixed(1)}%), uniqueColors=${reloadedStats.uniqueColors}`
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
      offErrs.swResponses >= 3;
    record(
      'Offline PWA reload (sw.js)',
      offlineOk,
      `cache="${swReady.cacheName}" (${swReady.cachedPaths.length} entries), swServed=${offErrs.swResponses}, statusHidden=${offlineStatus.hidden}, ${offlineStats.width}x${offlineStats.height}, uniqueColors=${offlineStats.uniqueColors}, offlineExc=${offErrs.runtimeExceptions.length}, offlineConsoleErr=${offErrs.consoleErrors.length}`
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

  // 5. Bridge modal (window.ManaClubBridge.requestPasteText / copyText) and focus return to #canvas.
  try {
    const bridgeSetup = await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const bridge = window.ManaClubBridge;
          const backdrop = document.getElementById('mc-modal-backdrop');
          const textarea = document.getElementById('mc-modal-textarea');
          const submit = document.getElementById('mc-modal-submit');
          const cancel = document.getElementById('mc-modal-cancel');
          const canvas = document.getElementById('canvas');
          if (!bridge || typeof bridge.requestPasteText !== 'function' || typeof bridge.copyText !== 'function') {
            return { ok: false, reason: 'window.ManaClubBridge missing paste/copy methods' };
          }
          if (!backdrop || !textarea || !submit || !cancel || !canvas) {
            return { ok: false, reason: 'Required modal or canvas DOM elements missing' };
          }
          window.__mcE2eCanvasKeys = [];
          window.__mcE2eKeyListener = (event) => {
            window.__mcE2eCanvasKeys.push({ key: event.key, targetId: event.target && event.target.id });
          };
          canvas.addEventListener('keydown', window.__mcE2eKeyListener);
          window.__mcE2ePasteSubmitted = null;
          window.__mcE2ePasteCanceledFired = false;
          bridge.requestPasteText('Import Deck Code', '', (text) => {
            window.__mcE2ePasteSubmitted = text;
          });
          return { ok: true };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    );
    if (!bridgeSetup.result?.value?.ok) {
      throw new Error(bridgeSetup.result?.value?.reason || 'Bridge setup failed');
    }

    await delay(80);
    const openState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => ({
          hidden: document.getElementById('mc-modal-backdrop').hidden,
          activeId: document.activeElement ? document.activeElement.id : '',
          maxLength: document.getElementById('mc-modal-textarea').maxLength,
          keysBefore: (window.__mcE2eCanvasKeys || []).length
        }))()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};

    const pastePayload = 'MC1:E2E_TEST_DECK_CODE';
    await cdp.send('Input.insertText', { text: pastePayload.slice(0, -1) }, remainingMs());
    await dispatchKeyTap(cdp, { key: 'E', code: 'KeyE', text: 'E', vk: 69 }, remainingMs());
    await delay(40);

    const typedState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const val = document.getElementById('mc-modal-textarea').value;
          const leakedKeys = (window.__mcE2eCanvasKeys || []).length;
          document.getElementById('mc-modal-submit').click();
          return {
            val,
            leakedKeys,
            hiddenAfterSubmit: document.getElementById('mc-modal-backdrop').hidden,
            activeAfterSubmit: document.activeElement ? document.activeElement.id : '',
            submitted: window.__mcE2ePasteSubmitted
          };
        })()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};

    // Test Cancel button click on requestPasteText (save import/export payload check).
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
    await delay(80);
    const cancelBtnState = (await cdp.send(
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

    const escPasteState = (await cdp.send(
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
    const postCloseKeyState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => ({
          activeId: document.activeElement ? document.activeElement.id : '',
          arrowKeys: (window.__mcE2eCanvasKeys || []).filter((k) => k.key === 'ArrowDown' && k.targetId === 'canvas').length
        }))()`,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};

    // Exercise copyText fallback modal path (forcing clipboard rejection deterministically if configurable).
    const copyPayload = 'MC1:E2E_COPY_FALLBACK';
    const copyOpenState = (await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(async () => {
          let restore = null;
          try {
            const clip = navigator.clipboard;
            if (clip && typeof clip.writeText === 'function') {
              const desc = Object.getOwnPropertyDescriptor(clip, 'writeText');
              const protoDesc = Object.getOwnPropertyDescriptor(Object.getPrototypeOf(clip), 'writeText');
              try {
                Object.defineProperty(clip, 'writeText', {
                  configurable: true,
                  writable: true,
                  value: () => Promise.reject(new Error('E2E forced fallback'))
                });
                restore = () => {
                  if (desc) Object.defineProperty(clip, 'writeText', desc);
                  else delete clip.writeText;
                };
              } catch (_e) {
                if (protoDesc && protoDesc.configurable) {
                  Object.defineProperty(Object.getPrototypeOf(clip), 'writeText', {
                    configurable: true,
                    writable: true,
                    value: () => Promise.reject(new Error('E2E forced fallback'))
                  });
                  restore = () => Object.defineProperty(Object.getPrototypeOf(clip), 'writeText', protoDesc);
                }
              }
            }
            window.ManaClubBridge.copyText(${JSON.stringify(copyPayload)});
            await new Promise((r) => setTimeout(r, 100));
            const backdrop = document.getElementById('mc-modal-backdrop');
            const textarea = document.getElementById('mc-modal-textarea');
            return {
              opened: backdrop.hidden === false,
              readOnly: textarea.readOnly === true,
              val: textarea.value,
              forcedFallback: Boolean(restore)
            };
          } finally {
            if (restore) {
              try { restore(); } catch (_e) {}
            }
          }
        })()`,
        awaitPromise: true,
        returnByValue: true,
      },
      remainingMs()
    )).result?.value || {};

    let copyClosedByEscape = false;
    let copyActiveAfterEscape = '';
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

    await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const canvas = document.getElementById('canvas');
          if (canvas && window.__mcE2eKeyListener) {
            canvas.removeEventListener('keydown', window.__mcE2eKeyListener);
          }
          delete window.__mcE2eKeyListener;
          delete window.__mcE2eCanvasKeys;
        })()`,
        returnByValue: true,
      },
      remainingMs()
    );

    const issues = [];
    if (openState.hidden !== false) issues.push('paste modal did not open');
    if (openState.maxLength !== 8192) issues.push(`textarea maxLength=${openState.maxLength} (expected 8192)`);
    if (openState.activeId !== 'mc-modal-textarea') issues.push(`open focus="${openState.activeId}"`);
    if (typedState.val !== pastePayload) issues.push(`textarea mismatch="${typedState.val}"`);
    if (typedState.leakedKeys !== 0) issues.push(`keys leaked to canvas while open=${typedState.leakedKeys}`);
    if (!typedState.hiddenAfterSubmit) issues.push('submit did not close modal');
    if (typedState.submitted !== pastePayload) issues.push(`callback got="${typedState.submitted}"`);
    if (typedState.activeAfterSubmit !== 'canvas') issues.push(`submit focus="${typedState.activeAfterSubmit}"`);
    if (!cancelBtnState.closedByCancelBtn || cancelBtnState.cancelBtnFiredSubmit || cancelBtnState.activeAfterCancelBtn !== 'canvas') {
      issues.push(`cancel button check failed (${JSON.stringify(cancelBtnState)})`);
    }
    if (!escPasteState.closedByEscape) issues.push('Escape did not close paste modal');
    if (escPasteState.cancelCallbackFired) issues.push('Escape fired submit callback');
    if (escPasteState.activeAfterEscape !== 'canvas') issues.push(`paste Escape focus="${escPasteState.activeAfterEscape}"`);
    if (postCloseKeyState.arrowKeys < 1) issues.push('ArrowDown did not reach #canvas after close');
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
  } catch (err) {
    record('Bridge modal (paste/copy/focus)', false, err?.message || String(err));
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

  const indexPath = path.join(options.dir, 'index.html');
  if (!fs.existsSync(indexPath)) {
    throw new Error(
      `Web dist index.html not found at "${indexPath}". Pass --dir <path> or build ManaClub_web_dist first.`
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
  let offlineSwResponses = 0;
  const requestUrlById = new Map();
  let targetCrashed = false;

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
      if (params.type === 'error') {
        const text = (params.args || []).map(formatRemoteObject).join(' ');
        if (offlinePhase) {
          offlineConsoleErrors.push(text || 'console.error');
        } else {
          consoleErrors.push(text || 'console.error');
        }
      }
    });

    cdp.on('Log.entryAdded', (params) => {
      const entry = params.entry || {};
      if (entry.level === 'error') {
        if (isBenignFaviconFailure(entry.url, 404) || offlinePhase) {
          return;
        }
        logErrors.push(`${entry.source || 'log'}: ${entry.text || ''}${entry.url ? ` (${entry.url})` : ''}`);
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
      if (offlinePhase && response.fromServiceWorker === true && status >= 200 && status < 400) {
        offlineSwResponses += 1;
      }
      if (status >= 400 && !isBenignFaviconFailure(url, status) && !offlinePhase) {
        const info = `HTTP ${status} ${url}`;
        failedRequests.push(info);
        if (isEssentialRequestUrl(url, baseUrl)) {
          failedEssentialRequests.push(info);
        }
      }
    });

    cdp.on('Network.loadingFailed', (params) => {
      const url = requestUrlById.get(params.requestId) || '';
      if (isBenignFaviconFailure(url) || offlinePhase) {
        return;
      }
      const info = `${params.errorText || 'load failed'} ${url}`.trim();
      failedRequests.push(info);
      if (isEssentialRequestUrl(url, baseUrl)) {
        failedEssentialRequests.push(info);
      }
    });

    await cdp.send('Page.enable', {}, remainingMs());
    await cdp.send('Runtime.enable', {}, remainingMs());
    await cdp.send('Log.enable', {}, remainingMs());
    await cdp.send('Network.enable', {}, remainingMs());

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

    if (options.fullE2e) {
      await runFullE2eChecks({
        cdp,
        cleanTitlePng: initialPng,
        metrics: canvasInfo,
        deadline,
        remainingMs,
        runtimeExceptions,
        isCrashed: () => targetCrashed,
        setOfflinePhase: (active) => {
          offlinePhase = active;
          if (active) offlineSwResponses = 0;
        },
        getOfflineStats: () => ({
          runtimeExceptions: offlineRuntimeExceptions,
          consoleErrors: offlineConsoleErrors,
          swResponses: offlineSwResponses,
        }),
        record,
      });
    } else {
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
