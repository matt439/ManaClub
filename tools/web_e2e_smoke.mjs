#!/usr/bin/env node
/**
 * Zero-dependency Node 22+ CDP Web E2E smoke test for ManaClub.
 *
 * Uses only Node built-ins (node:http, node:fs, node:path, node:os, node:zlib,
 * node:child_process, native global WebSocket) to serve a built web-dist bundle,
 * launch headless Chromium/Edge with SwiftShader WebGL2, and verify runtime,
 * PWA, rendering, and basic input survival at mobile portrait 390x844.
 *
 * Usage:
 *   node tools/web_e2e_smoke.mjs [--dir <path>] [--timeout <ms>] [--screenshot <png_path>]
 */

import { spawn, spawnSync } from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import zlib from 'node:zlib';

const DEFAULT_DIR = 'out/build/wasm-release/web-dist/manaclub';
const DEFAULT_TIMEOUT_MS = 30000;
const VIEWPORT = {
  width: 390,
  height: 844,
  deviceScaleFactor: 2,
  mobile: true,
};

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
  let timeoutMs = DEFAULT_TIMEOUT_MS;
  let screenshotPath = null;

  for (let i = 0; i < argv.length; i += 1) {
    const arg = argv[i];
    if (arg === '--help' || arg === '-h') {
      console.log(
        [
          'Usage: node tools/web_e2e_smoke.mjs [options]',
          '',
          'Options:',
          `  --dir <path>            Web dist directory (default: ${DEFAULT_DIR})`,
          `  --timeout <ms>          Overall wait timeout in ms (default: ${DEFAULT_TIMEOUT_MS})`,
          '  --screenshot <png_path> Optional path to save the captured PNG screenshot',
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
    } else {
      throw new Error(`Unknown argument "${arg}". Run with --help for usage.`);
    }
  }

  return {
    dir: path.resolve(dir),
    timeoutMs,
    screenshotPath: screenshotPath ? path.resolve(screenshotPath) : null,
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
      path.join(os.homedir(), 'Applications', 'Google Chrome.app', 'Contents', 'MacOS', 'Google Chrome'),
      path.join(os.homedir(), 'Applications', 'Microsoft Edge.app', 'Contents', 'MacOS', 'Microsoft Edge')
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
    try {
      server.closeAllConnections?.();
      server.close(() => resolve());
    } catch {
      resolve();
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

function analyzePngBuffer(pngBuffer) {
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
      const i = y * stride + x * bpp;
      let r;
      let g;
      let b;

      if (colorType === 0 || colorType === 4) {
        r = pixels[i];
        g = pixels[i];
        b = pixels[i];
      } else if (colorType === 3) {
        const idx = pixels[i] * 3;
        r = palette ? palette[idx] : pixels[i];
        g = palette ? palette[idx + 1] : pixels[i];
        b = palette ? palette[idx + 2] : pixels[i];
      } else {
        r = pixels[i];
        g = pixels[i + 1];
        b = pixels[i + 2];
      }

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

  const runtimeExceptions = [];
  const consoleErrors = [];
  const logErrors = [];
  const failedRequests = [];
  const failedEssentialRequests = [];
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
      runtimeExceptions.push(message);
    });

    cdp.on('Runtime.consoleAPICalled', (params) => {
      if (params.type === 'error') {
        const text = (params.args || []).map(formatRemoteObject).join(' ');
        consoleErrors.push(text || 'console.error');
      }
    });

    cdp.on('Log.entryAdded', (params) => {
      const entry = params.entry || {};
      if (entry.level === 'error') {
        if (isBenignFaviconFailure(entry.url, 404)) {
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
      if (status >= 400 && !isBenignFaviconFailure(url, status)) {
        const info = `HTTP ${status} ${url}`;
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
      timer = setTimeout(onLoad, Math.min(10000, remainingMs()));
      cdp.send('Page.navigate', { url: `${baseUrl}/index.html` }, remainingMs()).catch((err) => {
        if (!done) {
          done = true;
          cleanup();
          reject(err);
        }
      });
    });

    // Check 2: #status becomes hidden (proving Module.onRuntimeInitialized ran).
    let statusState = { exists: false, hidden: false, className: '', text: '' };
    while (Date.now() < deadline) {
      if (targetCrashed) {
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
      if (statusState.hidden) {
        break;
      }
      if (statusState.className.includes('error')) {
        break;
      }
      await delay(150);
    }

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
    const canvasEval = await cdp.send(
      'Runtime.evaluate',
      {
        expression: `(() => {
          const c = document.querySelector('canvas');
          if (!c) return { exists: false, width: 0, height: 0, bufWidth: 0, bufHeight: 0, centerX: 0, centerY: 0 };
          const r = c.getBoundingClientRect();
          return {
            exists: true,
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
      remainingMs()
    );
    const canvasInfo = canvasEval.result?.value || { exists: false, width: 0, height: 0 };
    record(
      'Canvas dimensions',
      canvasInfo.exists && canvasInfo.width > 0 && canvasInfo.height > 0,
      canvasInfo.exists
        ? `CSS ${canvasInfo.width}x${canvasInfo.height}, buffer ${canvasInfo.bufWidth}x${canvasInfo.bufHeight}`
        : '<canvas> not found'
    );

    // Allow a few animation frames for WebGL2 to paint the initial scene.
    await cdp.send(
      'Runtime.evaluate',
      {
        expression: `new Promise((resolve) => {
          let count = 0;
          function tick() {
            count += 1;
            if (count >= 4) resolve(true);
            else requestAnimationFrame(tick);
          }
          requestAnimationFrame(tick);
        })`,
        awaitPromise: true,
        returnByValue: true,
      },
      remainingMs()
    );
    await delay(250);

    // Check 4: Screenshot is not blank / single solid color.
    const shot = await cdp.send('Page.captureScreenshot', { format: 'png' }, remainingMs());
    const pngBuffer = Buffer.from(shot.data || '', 'base64');
    if (options.screenshotPath) {
      fs.mkdirSync(path.dirname(options.screenshotPath), { recursive: true });
      fs.writeFileSync(options.screenshotPath, pngBuffer);
    }

    try {
      const stats = analyzePngBuffer(pngBuffer);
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
    let swInfo = { supported: false, count: 0, state: '', scriptURL: '' };
    const swDeadline = Math.min(deadline, Date.now() + 8000);
    while (Date.now() < swDeadline) {
      const swEval = await cdp.send(
        'Runtime.evaluate',
        {
          expression: `(async () => {
            if (!('serviceWorker' in navigator)) {
              return { supported: false, count: 0, state: '', scriptURL: '' };
            }
            const regs = await navigator.serviceWorker.getRegistrations();
            for (const reg of regs) {
              const worker = reg.active || reg.waiting || reg.installing;
              const url = worker ? worker.scriptURL : '';
              if (url.includes('sw.js')) {
                return { supported: true, count: regs.length, state: worker.state, scriptURL: url };
              }
            }
            return { supported: true, count: regs.length, state: '', scriptURL: '' };
          })()`,
          awaitPromise: true,
          returnByValue: true,
        },
        remainingMs()
      );
      swInfo = swEval.result?.value || swInfo;
      if (swInfo.count >= 1 && swInfo.scriptURL.includes('sw.js')) {
        break;
      }
      await delay(200);
    }

    record(
      'Service Worker registered',
      swInfo.supported && swInfo.count >= 1 && swInfo.scriptURL.includes('sw.js'),
      swInfo.scriptURL
        ? `${swInfo.state || 'registered'} (${swInfo.scriptURL})`
        : (swInfo.supported ? `registrations=${swInfo.count}` : 'serviceWorker unsupported')
    );

    // Check 7: Synthetic tap on canvas center + ArrowDown/Enter key press survive without crash.
    const tapX = canvasInfo.exists ? canvasInfo.centerX : VIEWPORT.width / 2;
    const tapY = canvasInfo.exists ? canvasInfo.centerY : VIEWPORT.height / 2;
    const preInputExceptions = runtimeExceptions.length;
    const preInputConsoleErrors = consoleErrors.length;

    await cdp.send('Input.dispatchMouseEvent', {
      type: 'mouseMoved',
      x: tapX,
      y: tapY,
      button: 'none',
    }, remainingMs());
    await cdp.send('Input.dispatchMouseEvent', {
      type: 'mousePressed',
      x: tapX,
      y: tapY,
      button: 'left',
      clickCount: 1,
    }, remainingMs());
    await delay(50);
    await cdp.send('Input.dispatchMouseEvent', {
      type: 'mouseReleased',
      x: tapX,
      y: tapY,
      button: 'left',
      clickCount: 1,
    }, remainingMs());

    await delay(150);

    await cdp.send('Input.dispatchKeyEvent', {
      type: 'keyDown',
      key: 'ArrowDown',
      code: 'ArrowDown',
      windowsVirtualKeyCode: 40,
      nativeVirtualKeyCode: 40,
    }, remainingMs());
    await delay(30);
    await cdp.send('Input.dispatchKeyEvent', {
      type: 'keyUp',
      key: 'ArrowDown',
      code: 'ArrowDown',
      windowsVirtualKeyCode: 40,
      nativeVirtualKeyCode: 40,
    }, remainingMs());

    await delay(100);

    await cdp.send('Input.dispatchKeyEvent', {
      type: 'keyDown',
      key: 'Enter',
      code: 'Enter',
      text: '\r',
      windowsVirtualKeyCode: 13,
      nativeVirtualKeyCode: 13,
    }, remainingMs());
    await delay(30);
    await cdp.send('Input.dispatchKeyEvent', {
      type: 'keyUp',
      key: 'Enter',
      code: 'Enter',
      windowsVirtualKeyCode: 13,
      nativeVirtualKeyCode: 13,
    }, remainingMs());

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
