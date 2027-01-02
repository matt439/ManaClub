// Pure browser STORE/DEFLATE ZIP unpacker & deterministic STORE ZIP builder
// for ManaClub Browser Pack Studio. Zero external dependencies.

const MAX_ZIP_ARCHIVE_BYTES = 24 * 1024 * 1024;
const MAX_ZIP_ENTRIES = 1024;
const MAX_ZIP_ENTRY_BYTES = 8 * 1024 * 1024;
const MAX_ZIP_TOTAL_BYTES = 32 * 1024 * 1024;
const MAX_ZIP_PATH_BYTES = 240;
const MAX_ZIP_PATH_SEGMENTS = 16;
const MAX_ZIP_COMPRESSION_RATIO = 200;
const RATIO_CHECK_MIN_UNCOMPRESSED_BYTES = 64 * 1024;

const MAX_STUDIO_JSON_FILE_BYTES = 4 * 1024 * 1024;
const MAX_STUDIO_JSON_TOTAL_BYTES = 12 * 1024 * 1024;

const EOCD_MIN_SIZE = 22;
const EOCD_MAX_COMMENT = 65535;
const EOCD_TAIL_MAX_BYTES = EOCD_MIN_SIZE + EOCD_MAX_COMMENT;
const CD_HEADER_SIZE = 46;
const LOCAL_HEADER_SIZE = 30;

const SIG_LOCAL_HEADER = 0x04034b50;
const SIG_CENTRAL_DIR = 0x02014b50;
const SIG_EOCD = 0x06054b50;
const SIG_ZIP64_LOCATOR = 0x07064b50;

const FLAG_ENCRYPTED = 0x0001;
const FLAG_STRONG_ENCRYPTED = 0x0040;
const FLAG_UTF8 = 0x0800;
const METHOD_STORE = 0;
const METHOD_DEFLATE = 8;
const EXTRA_ZIP64 = 0x0001;

const UNIX_TYPE_MASK = 0xf000;
const UNIX_S_IFDIR = 0x4000;
const UNIX_S_IFREG = 0x8000;
const UNIX_S_IFLNK = 0xa000;

const WINDOWS_RESERVED_RE = /^(CON|PRN|AUX|NUL|CONIN\$|CONOUT\$|COM[1-9]|LPT[1-9])$/;
const SLUG_RE = /^[a-z0-9_-]{1,64}$/;
const LOCALE_PATH_RE = /^locales\/([a-z0-9_-]{1,32})\.json$/;

export const ALLOWED_STUDIO_ROOT_JSON_FILES = Object.freeze([
  'pack.json',
  'palette.json',
  'cards.json',
  'decks.json',
  'clubs.json',
  'boosters.json',
  'puzzles.json',
  'achievements.json',
  'bounties.json',
  'quests.json',
  'rivals.json',
  'tutorial.json',
  'beats.json',
  'spire.json',
]);

const ALLOWED_ROOT_JSON_SET = new Set(ALLOWED_STUDIO_ROOT_JSON_FILES);
const textEncoder = new TextEncoder();
const textDecoderFatal = new TextDecoder('utf-8', { fatal: true });

let crc32Table = null;

function getCrc32Table() {
  if (!crc32Table) {
    crc32Table = new Uint32Array(256);
    for (let n = 0; n < 256; n += 1) {
      let c = n;
      for (let k = 0; k < 8; k += 1) {
        c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
      }
      crc32Table[n] = c >>> 0;
    }
  }
  return crc32Table;
}

export function crc32(bytes) {
  const table = getCrc32Table();
  let cur = 0xffffffff;
  for (let i = 0; i < bytes.length; i += 1) {
    cur = table[(cur ^ bytes[i]) & 0xff] ^ (cur >>> 8);
  }
  return (cur ^ 0xffffffff) >>> 0;
}

function updateCrc32(crc, bytes) {
  const table = getCrc32Table();
  let cur = crc >>> 0;
  for (let i = 0; i < bytes.length; i += 1) {
    cur = table[(cur ^ bytes[i]) & 0xff] ^ (cur >>> 8);
  }
  return cur >>> 0;
}

function utf8ByteLength(str) {
  return textEncoder.encode(str).byteLength;
}

function basenameOf(relPath) {
  const slash = relPath.lastIndexOf('/');
  return slash >= 0 ? relPath.slice(slash + 1) : relPath;
}

function isWindowsReservedName(segment) {
  const dotIdx = segment.indexOf('.');
  let stem = dotIdx >= 0 ? segment.slice(0, dotIdx) : segment;
  while (stem.length > 0 && stem.charCodeAt(stem.length - 1) === 0x20) {
    stem = stem.slice(0, -1);
  }
  return WINDOWS_RESERVED_RE.test(stem.toUpperCase());
}

export function isValidSlug(value) {
  return typeof value === 'string' && SLUG_RE.test(value);
}

export function isAllowedStudioJsonPath(relPath) {
  if (typeof relPath !== 'string' || !relPath) {
    return false;
  }
  if (ALLOWED_ROOT_JSON_SET.has(relPath)) {
    return true;
  }
  return LOCALE_PATH_RE.test(relPath);
}

export function normalizeSafeZipPath(rawPath) {
  if (typeof rawPath !== 'string' || !rawPath) {
    return null;
  }
  if (utf8ByteLength(rawPath) > MAX_ZIP_PATH_BYTES) {
    return null;
  }
  const first = rawPath.charAt(0);
  if (first === '/' || first === '\\') {
    return null;
  }
  let normalized = '';
  for (let i = 0; i < rawPath.length; i += 1) {
    const ch = rawPath.charAt(i);
    const code = rawPath.charCodeAt(i);
    if (code < 0x20 || code === 0x7f) {
      return null;
    }
    if (ch === ':' || ch === '<' || ch === '>' || ch === '"' ||
        ch === '|' || ch === '?' || ch === '*') {
      return null;
    }
    normalized += (ch === '\\') ? '/' : ch;
  }
  if (normalized.endsWith('/')) {
    return null;
  }
  const parts = normalized.split('/');
  if (parts.length > MAX_ZIP_PATH_SEGMENTS) {
    return null;
  }
  for (let i = 0; i < parts.length; i += 1) {
    const seg = parts[i];
    if (!seg || seg === '.' || seg === '..') {
      return null;
    }
    const last = seg.charAt(seg.length - 1);
    if (last === ' ' || last === '.') {
      return null;
    }
    if (isWindowsReservedName(seg)) {
      return null;
    }
  }
  return normalized;
}

function toAsciiLower(value) {
  return String(value).replace(/[A-Z]/g, (ch) => String.fromCharCode(ch.charCodeAt(0) + 32));
}

function checkNoncanonicalAssetDir(relPath) {
  const slash = relPath.indexOf('/');
  const top = slash >= 0 ? relPath.slice(0, slash) : relPath;
  const topLower = toAsciiLower(top);
  if ((topLower === 'art' && top !== 'art') ||
      (topLower === 'audio' && top !== 'audio') ||
      (topLower === 'locales' && top !== 'locales')) {
    return `Asset directory '${top}' must be exact lowercase '${topLower}/'.`;
  }
  return null;
}

function isAllowedPackExtension(relPath) {
  const base = basenameOf(relPath);
  const dot = base.lastIndexOf('.');
  if (dot <= 0) {
    return false;
  }
  const ext = base.slice(dot);
  return ext === '.json' || ext === '.png' || ext === '.ogg';
}

function hasZip64ExtraField(bytes, offset, length) {
  let pos = 0;
  while (pos + 4 <= length) {
    const id = bytes[offset + pos] | (bytes[offset + pos + 1] << 8);
    const size = bytes[offset + pos + 2] | (bytes[offset + pos + 3] << 8);
    if (id === EXTRA_ZIP64) {
      return true;
    }
    if (size > length - (pos + 4)) {
      return false;
    }
    pos += 4 + size;
  }
  return false;
}

function checkCompressionRatio(compSize, uncompSize, label) {
  if (uncompSize > RATIO_CHECK_MIN_UNCOMPRESSED_BYTES) {
    if (compSize === 0 || uncompSize > compSize * MAX_ZIP_COMPRESSION_RATIO) {
      throw new Error(
        `ZIP entry '${label}' exceeds maximum allowed compression ratio (${MAX_ZIP_COMPRESSION_RATIO}:1).`
      );
    }
  }
}

function concatChunks(chunks, totalBytes) {
  if (chunks.length === 0 || totalBytes === 0) {
    return new Uint8Array(0);
  }
  if (chunks.length === 1 && chunks[0].byteLength === totalBytes) {
    return chunks[0];
  }
  const out = new Uint8Array(totalBytes);
  let offset = 0;
  for (let i = 0; i < chunks.length; i += 1) {
    out.set(chunks[i], offset);
    offset += chunks[i].byteLength;
  }
  return out;
}

function toUint8(chunk) {
  if (chunk instanceof Uint8Array) {
    return chunk;
  }
  if (chunk instanceof ArrayBuffer) {
    return new Uint8Array(chunk);
  }
  if (ArrayBuffer.isView(chunk)) {
    return new Uint8Array(chunk.buffer, chunk.byteOffset, chunk.byteLength);
  }
  return new Uint8Array(0);
}

async function readStoreEntry(file, entry, remainingBudget) {
  if (entry.compSize !== entry.uncompSize) {
    throw new Error(`ZIP STORE entry '${entry.strippedPath}' has mismatched sizes.`);
  }
  if (entry.uncompSize > MAX_ZIP_ENTRY_BYTES) {
    throw new Error(`ZIP entry '${entry.strippedPath}' exceeds 8 MiB per-file limit.`);
  }
  if (entry.uncompSize > remainingBudget) {
    throw new Error('ZIP archive exceeds 32 MiB total uncompressed limit.');
  }
  const slice = file.slice(entry.dataOffset, entry.dataOffset + entry.compSize);
  const buf = await slice.arrayBuffer();
  const data = new Uint8Array(buf);
  if (data.byteLength !== entry.uncompSize) {
    throw new Error(`ZIP STORE entry '${entry.strippedPath}' size mismatch.`);
  }
  if (crc32(data) !== entry.crc32) {
    throw new Error(`CRC-32 mismatch for ZIP entry '${entry.strippedPath}'.`);
  }
  return data;
}

async function inflateDeflateEntry(file, entry, remainingBudget) {
  if (typeof DecompressionStream !== 'function') {
    throw new Error("Browser lacks DecompressionStream('deflate-raw'); use a STORE ZIP.");
  }
  if (entry.uncompSize > MAX_ZIP_ENTRY_BYTES) {
    throw new Error(`ZIP entry '${entry.strippedPath}' exceeds 8 MiB per-file limit.`);
  }
  if (entry.uncompSize > remainingBudget) {
    throw new Error('ZIP archive exceeds 32 MiB total uncompressed limit.');
  }
  checkCompressionRatio(entry.compSize, entry.uncompSize, entry.strippedPath);

  const slice = file.slice(entry.dataOffset, entry.dataOffset + entry.compSize);
  const ds = new DecompressionStream('deflate-raw');
  const reader = slice.stream().pipeThrough(ds).getReader();
  const chunks = [];
  let total = 0;
  let runningCrc = 0xffffffff;

  try {
    while (true) {
      const step = await reader.read();
      if (step.done) {
        break;
      }
      const chunk = toUint8(step.value);
      if (chunk.byteLength === 0) {
        continue;
      }
      const nextTotal = total + chunk.byteLength;
      if (nextTotal > MAX_ZIP_ENTRY_BYTES ||
          nextTotal > entry.uncompSize ||
          nextTotal > remainingBudget) {
        await reader.cancel().catch(() => {});
        throw new Error(`ZIP entry '${entry.strippedPath}' exceeds declared or size limit.`);
      }
      checkCompressionRatio(entry.compSize, nextTotal, entry.strippedPath);
      runningCrc = updateCrc32(runningCrc, chunk);
      chunks.push(chunk);
      total = nextTotal;
    }
  } catch (err) {
    await reader.cancel().catch(() => {});
    throw err;
  }

  if (total !== entry.uncompSize) {
    throw new Error(`ZIP entry '${entry.strippedPath}' inflated size mismatch.`);
  }
  const actualCrc = (runningCrc ^ 0xffffffff) >>> 0;
  if (actualCrc !== entry.crc32) {
    throw new Error(`CRC-32 mismatch for ZIP entry '${entry.strippedPath}'.`);
  }
  return concatChunks(chunks, total);
}

/**
 * Unpacks and validates a ManaClub pack .zip archive in pure browser JS.
 * Supports STORE (method 0) and DEFLATE (method 8 via DecompressionStream).
 * Returns { jsonFiles: Record<string, string>, binaryFiles: Array<{ path, bytes }>, wrapperDir }.
 */
export async function unpackPackZip(file) {
  if (!file || typeof file.size !== 'number') {
    throw new Error('Expected a valid File or Blob.');
  }
  const fileSize = file.size;
  if (fileSize < EOCD_MIN_SIZE) {
    throw new Error('ZIP archive is too small or truncated.');
  }
  if (fileSize > MAX_ZIP_ARCHIVE_BYTES) {
    throw new Error('ZIP archive exceeds maximum size of 24 MiB.');
  }

  const tailStart = Math.max(0, fileSize - EOCD_TAIL_MAX_BYTES);
  const tailBuf = await file.slice(tailStart, fileSize).arrayBuffer();
  const tailView = new DataView(tailBuf);
  const tailLen = tailBuf.byteLength;
  const maxScan = Math.min(tailLen - EOCD_MIN_SIZE, EOCD_MAX_COMMENT);
  const minPos = (tailLen - EOCD_MIN_SIZE) - maxScan;

  let eocdPos = -1;
  for (let pos = tailLen - EOCD_MIN_SIZE; pos >= minPos; pos -= 1) {
    if (tailView.getUint32(pos, true) === SIG_EOCD) {
      const commentLen = tailView.getUint16(pos + 20, true);
      if (commentLen === tailLen - (pos + EOCD_MIN_SIZE)) {
        eocdPos = pos;
        break;
      }
    }
    if (pos === 0) {
      break;
    }
  }
  if (eocdPos < 0) {
    throw new Error('ZIP archive is missing a valid End of Central Directory record.');
  }
  if (eocdPos >= 20 && tailView.getUint32(eocdPos - 20, true) === SIG_ZIP64_LOCATOR) {
    throw new Error('ZIP64 archives are not supported.');
  }

  const diskNum = tailView.getUint16(eocdPos + 4, true);
  const cdDisk = tailView.getUint16(eocdPos + 6, true);
  const entriesOnDisk = tailView.getUint16(eocdPos + 8, true);
  const totalEntries = tailView.getUint16(eocdPos + 10, true);
  const cdSize = tailView.getUint32(eocdPos + 12, true) >>> 0;
  const cdOffset = tailView.getUint32(eocdPos + 16, true) >>> 0;
  const absEocdPos = tailStart + eocdPos;

  if (diskNum !== 0 || cdDisk !== 0 || entriesOnDisk !== totalEntries) {
    throw new Error('Multi-disk ZIP archives are not supported.');
  }
  if (totalEntries === 0xffff || cdSize === 0xffffffff || cdOffset === 0xffffffff) {
    throw new Error('ZIP64 archives are not supported.');
  }
  if (totalEntries > MAX_ZIP_ENTRIES) {
    throw new Error(`ZIP archive contains ${totalEntries} entries (maximum is ${MAX_ZIP_ENTRIES}).`);
  }
  if (cdOffset > absEocdPos || cdSize > absEocdPos - cdOffset) {
    throw new Error('ZIP central directory bounds are invalid.');
  }

  const cdBuf = await file.slice(cdOffset, cdOffset + cdSize).arrayBuffer();
  const cdBytes = new Uint8Array(cdBuf);
  const cdView = new DataView(cdBuf);

  let cdPos = 0;
  let headerTotal = 0;
  const rawEntries = [];
  const dirEntries = [];

  for (let i = 0; i < totalEntries; i += 1) {
    if (cdPos + CD_HEADER_SIZE > cdSize) {
      throw new Error('ZIP central directory entry is truncated.');
    }
    if (cdView.getUint32(cdPos, true) !== SIG_CENTRAL_DIR) {
      throw new Error('ZIP central directory entry has an invalid signature.');
    }
    const versionMadeBy = cdView.getUint16(cdPos + 4, true);
    const flags = cdView.getUint16(cdPos + 8, true);
    const method = cdView.getUint16(cdPos + 10, true);
    const entryCrc = cdView.getUint32(cdPos + 16, true) >>> 0;
    const compSize = cdView.getUint32(cdPos + 20, true) >>> 0;
    const uncompSize = cdView.getUint32(cdPos + 24, true) >>> 0;
    const nameLen = cdView.getUint16(cdPos + 28, true);
    const extraLen = cdView.getUint16(cdPos + 30, true);
    const commentLen = cdView.getUint16(cdPos + 32, true);
    const diskStart = cdView.getUint16(cdPos + 34, true);
    const externalAttr = cdView.getUint32(cdPos + 38, true) >>> 0;
    const localOffset = cdView.getUint32(cdPos + 42, true) >>> 0;

    const varLen = nameLen + extraLen + commentLen;
    if (cdPos + CD_HEADER_SIZE + varLen > cdSize) {
      throw new Error('ZIP central directory variable fields are truncated.');
    }
    const rawName = textDecoderFatal.decode(
      cdBytes.subarray(cdPos + CD_HEADER_SIZE, cdPos + CD_HEADER_SIZE + nameLen)
    );
    if (diskStart !== 0) {
      throw new Error('Multi-disk ZIP entries are not supported.');
    }
    if (compSize === 0xffffffff || uncompSize === 0xffffffff || localOffset === 0xffffffff ||
        hasZip64ExtraField(cdBytes, cdPos + CD_HEADER_SIZE + nameLen, extraLen)) {
      throw new Error('ZIP64 entries are not supported.');
    }
    if ((flags & (FLAG_ENCRYPTED | FLAG_STRONG_ENCRYPTED)) !== 0) {
      throw new Error(`Encrypted ZIP entry '${rawName}' is not supported.`);
    }

    const unixType = (externalAttr >>> 16) & UNIX_TYPE_MASK;
    if (unixType === UNIX_S_IFLNK) {
      throw new Error(`Symlink entry '${rawName}' is not allowed.`);
    }
    const madeByOs = (versionMadeBy >>> 8) & 0xff;
    if ((madeByOs === 3 || madeByOs === 19) &&
        unixType !== 0 && unixType !== UNIX_S_IFREG && unixType !== UNIX_S_IFDIR) {
      throw new Error(`Special filesystem entry '${rawName}' is not allowed.`);
    }

    const lastCh = rawName.charAt(rawName.length - 1);
    const isDir = lastCh === '/' || lastCh === '\\' || unixType === UNIX_S_IFDIR;
    if (isDir) {
      const safeDir = normalizeSafeZipPath(rawName.replace(/[\\/]+$/, ''));
      if (!safeDir) {
        throw new Error(`Unsafe directory path '${rawName}' in ZIP archive.`);
      }
      if (uncompSize !== 0 || method !== METHOD_STORE) {
        throw new Error(`Malformed directory entry '${safeDir}' in ZIP archive.`);
      }
      dirEntries.push(safeDir);
      cdPos += CD_HEADER_SIZE + varLen;
      continue;
    }

    const normPath = normalizeSafeZipPath(rawName);
    if (!normPath) {
      throw new Error(`Unsafe path '${rawName}' in ZIP archive.`);
    }
    if (!isAllowedPackExtension(normPath)) {
      throw new Error(`Disallowed extension in '${normPath}' (allowed: lowercase .json, .png, .ogg).`);
    }
    if (method !== METHOD_STORE && method !== METHOD_DEFLATE) {
      throw new Error(`Unsupported compression method ${method} for '${normPath}'.`);
    }
    if (uncompSize > MAX_ZIP_ENTRY_BYTES) {
      throw new Error(`ZIP entry '${normPath}' exceeds 8 MiB per-file limit.`);
    }
    if (uncompSize > MAX_ZIP_TOTAL_BYTES - headerTotal) {
      throw new Error('ZIP archive exceeds 32 MiB total uncompressed limit.');
    }
    if (method === METHOD_DEFLATE) {
      checkCompressionRatio(compSize, uncompSize, normPath);
    }
    headerTotal += uncompSize;
    if (localOffset > cdOffset || cdOffset - localOffset < LOCAL_HEADER_SIZE) {
      throw new Error(`ZIP local header offset out of bounds for '${normPath}'.`);
    }
    rawEntries.push({
      normalizedPath: normPath,
      strippedPath: normPath,
      method,
      crc32: entryCrc,
      compSize,
      uncompSize,
      localOffset,
      dataOffset: 0,
      localEnd: 0,
    });
    cdPos += CD_HEADER_SIZE + varLen;
  }

  const manifests = rawEntries.filter((e) => toAsciiLower(basenameOf(e.normalizedPath)) === 'pack.json');
  if (manifests.length !== 1) {
    throw new Error(manifests.length === 0 ? 'ZIP archive is missing pack.json.' : 'ZIP archive contains multiple pack.json files.');
  }
  const manifestPath = manifests[0].normalizedPath;
  if (basenameOf(manifestPath) !== 'pack.json') {
    throw new Error(`Pack manifest must be exact lowercase 'pack.json' (found '${manifestPath}').`);
  }

  let wrapperDir = '';
  const firstSlash = manifestPath.indexOf('/');
  if (firstSlash >= 0) {
    if (manifestPath.indexOf('/', firstSlash + 1) >= 0) {
      throw new Error(`pack.json must be at root or inside a single top-level directory (found '${manifestPath}').`);
    }
    wrapperDir = manifestPath.slice(0, firstSlash);
  }
  const wrapperPrefix = wrapperDir ? `${wrapperDir}/` : '';

  for (const dirPath of dirEntries) {
    let strippedDir = null;
    if (!wrapperPrefix) {
      strippedDir = dirPath;
    } else if (dirPath.startsWith(wrapperPrefix) && dirPath.length > wrapperPrefix.length) {
      strippedDir = dirPath.slice(wrapperPrefix.length);
    }
    if (strippedDir) {
      const dirErr = checkNoncanonicalAssetDir(strippedDir);
      if (dirErr) {
        throw new Error(dirErr);
      }
    }
  }

  const seenPathsLower = new Set();
  for (const entry of rawEntries) {
    if (wrapperPrefix) {
      if (!entry.normalizedPath.startsWith(wrapperPrefix)) {
        throw new Error(`ZIP entry '${entry.normalizedPath}' lies outside top-level directory '${wrapperDir}/'.`);
      }
      entry.strippedPath = entry.normalizedPath.slice(wrapperPrefix.length);
    }
    const safeStripped = normalizeSafeZipPath(entry.strippedPath);
    if (!safeStripped) {
      throw new Error(`Unsafe stripped path '${entry.strippedPath}' in ZIP archive.`);
    }
    entry.strippedPath = safeStripped;
    const dirErr = checkNoncanonicalAssetDir(safeStripped);
    if (dirErr) {
      throw new Error(dirErr);
    }
    const lowerKey = toAsciiLower(safeStripped);
    if (seenPathsLower.has(lowerKey)) {
      throw new Error(`Duplicate path '${safeStripped}' in ZIP archive.`);
    }
    seenPathsLower.add(lowerKey);
  }

  // Validate every entry's local file header and reject overlapping ranges before extraction.
  const intervals = [];
  for (const entry of rawEntries) {
    const lhBuf = await file.slice(entry.localOffset, entry.localOffset + LOCAL_HEADER_SIZE).arrayBuffer();
    if (lhBuf.byteLength !== LOCAL_HEADER_SIZE) {
      throw new Error(`Truncated local header for '${entry.strippedPath}'.`);
    }
    const lhView = new DataView(lhBuf);
    if (lhView.getUint32(0, true) !== SIG_LOCAL_HEADER) {
      throw new Error(`Invalid local header signature for '${entry.strippedPath}'.`);
    }
    const lhFlags = lhView.getUint16(6, true);
    const lhMethod = lhView.getUint16(8, true);
    const lhNameLen = lhView.getUint16(26, true);
    const lhExtraLen = lhView.getUint16(28, true);
    if ((lhFlags & (FLAG_ENCRYPTED | FLAG_STRONG_ENCRYPTED)) !== 0) {
      throw new Error(`Encrypted ZIP local header is not supported: '${entry.strippedPath}'.`);
    }
    if (lhMethod !== entry.method) {
      throw new Error(`ZIP compression method mismatch for '${entry.strippedPath}'.`);
    }
    const lhVar = lhNameLen + lhExtraLen;
    if (lhVar > cdOffset - (entry.localOffset + LOCAL_HEADER_SIZE)) {
      throw new Error(`ZIP local file header fields are truncated for '${entry.strippedPath}'.`);
    }
    const dataOffset = entry.localOffset + LOCAL_HEADER_SIZE + lhVar;
    if (entry.compSize > cdOffset - dataOffset) {
      throw new Error(`ZIP entry '${entry.strippedPath}' extends beyond central directory.`);
    }
    entry.dataOffset = dataOffset;
    entry.localEnd = dataOffset + entry.compSize;
    intervals.push([entry.localOffset, entry.localEnd]);
  }

  intervals.sort((a, b) => a[0] - b[0]);
  for (let i = 1; i < intervals.length; i += 1) {
    if (intervals[i][0] < intervals[i - 1][1]) {
      throw new Error('ZIP archive contains overlapping entry ranges.');
    }
  }

  const jsonFiles = {};
  const binaryFiles = [];
  let remainingBudget = MAX_ZIP_TOTAL_BYTES;
  let jsonTotalBytes = 0;

  for (const entry of rawEntries) {
    const bytes = entry.method === METHOD_STORE
      ? await readStoreEntry(file, entry, remainingBudget)
      : await inflateDeflateEntry(file, entry, remainingBudget);
    remainingBudget -= bytes.byteLength;

    if (isAllowedStudioJsonPath(entry.strippedPath)) {
      if (bytes.byteLength > MAX_STUDIO_JSON_FILE_BYTES) {
        throw new Error(`JSON file '${entry.strippedPath}' exceeds 4 MiB Studio Core limit.`);
      }
      jsonTotalBytes += bytes.byteLength;
      if (jsonTotalBytes > MAX_STUDIO_JSON_TOTAL_BYTES) {
        throw new Error('Total pack JSON size exceeds 12 MiB Studio Core limit.');
      }
      const text = textDecoderFatal.decode(bytes);
      jsonFiles[entry.strippedPath] = text;
    } else {
      binaryFiles.push({ path: entry.strippedPath, bytes });
    }
  }

  if (!Object.prototype.hasOwnProperty.call(jsonFiles, 'pack.json')) {
    throw new Error('ZIP archive is missing pack.json.');
  }

  return { jsonFiles, binaryFiles, wrapperDir };
}

/**
 * Deterministic STORE (uncompressed) ZIP archive builder.
 * Entries are sorted lexicographically by normalized UTF-8 path with fixed
 * DOS timestamp (1980-01-01 00:00:00) for reproducible output.
 */
export function buildDeterministicZip(entries) {
  if (!Array.isArray(entries) || entries.length === 0) {
    throw new Error('Cannot build an empty ZIP archive.');
  }
  if (entries.length > MAX_ZIP_ENTRIES) {
    throw new Error(`ZIP archive contains ${entries.length} entries (maximum is ${MAX_ZIP_ENTRIES}).`);
  }

  const normalized = [];
  const seen = new Set();
  let totalDataBytes = 0;
  for (const item of entries) {
    const safePath = normalizeSafeZipPath(item?.path);
    if (!safePath) {
      throw new Error(`Refusing to pack unsafe ZIP path: '${item?.path}'.`);
    }
    const lowerKey = toAsciiLower(safePath);
    if (seen.has(lowerKey)) {
      throw new Error(`Duplicate ZIP entry path: '${safePath}'.`);
    }
    seen.add(lowerKey);
    const dataBytes = typeof item.data === 'string'
      ? textEncoder.encode(item.data)
      : toUint8(item.data);
    if (dataBytes.byteLength > MAX_ZIP_ENTRY_BYTES) {
      throw new Error(`Entry '${safePath}' exceeds 8 MiB per-file ZIP limit.`);
    }
    if (dataBytes.byteLength > MAX_ZIP_TOTAL_BYTES - totalDataBytes) {
      throw new Error('ZIP archive exceeds 32 MiB total uncompressed limit.');
    }
    totalDataBytes += dataBytes.byteLength;
    normalized.push({
      path: safePath,
      nameBytes: textEncoder.encode(safePath),
      dataBytes,
      crc: crc32(dataBytes),
    });
  }

  normalized.sort((a, b) => (a.path < b.path ? -1 : a.path > b.path ? 1 : 0));

  const localParts = [];
  const centralParts = [];
  let offset = 0;

  for (const entry of normalized) {
    const size = entry.dataBytes.byteLength >>> 0;
    const nameLen = entry.nameBytes.byteLength;

    const localHeader = new Uint8Array(LOCAL_HEADER_SIZE + nameLen);
    const lv = new DataView(localHeader.buffer);
    lv.setUint32(0, SIG_LOCAL_HEADER, true);
    lv.setUint16(4, 20, true);          // version needed: 2.0
    lv.setUint16(6, FLAG_UTF8, true);   // UTF-8 filename flag
    lv.setUint16(8, METHOD_STORE, true);
    lv.setUint16(10, 0x0000, true);     // DOS time 00:00:00
    lv.setUint16(12, 0x0021, true);     // DOS date 1980-01-01
    lv.setUint32(14, entry.crc, true);
    lv.setUint32(18, size, true);
    lv.setUint32(22, size, true);
    lv.setUint16(26, nameLen, true);
    lv.setUint16(28, 0, true);
    localHeader.set(entry.nameBytes, LOCAL_HEADER_SIZE);

    localParts.push(localHeader, entry.dataBytes);

    const centralHeader = new Uint8Array(CD_HEADER_SIZE + nameLen);
    const cv = new DataView(centralHeader.buffer);
    cv.setUint32(0, SIG_CENTRAL_DIR, true);
    cv.setUint16(4, 20, true);          // version made by: 2.0 (DOS)
    cv.setUint16(6, 20, true);          // version needed: 2.0
    cv.setUint16(8, FLAG_UTF8, true);
    cv.setUint16(10, METHOD_STORE, true);
    cv.setUint16(12, 0x0000, true);
    cv.setUint16(14, 0x0021, true);
    cv.setUint32(16, entry.crc, true);
    cv.setUint32(20, size, true);
    cv.setUint32(24, size, true);
    cv.setUint16(28, nameLen, true);
    cv.setUint16(30, 0, true);          // extra length
    cv.setUint16(32, 0, true);          // comment length
    cv.setUint16(34, 0, true);          // disk start
    cv.setUint16(36, 0, true);          // internal attr
    cv.setUint32(38, 0, true);          // external attr
    cv.setUint32(42, offset >>> 0, true);
    centralHeader.set(entry.nameBytes, CD_HEADER_SIZE);
    centralParts.push(centralHeader);

    offset += localHeader.byteLength + size;
  }

  let cdSize = 0;
  for (const part of centralParts) {
    cdSize += part.byteLength;
  }

  const eocd = new Uint8Array(EOCD_MIN_SIZE);
  const ev = new DataView(eocd.buffer);
  ev.setUint32(0, SIG_EOCD, true);
  ev.setUint16(4, 0, true);
  ev.setUint16(6, 0, true);
  ev.setUint16(8, normalized.length, true);
  ev.setUint16(10, normalized.length, true);
  ev.setUint32(12, cdSize >>> 0, true);
  ev.setUint32(16, offset >>> 0, true);
  ev.setUint16(20, 0, true);

  const totalBytes = offset + cdSize + EOCD_MIN_SIZE;
  if (totalBytes > MAX_ZIP_ARCHIVE_BYTES) {
    throw new Error('ZIP archive exceeds maximum size of 24 MiB.');
  }
  return concatChunks([...localParts, ...centralParts, eocd], totalBytes);
}
