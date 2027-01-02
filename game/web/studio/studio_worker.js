// ES module Web Worker hosting the isolated ManaClubStudioCore WASM module.
// Protocol:
//   Request:  { id, type: 'init' | 'validate' | 'solve_puzzles' | 'quick_balance' | 'scaffold', payload }
//   Response: { id, type, ok, result, error }

let corePromise = null;

async function ensureCore() {
  if (!corePromise) {
    corePromise = (async () => {
      const mod = await import('./ManaClubStudioCore.js');
      const factory = mod && typeof mod.default === 'function' ? mod.default : null;
      if (!factory) {
        throw new Error('ManaClubStudioCore.js did not export a default Emscripten factory.');
      }
      const instance = await factory({
        locateFile: (file) => (file.endsWith('.wasm') ? './ManaClubStudioCore.wasm' : file),
      });
      if (!instance ||
          typeof instance._studio_validate_pack_json !== 'function' ||
          typeof instance._studio_solve_puzzles_json !== 'function' ||
          typeof instance._studio_run_quick_balance_json !== 'function' ||
          typeof instance._studio_scaffold_starter_pack_json !== 'function' ||
          typeof instance._studio_free_string !== 'function' ||
          typeof instance._malloc !== 'function' ||
          typeof instance._free !== 'function') {
        throw new Error('ManaClubStudioCore WASM module is missing required exported C ABI symbols.');
      }
      return instance;
    })();
    corePromise.catch(() => {
      corePromise = null;
    });
  }
  return corePromise;
}

function clampInt(value, min, max, fallback) {
  const num = Number(value);
  if (!Number.isFinite(num)) {
    return fallback;
  }
  return Math.max(min, Math.min(max, Math.trunc(num)));
}

// Allocates UTF-8 string inputs on the WASM heap (avoiding ccall stack overflow
// on multi-MiB pack JSON maps) and always frees both inputs and output buffer.
function callStudioFn(core, fnName, args) {
  const inputPtrs = [];
  try {
    const callArgs = args.map((arg) => {
      if (arg.type === 'string') {
        const text = String(arg.value ?? '');
        const byteLen = core.lengthBytesUTF8(text) + 1;
        const ptr = core._malloc(byteLen);
        if (!ptr) {
          throw new Error(`WASM out of memory allocating ${byteLen} bytes.`);
        }
        inputPtrs.push(ptr);
        core.stringToUTF8(text, ptr, byteLen);
        return ptr;
      }
      return arg.value | 0;
    });

    const outPtr = core[fnName](...callArgs);
    if (!outPtr) {
      throw new Error(`Studio Core returned null from ${fnName}.`);
    }
    try {
      const jsonText = core.UTF8ToString(outPtr);
      return JSON.parse(jsonText);
    } finally {
      core._studio_free_string(outPtr);
    }
  } finally {
    for (let i = 0; i < inputPtrs.length; i += 1) {
      core._free(inputPtrs[i]);
    }
  }
}

function serializeFilesMap(filesMap) {
  if (!filesMap || typeof filesMap !== 'object' || Array.isArray(filesMap)) {
    throw new Error('Expected filesMap object mapping relative paths to JSON strings.');
  }
  return JSON.stringify(filesMap);
}

self.addEventListener('message', async (event) => {
  const msg = event.data || {};
  const id = msg.id;
  const type = msg.type;
  const payload = msg.payload || {};

  try {
    const core = await ensureCore();

    if (type === 'init') {
      self.postMessage({ id, type, ok: true, result: { ready: true } });
      return;
    }

    if (type === 'scaffold') {
      const packId = String(payload.packId ?? '').trim();
      const displayName = String(payload.displayName ?? '').trim();
      const result = callStudioFn(core, '_studio_scaffold_starter_pack_json', [
        { type: 'string', value: packId },
        { type: 'string', value: displayName },
      ]);
      self.postMessage({ id, type, ok: true, result });
      return;
    }

    if (type === 'validate') {
      const filesMapJson = serializeFilesMap(payload.filesMap);
      const result = callStudioFn(core, '_studio_validate_pack_json', [
        { type: 'string', value: filesMapJson },
      ]);
      self.postMessage({ id, type, ok: true, result });
      return;
    }

    if (type === 'solve_puzzles') {
      const filesMapJson = serializeFilesMap(payload.filesMap);
      const maxNodes = clampInt(payload.maxNodes, 1, 200000, 10000);
      const result = callStudioFn(core, '_studio_solve_puzzles_json', [
        { type: 'string', value: filesMapJson },
        { type: 'number', value: maxNodes },
      ]);
      self.postMessage({ id, type, ok: true, result });
      return;
    }

    if (type === 'quick_balance') {
      const filesMapJson = serializeFilesMap(payload.filesMap);
      const gamesPerPair = clampInt(payload.gamesPerPair, 1, 4, 1);
      const maxDecks = clampInt(payload.maxDecks, 2, 8, 4);
      const result = callStudioFn(core, '_studio_run_quick_balance_json', [
        { type: 'string', value: filesMapJson },
        { type: 'number', value: gamesPerPair },
        { type: 'number', value: maxDecks },
      ]);
      self.postMessage({ id, type, ok: true, result });
      return;
    }

    throw new Error(`Unknown studio worker message type: '${String(type)}'.`);
  } catch (err) {
    self.postMessage({
      id,
      type,
      ok: false,
      error: err && err.message ? err.message : String(err),
    });
  }
});
