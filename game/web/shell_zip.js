// Lazy-loaded streaming ZIP validator & extractor for ManaClub web pack imports.
// Matches C++ validation rules in game/zip_import.cpp exactly.

const MAX_ZIP_ARCHIVE_BYTES = 24 * 1024 * 1024;
const MAX_ZIP_ENTRIES = 1024;
const MAX_ZIP_ENTRY_BYTES = 8 * 1024 * 1024;
const MAX_ZIP_TOTAL_BYTES = 32 * 1024 * 1024;
const MAX_ZIP_PATH_BYTES = 240;
const MAX_ZIP_PATH_SEGMENTS = 16;
const MAX_ZIP_COMPRESSION_RATIO = 200;
const RATIO_CHECK_MIN_UNCOMPRESSED_BYTES = 64 * 1024;

const EOCD_MIN_SIZE = 22;
const EOCD_MAX_COMMENT = 65535;
const EOCD_TAIL_MAX_BYTES = EOCD_MIN_SIZE + EOCD_MAX_COMMENT; // 65557
const CD_HEADER_SIZE = 46;
const LOCAL_HEADER_SIZE = 30;

const SIG_LOCAL_HEADER = 0x04034b50;
const SIG_CENTRAL_DIR = 0x02014b50;
const SIG_EOCD = 0x06054b50;
const SIG_ZIP64_LOCATOR = 0x07064b50;

const FLAG_ENCRYPTED = 0x0001;
const FLAG_STRONG_ENCRYPTED = 0x0040;
const METHOD_STORE = 0;
const METHOD_DEFLATE = 8;
const EXTRA_ZIP64 = 0x0001;

const UNIX_TYPE_MASK = 0xf000;
const UNIX_S_IFDIR = 0x4000;
const UNIX_S_IFREG = 0x8000;
const UNIX_S_IFLNK = 0xa000;

const MAX_ZIP_LABEL_CHARS = 64;
const MAX_TOAST_TEXT_CHARS = 180;
const CONTROL_AND_BIDI_RE = /[\u0000-\u001f\u007f-\u009f\u061c\u200e\u200f\u202a-\u202e\u2066-\u2069]+/g;
const WINDOWS_RESERVED_RE = /^(CON|PRN|AUX|NUL|CONIN\$|CONOUT\$|COM[1-9]|LPT[1-9])$/;

const PACKS_ROOT = "/save/ManaClub/packs";

let crc32Table = null;
let zipImportNonce = 0;

function sanitizeDisplayText(text, maxChars) {
  if (text === undefined || text === null) {
    return "";
  }
  const limit = (typeof maxChars === "number" && maxChars > 0) ? maxChars : MAX_TOAST_TEXT_CHARS;
  let cleaned = String(text)
    .replace(CONTROL_AND_BIDI_RE, " ")
    .replace(/\s+/g, " ")
    .trim();
  if (cleaned.length > limit) {
    let cut = limit;
    const code = cleaned.charCodeAt(cut - 1);
    if (code >= 0xd800 && code <= 0xdbff) {
      cut -= 1;
    }
    cleaned = cleaned.slice(0, cut).trim();
  }
  return cleaned;
}

function formatZipEntryLabel(rawName) {
  return sanitizeDisplayText(rawName, MAX_ZIP_LABEL_CHARS) || "(invalid)";
}

function utf8ByteLength(str) {
  if (typeof TextEncoder === "function") {
    return new TextEncoder().encode(str).length;
  }
  let bytes = 0;
  for (let i = 0; i < str.length; i += 1) {
    const code = str.charCodeAt(i);
    if (code < 0x80) {
      bytes += 1;
    } else if (code < 0x800) {
      bytes += 2;
    } else if (code >= 0xd800 && code <= 0xdbff && i + 1 < str.length) {
      const next = str.charCodeAt(i + 1);
      if (next >= 0xdc00 && next <= 0xdfff) {
        bytes += 4;
        i += 1;
      } else {
        bytes += 3;
      }
    } else {
      bytes += 3;
    }
  }
  return bytes;
}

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

function updateCrc32(crc, bytes) {
  const table = getCrc32Table();
  let cur = crc >>> 0;
  for (let i = 0; i < bytes.length; i += 1) {
    cur = table[(cur ^ bytes[i]) & 0xff] ^ (cur >>> 8);
  }
  return cur >>> 0;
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

function isWindowsReservedName(segment) {
  const dotIdx = segment.indexOf(".");
  let stem = dotIdx >= 0 ? segment.slice(0, dotIdx) : segment;
  while (stem.length > 0 && stem.charCodeAt(stem.length - 1) === 0x20) {
    stem = stem.slice(0, -1);
  }
  return WINDOWS_RESERVED_RE.test(stem.toUpperCase());
}

function basenameOf(relPath) {
  const slash = relPath.lastIndexOf("/");
  return slash >= 0 ? relPath.slice(slash + 1) : relPath;
}

function toAsciiLower(str) {
  let out = "";
  for (let i = 0; i < str.length; i += 1) {
    const code = str.charCodeAt(i);
    if (code >= 0x41 && code <= 0x5a) {
      out += String.fromCharCode(code + 32);
    } else {
      out += str.charAt(i);
    }
  }
  return out;
}

function normalizeSafeZipPath(rawPath) {
  if (typeof rawPath !== "string" || !rawPath) {
    return null;
  }
  if (utf8ByteLength(rawPath) > MAX_ZIP_PATH_BYTES) {
    return null;
  }
  const first = rawPath.charAt(0);
  if (first === "/" || first === "\\") {
    return null;
  }
  let normalized = "";
  for (let i = 0; i < rawPath.length; i += 1) {
    const ch = rawPath.charAt(i);
    const code = rawPath.charCodeAt(i);
    if (code < 0x20 || code === 0x7f) {
      return null;
    }
    if (ch === ":" || ch === "<" || ch === ">" || ch === "\"" ||
        ch === "|" || ch === "?" || ch === "*") {
      return null;
    }
    normalized += (ch === "\\") ? "/" : ch;
  }
  if (normalized.charAt(normalized.length - 1) === "/") {
    return null;
  }
  const parts = normalized.split("/");
  if (parts.length > MAX_ZIP_PATH_SEGMENTS) {
    return null;
  }
  for (let p = 0; p < parts.length; p += 1) {
    const seg = parts[p];
    if (!seg || seg === "." || seg === "..") {
      return null;
    }
    const lastCh = seg.charAt(seg.length - 1);
    if (lastCh === " " || lastCh === ".") {
      return null;
    }
    if (isWindowsReservedName(seg)) {
      return null;
    }
  }
  return normalized;
}

// Strict case-sensitive lowercase extension allowlist matching zip_import.cpp.
function isAllowedPackExtension(relPath) {
  const base = basenameOf(relPath);
  if (!base) {
    return false;
  }
  const dot = base.lastIndexOf(".");
  if (dot <= 0) {
    return false;
  }
  const ext = base.slice(dot);
  return ext === ".json" || ext === ".png" || ext === ".ogg";
}

function checkNoncanonicalAssetDir(relPath) {
  const slash = relPath.indexOf("/");
  const top = slash >= 0 ? relPath.slice(0, slash) : relPath;
  const topLower = toAsciiLower(top);
  if ((topLower === "art" && top !== "art") ||
      (topLower === "audio" && top !== "audio")) {
    return (
      "Asset directory '" + formatZipEntryLabel(top) + "' in '" +
      formatZipEntryLabel(relPath) + "' must be exact lowercase '" +
      topLower + "/'."
    );
  }
  return null;
}

function checkCompressionRatio(compSize, uncompSize, entryLabel) {
  if (uncompSize > RATIO_CHECK_MIN_UNCOMPRESSED_BYTES) {
    if (compSize === 0 || uncompSize > compSize * MAX_ZIP_COMPRESSION_RATIO) {
      throw new Error(
        "ZIP entry '" + entryLabel +
        "' exceeds maximum allowed compression ratio (" +
        MAX_ZIP_COMPRESSION_RATIO + ":1)."
      );
    }
  }
}

function readBlobSliceArrayBuffer(blob) {
  if (typeof blob.arrayBuffer === "function") {
    return blob.arrayBuffer();
  }
  return new Promise((resolve, reject) => {
    const reader = new FileReader();
    reader.onload = () => {
      if (reader.result instanceof ArrayBuffer) {
        resolve(reader.result);
      } else {
        reject(new Error("Could not read ZIP file bytes."));
      }
    };
    reader.onerror = () => {
      reject(reader.error || new Error("Failed to read ZIP file."));
    };
    reader.readAsArrayBuffer(blob);
  });
}

function concatenateAndReleaseChunks(chunks, totalBytes) {
  if (chunks.length === 0 || totalBytes === 0) {
    return new Uint8Array(0);
  }
  if (chunks.length === 1 && chunks[0].byteLength === totalBytes) {
    const only = chunks[0];
    chunks[0] = null;
    return only;
  }
  const out = new Uint8Array(totalBytes);
  let offset = 0;
  for (let i = 0; i < chunks.length; i += 1) {
    const part = chunks[i];
    out.set(part, offset);
    offset += part.byteLength;
    chunks[i] = null;
  }
  return out;
}

function normalizeChunkToUint8(chunk) {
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

async function readStoreEntryBounded(file, entry, remainingBudget) {
  const entryLabel = formatZipEntryLabel(entry.strippedPath);
  if (entry.compSize !== entry.uncompSize) {
    throw new Error(
      "ZIP STORE entry '" + entryLabel + "' has mismatched compressed (" +
      entry.compSize + ") and uncompressed (" + entry.uncompSize + ") sizes."
    );
  }
  if (entry.uncompSize > MAX_ZIP_ENTRY_BYTES) {
    throw new Error("ZIP entry '" + entryLabel + "' exceeds 8 MiB per-file limit.");
  }
  if (entry.uncompSize > remainingBudget) {
    throw new Error("ZIP archive exceeds 32 MiB total uncompressed limit.");
  }
  if (entry.compSize === 0) {
    if (entry.crc32 !== 0) {
      throw new Error("CRC-32 mismatch for ZIP entry '" + entryLabel + "'.");
    }
    return new Uint8Array(0);
  }

  const slice = file.slice(entry.dataOffset, entry.dataOffset + entry.compSize);
  let crc = 0xffffffff;
  let total = 0;

  if (typeof slice.stream === "function") {
    const reader = slice.stream().getReader();
    const chunks = [];
    try {
      while (true) {
        const step = await reader.read();
        if (step.done) {
          break;
        }
        const chunk = normalizeChunkToUint8(step.value);
        if (chunk.byteLength === 0) {
          continue;
        }
        if (total + chunk.byteLength > MAX_ZIP_ENTRY_BYTES ||
            total + chunk.byteLength > entry.uncompSize ||
            total + chunk.byteLength > remainingBudget) {
          await reader.cancel().catch(() => {});
          throw new Error(
            "ZIP entry '" + entryLabel + "' exceeds declared or size limit."
          );
        }
        crc = updateCrc32(crc, chunk);
        chunks.push(chunk);
        total += chunk.byteLength;
      }
    } catch (err) {
      await reader.cancel().catch(() => {});
      throw err;
    }
    if (total !== entry.uncompSize) {
      throw new Error(
        "ZIP STORE entry '" + entryLabel + "' size (" + total +
        ") does not match header (" + entry.uncompSize + ")."
      );
    }
    const actualCrc = (crc ^ 0xffffffff) >>> 0;
    if (actualCrc !== entry.crc32) {
      throw new Error("CRC-32 mismatch for ZIP entry '" + entryLabel + "'.");
    }
    return concatenateAndReleaseChunks(chunks, total);
  }

  const buf = await readBlobSliceArrayBuffer(slice);
  const data = new Uint8Array(buf);
  if (data.byteLength !== entry.uncompSize) {
    throw new Error(
      "ZIP STORE entry '" + entryLabel + "' size (" + data.byteLength +
      ") does not match header (" + entry.uncompSize + ")."
    );
  }
  crc = updateCrc32(crc, data);
  const actualCrc = (crc ^ 0xffffffff) >>> 0;
  if (actualCrc !== entry.crc32) {
    throw new Error("CRC-32 mismatch for ZIP entry '" + entryLabel + "'.");
  }
  return data;
}

async function inflateDeflateEntryBounded(file, entry, remainingBudget) {
  const entryLabel = formatZipEntryLabel(entry.strippedPath);
  if (typeof DecompressionStream !== "function") {
    throw new Error(
      "Browser lacks DecompressionStream('deflate-raw'); use a STORE ZIP or update your browser."
    );
  }
  if (entry.uncompSize > MAX_ZIP_ENTRY_BYTES) {
    throw new Error("ZIP entry '" + entryLabel + "' exceeds 8 MiB per-file limit.");
  }
  if (entry.uncompSize > remainingBudget) {
    throw new Error("ZIP archive exceeds 32 MiB total uncompressed limit.");
  }
  checkCompressionRatio(entry.compSize, entry.uncompSize, entryLabel);

  const slice = file.slice(entry.dataOffset, entry.dataOffset + entry.compSize);
  let reader = null;
  let writer = null;
  let writePromise = null;
  let streamFinished = false;

  const abortStreams = () => {
    if (reader) {
      reader.cancel().catch(() => {});
    }
    if (writer && !streamFinished) {
      writer.abort().catch(() => {});
    }
  };

  try {
    const ds = new DecompressionStream("deflate-raw");
    if (typeof slice.stream === "function") {
      reader = slice.stream().pipeThrough(ds).getReader();
    } else {
      const compBuf = await readBlobSliceArrayBuffer(slice);
      const compBytes = new Uint8Array(compBuf);
      writer = ds.writable.getWriter();
      reader = ds.readable.getReader();
      writePromise = writer.write(compBytes).then(() => writer.close());
      writePromise.catch(() => {});
    }
  } catch (err) {
    abortStreams();
    throw new Error(
      "Failed to initialize DEFLATE decoder for '" + entryLabel + "': " +
      (err && err.message ? err.message : String(err))
    );
  }

  const chunks = [];
  let total = 0;
  let crc = 0xffffffff;

  try {
    while (true) {
      const step = await reader.read();
      if (step.done) {
        streamFinished = true;
        break;
      }
      const chunk = normalizeChunkToUint8(step.value);
      const chunkLen = chunk.byteLength;
      if (chunkLen === 0) {
        continue;
      }
      const nextTotal = total + chunkLen;
      if (nextTotal > MAX_ZIP_ENTRY_BYTES ||
          nextTotal > entry.uncompSize ||
          nextTotal > remainingBudget) {
        abortStreams();
        throw new Error(
          "ZIP entry '" + entryLabel + "' exceeds declared or 8 MiB size limit."
        );
      }
      checkCompressionRatio(entry.compSize, nextTotal, entryLabel);
      crc = updateCrc32(crc, chunk);
      chunks.push(chunk);
      total = nextTotal;
    }
    if (writePromise) {
      await writePromise;
    }
  } catch (err) {
    abortStreams();
    throw new Error(
      "Failed to inflate ZIP entry '" + entryLabel + "': " +
      (err && err.message ? err.message : String(err))
    );
  }

  if (total !== entry.uncompSize) {
    throw new Error(
      "ZIP entry '" + entryLabel + "' inflated size (" + total +
      ") does not match header (" + entry.uncompSize + ")."
    );
  }
  const actualCrc = (crc ^ 0xffffffff) >>> 0;
  if (actualCrc !== entry.crc32) {
    throw new Error("CRC-32 mismatch for ZIP entry '" + entryLabel + "'.");
  }
  return concatenateAndReleaseChunks(chunks, total);
}

function getFs(opts) {
  if (opts && opts.FS) {
    return opts.FS;
  }
  if (typeof globalThis.FS !== "undefined") {
    return globalThis.FS;
  }
  return null;
}

function ensureFsDir(FS, absPath) {
  const parts = absPath.split("/").filter(Boolean);
  let cur = "";
  for (let i = 0; i < parts.length; i += 1) {
    cur += "/" + parts[i];
    try {
      const st = FS.stat(cur);
      if (!FS.isDir(st.mode)) {
        throw new Error("Path exists and is not a directory: " + cur);
      }
    } catch (err) {
      if (err && err.message && err.message.indexOf("not a directory") !== -1) {
        throw err;
      }
      FS.mkdir(cur);
    }
  }
}

function defaultRmTreeFs(FS, absPath) {
  if (!FS) {
    return;
  }
  try {
    const st = FS.lstat(absPath);
    if (FS.isDir(st.mode)) {
      const entries = FS.readdir(absPath);
      for (let i = 0; i < entries.length; i += 1) {
        const name = entries[i];
        if (name === "." || name === "..") {
          continue;
        }
        defaultRmTreeFs(FS, absPath + "/" + name);
      }
      FS.rmdir(absPath);
    } else {
      FS.unlink(absPath);
    }
  } catch (_err) {
    // Best-effort cleanup of staged directory.
  }
}

function makeRandomHexNonce(byteCount) {
  const buf = new Uint8Array(byteCount);
  if (typeof crypto !== "undefined" && typeof crypto.getRandomValues === "function") {
    crypto.getRandomValues(buf);
  } else {
    for (let i = 0; i < byteCount; i += 1) {
      buf[i] = Math.floor(Math.random() * 256);
    }
  }
  let hex = "";
  for (let j = 0; j < buf.length; j += 1) {
    hex += (buf[j] < 16 ? "0" : "") + buf[j].toString(16);
  }
  return hex;
}

async function parseAndValidateDirectoryStreaming(file) {
  const fileSize = file.size;
  if (fileSize < EOCD_MIN_SIZE) {
    throw new Error("ZIP archive is too small or truncated.");
  }
  if (fileSize > MAX_ZIP_ARCHIVE_BYTES) {
    throw new Error("ZIP archive exceeds maximum size of 24 MiB.");
  }

  // Step 1: Read only the EOCD tail (<= 65,557 bytes).
  const tailStart = Math.max(0, fileSize - EOCD_TAIL_MAX_BYTES);
  const tailBuf = await readBlobSliceArrayBuffer(file.slice(tailStart, fileSize));
  const tailLen = tailBuf.byteLength;
  if (tailLen < EOCD_MIN_SIZE) {
    throw new Error("ZIP archive is too small or truncated.");
  }
  const tailView = new DataView(tailBuf, 0, tailLen);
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
    throw new Error("ZIP archive is missing a valid End of Central Directory record.");
  }
  if (eocdPos >= 20 && tailView.getUint32(eocdPos - 20, true) === SIG_ZIP64_LOCATOR) {
    throw new Error("ZIP64 archives are not supported.");
  }

  const diskNum = tailView.getUint16(eocdPos + 4, true);
  const cdDisk = tailView.getUint16(eocdPos + 6, true);
  const entriesOnDisk = tailView.getUint16(eocdPos + 8, true);
  const totalEntries = tailView.getUint16(eocdPos + 10, true);
  const cdSize = tailView.getUint32(eocdPos + 12, true) >>> 0;
  const cdOffset = tailView.getUint32(eocdPos + 16, true) >>> 0;
  const absEocdPos = tailStart + eocdPos;

  if (diskNum !== 0 || cdDisk !== 0 || entriesOnDisk !== totalEntries) {
    throw new Error("Multi-disk ZIP archives are not supported.");
  }
  if (totalEntries === 0xffff || cdSize === 0xffffffff || cdOffset === 0xffffffff) {
    throw new Error("ZIP64 archives are not supported.");
  }
  if (totalEntries > MAX_ZIP_ENTRIES) {
    throw new Error("ZIP archive contains " + totalEntries + " entries (maximum is 1024).");
  }
  if (cdOffset > absEocdPos || cdSize > absEocdPos - cdOffset) {
    throw new Error("ZIP central directory bounds are invalid.");
  }

  // Step 2: Read only the Central Directory slice.
  const cdBuf = await readBlobSliceArrayBuffer(file.slice(cdOffset, cdOffset + cdSize));
  if (cdBuf.byteLength !== cdSize) {
    throw new Error("ZIP central directory could not be read completely.");
  }
  const cdBytes = new Uint8Array(cdBuf, 0, cdSize);
  const cdView = new DataView(cdBuf, 0, cdSize);
  const nameDecoder = new TextDecoder("utf-8", { fatal: true });

  // Step 3: Validate all CD entries up front.
  let cdPos = 0;
  let headerTotal = 0;
  let hasDeflate = false;
  const entries = [];
  const dirEntries = [];

  for (let i = 0; i < totalEntries; i += 1) {
    if (cdPos > cdSize || cdSize - cdPos < CD_HEADER_SIZE) {
      throw new Error("ZIP central directory entry is truncated.");
    }
    if (cdView.getUint32(cdPos, true) !== SIG_CENTRAL_DIR) {
      throw new Error("ZIP central directory entry has an invalid signature.");
    }

    const versionMadeBy = cdView.getUint16(cdPos + 4, true);
    const flags = cdView.getUint16(cdPos + 8, true);
    const method = cdView.getUint16(cdPos + 10, true);
    const crc32 = cdView.getUint32(cdPos + 16, true) >>> 0;
    const compSize = cdView.getUint32(cdPos + 20, true) >>> 0;
    const uncompSize = cdView.getUint32(cdPos + 24, true) >>> 0;
    const nameLen = cdView.getUint16(cdPos + 28, true);
    const extraLen = cdView.getUint16(cdPos + 30, true);
    const commentLenCd = cdView.getUint16(cdPos + 32, true);
    const diskStart = cdView.getUint16(cdPos + 34, true);
    const externalAttr = cdView.getUint32(cdPos + 38, true) >>> 0;
    const localOffset = cdView.getUint32(cdPos + 42, true) >>> 0;

    const varLen = nameLen + extraLen + commentLenCd;
    if (varLen > cdSize - (cdPos + CD_HEADER_SIZE)) {
      throw new Error("ZIP central directory variable fields are truncated.");
    }

    const rawNameBytes = cdBytes.subarray(cdPos + CD_HEADER_SIZE, cdPos + CD_HEADER_SIZE + nameLen);
    let rawName;
    try {
      rawName = nameDecoder.decode(rawNameBytes);
    } catch (_err) {
      throw new Error("ZIP archive contains a non-UTF-8 filename.");
    }
    if (diskStart !== 0) {
      throw new Error("Multi-disk ZIP entries are not supported.");
    }
    if (compSize === 0xffffffff || uncompSize === 0xffffffff ||
        localOffset === 0xffffffff ||
        hasZip64ExtraField(cdBytes, cdPos + CD_HEADER_SIZE + nameLen, extraLen)) {
      throw new Error("ZIP64 entries are not supported.");
    }
    if ((flags & (FLAG_ENCRYPTED | FLAG_STRONG_ENCRYPTED)) !== 0) {
      throw new Error("Encrypted ZIP entries are not supported: '" + formatZipEntryLabel(rawName) + "'.");
    }

    const unixType = (externalAttr >>> 16) & UNIX_TYPE_MASK;
    if (unixType === UNIX_S_IFLNK) {
      throw new Error("Symlink entries are not permitted in pack ZIP: '" + formatZipEntryLabel(rawName) + "'.");
    }
    const madeByOs = (versionMadeBy >>> 8) & 0xff;
    if ((madeByOs === 3 || madeByOs === 19) &&
        unixType !== 0 && unixType !== UNIX_S_IFREG && unixType !== UNIX_S_IFDIR) {
      throw new Error("Special filesystem entries are not permitted: '" + formatZipEntryLabel(rawName) + "'.");
    }
    if (!rawName) {
      throw new Error("ZIP archive contains an entry with an empty filename.");
    }

    const lastCh = rawName.charAt(rawName.length - 1);
    const isDir = lastCh === "/" || lastCh === "\\" || unixType === UNIX_S_IFDIR;
    if (isDir) {
      const dirTrimmed = rawName.replace(/[\\/]+$/, "");
      const safeDir = normalizeSafeZipPath(dirTrimmed);
      if (!safeDir) {
        throw new Error("Unsafe directory path in ZIP archive: '" + formatZipEntryLabel(rawName) + "'.");
      }
      if (uncompSize !== 0 || method !== METHOD_STORE) {
        throw new Error("Malformed directory entry in ZIP archive: '" + formatZipEntryLabel(safeDir) + "'.");
      }
      dirEntries.push(safeDir);
      cdPos += CD_HEADER_SIZE + varLen;
      continue;
    }

    const normPath = normalizeSafeZipPath(rawName);
    if (!normPath) {
      throw new Error("Unsafe path in ZIP archive: '" + formatZipEntryLabel(rawName) + "'.");
    }
    const normLabel = formatZipEntryLabel(normPath);
    if (!isAllowedPackExtension(normPath)) {
      throw new Error(
        "Disallowed file extension in ZIP archive: '" + normLabel +
        "' (allowed: lowercase .json, .png, .ogg)."
      );
    }
    if (method !== METHOD_STORE && method !== METHOD_DEFLATE) {
      throw new Error(
        "Unsupported compression method " + method + " for '" + normLabel +
        "' (supported: STORE, DEFLATE)."
      );
    }
    if (method === METHOD_DEFLATE) {
      hasDeflate = true;
    }
    if (uncompSize > MAX_ZIP_ENTRY_BYTES) {
      throw new Error("ZIP entry '" + normLabel + "' exceeds 8 MiB per-file limit.");
    }
    if (uncompSize > MAX_ZIP_TOTAL_BYTES - headerTotal) {
      throw new Error("ZIP archive exceeds 32 MiB total uncompressed limit.");
    }
    if (method === METHOD_DEFLATE) {
      checkCompressionRatio(compSize, uncompSize, normLabel);
    }
    headerTotal += uncompSize;

    if (localOffset > cdOffset || cdOffset - localOffset < LOCAL_HEADER_SIZE) {
      throw new Error("ZIP local file header offset is out of bounds for '" + normLabel + "'.");
    }

    entries.push({
      normalizedPath: normPath,
      strippedPath: normPath,
      method: method,
      crc32: crc32,
      compSize: compSize,
      uncompSize: uncompSize,
      localOffset: localOffset,
      dataOffset: 0,
      localEnd: 0
    });
    cdPos += CD_HEADER_SIZE + varLen;
  }

  if (hasDeflate && typeof DecompressionStream !== "function") {
    throw new Error(
      "Browser lacks DecompressionStream('deflate-raw'); use a STORE ZIP or update your browser."
    );
  }

  // Step 4: Validate exact lowercase pack.json, strip single common wrapper dir,
  // reject non-canonical art/ or audio/ casing, and reject duplicate paths.
  const manifests = [];
  for (let m = 0; m < entries.length; m += 1) {
    const ep = entries[m].normalizedPath;
    if (toAsciiLower(basenameOf(ep)) === "pack.json") {
      manifests.push(ep);
    }
  }
  if (manifests.length === 0) {
    throw new Error("ZIP archive is missing pack.json.");
  }
  if (manifests.length > 1) {
    throw new Error("ZIP archive contains multiple pack.json files.");
  }

  const manifestPath = manifests[0];
  if (basenameOf(manifestPath) !== "pack.json") {
    throw new Error(
      "Pack manifest must be exact lowercase 'pack.json' (found '" +
      formatZipEntryLabel(manifestPath) + "')."
    );
  }

  let wrapperPrefix = "";
  const firstSlash = manifestPath.indexOf("/");
  if (firstSlash >= 0) {
    if (manifestPath.indexOf("/", firstSlash + 1) >= 0) {
      throw new Error(
        "pack.json must be at archive root or inside a single top-level directory (found '" +
        formatZipEntryLabel(manifestPath) + "')."
      );
    }
    wrapperPrefix = manifestPath.slice(0, firstSlash + 1);
  }

  for (let d = 0; d < dirEntries.length; d += 1) {
    const dirPath = dirEntries[d];
    let strippedDir = null;
    if (!wrapperPrefix) {
      strippedDir = dirPath;
    } else if (dirPath.indexOf(wrapperPrefix) === 0 && dirPath.length > wrapperPrefix.length) {
      strippedDir = dirPath.slice(wrapperPrefix.length);
    }
    if (strippedDir) {
      const dirErr = checkNoncanonicalAssetDir(strippedDir);
      if (dirErr) {
        throw new Error(dirErr);
      }
    }
  }

  const seenLower = new Set();
  for (let s = 0; s < entries.length; s += 1) {
    const entry = entries[s];
    if (wrapperPrefix) {
      if (entry.normalizedPath.indexOf(wrapperPrefix) !== 0) {
        throw new Error(
          "ZIP archive mixes files outside wrapper directory '" +
          formatZipEntryLabel(wrapperPrefix) + "': '" +
          formatZipEntryLabel(entry.normalizedPath) + "'."
        );
      }
      entry.strippedPath = entry.normalizedPath.slice(wrapperPrefix.length);
    }
    const safeStripped = normalizeSafeZipPath(entry.strippedPath);
    if (!safeStripped) {
      throw new Error(
        "Unsafe stripped path in ZIP archive: '" +
        formatZipEntryLabel(entry.strippedPath) + "'."
      );
    }
    entry.strippedPath = safeStripped;
    const dirErr = checkNoncanonicalAssetDir(safeStripped);
    if (dirErr) {
      throw new Error(dirErr);
    }
    const lower = toAsciiLower(safeStripped);
    if (seenLower.has(lower)) {
      throw new Error(
        "ZIP archive contains duplicate entry path: '" +
        formatZipEntryLabel(safeStripped) + "'."
      );
    }
    seenLower.add(lower);
  }

  // Validate every entry's 30-byte local file header and check for overlapping ranges
  // before creating any staging directory in MEMFS.
  const intervals = [];
  for (let i = 0; i < entries.length; i += 1) {
    const entry = entries[i];
    const normLabel = formatZipEntryLabel(entry.strippedPath);
    const lhBuf = await readBlobSliceArrayBuffer(
      file.slice(entry.localOffset, entry.localOffset + LOCAL_HEADER_SIZE)
    );
    if (lhBuf.byteLength !== LOCAL_HEADER_SIZE) {
      throw new Error("ZIP local file header is truncated for '" + normLabel + "'.");
    }
    const lhView = new DataView(lhBuf, 0, LOCAL_HEADER_SIZE);
    if (lhView.getUint32(0, true) !== SIG_LOCAL_HEADER) {
      throw new Error("ZIP local file header signature is invalid for '" + normLabel + "'.");
    }
    const lhFlags = lhView.getUint16(6, true);
    const lhMethod = lhView.getUint16(8, true);
    const lhNameLen = lhView.getUint16(26, true);
    const lhExtraLen = lhView.getUint16(28, true);
    if ((lhFlags & (FLAG_ENCRYPTED | FLAG_STRONG_ENCRYPTED)) !== 0) {
      throw new Error("Encrypted ZIP local header is not supported: '" + normLabel + "'.");
    }
    if (lhMethod !== entry.method) {
      throw new Error("ZIP compression method mismatch for '" + normLabel + "'.");
    }
    const lhVar = lhNameLen + lhExtraLen;
    if (lhVar > cdOffset - (entry.localOffset + LOCAL_HEADER_SIZE)) {
      throw new Error("ZIP local file header fields are truncated for '" + normLabel + "'.");
    }
    const dataOffset = entry.localOffset + LOCAL_HEADER_SIZE + lhVar;
    if (entry.compSize > cdOffset - dataOffset) {
      throw new Error("ZIP entry data exceeds archive bounds for '" + normLabel + "'.");
    }
    entry.dataOffset = dataOffset;
    entry.localEnd = dataOffset + entry.compSize;
    intervals.push([entry.localOffset, entry.localEnd]);
  }

  intervals.sort((a, b) => a[0] - b[0]);
  for (let j = 1; j < intervals.length; j += 1) {
    if (intervals[j][0] < intervals[j - 1][1]) {
      throw new Error("ZIP archive contains overlapping entry ranges.");
    }
  }

  return entries;
}

export async function handlePackZipFile(file, opts = {}) {
  if (!file) {
    return;
  }
  const enqueuePackZipEvent = typeof opts.enqueuePackZipEvent === "function"
    ? opts.enqueuePackZipEvent
    : () => {};
  const setZipImportInFlight = typeof opts.setZipImportInFlight === "function"
    ? opts.setZipImportInFlight
    : () => {};
  const isZipImportInFlight = typeof opts.isZipImportInFlight === "function"
    ? opts.isZipImportInFlight
    : () => false;
  const flushIdbfsDefensively = typeof opts.flushIdbfsDefensively === "function"
    ? opts.flushIdbfsDefensively
    : () => Promise.resolve();
  const announceAria = typeof opts.announceAria === "function"
    ? opts.announceAria
    : () => false;
  const showTransferToast = typeof opts.showTransferToast === "function"
    ? opts.showTransferToast
    : () => {};
  const onDone = typeof opts.onDone === "function" ? opts.onDone : () => {};

  const FS = getFs(opts);
  const rmTreeFs = typeof opts.rmTreeFs === "function"
    ? opts.rmTreeFs
    : (absPath) => defaultRmTreeFs(FS, absPath);

  const reportError = (message) => {
    const msg = sanitizeDisplayText(message || "Pack ZIP import failed.", MAX_TOAST_TEXT_CHARS) ||
      "Pack ZIP import failed.";
    enqueuePackZipEvent({ ok: false, error: msg, announced: true });
    showTransferToast(msg, true);
  };

  if (isZipImportInFlight()) {
    showTransferToast("Pack import already in progress.", true);
    return;
  }
  if (!FS || typeof FS.writeFile !== "function" || typeof FS.mkdir !== "function") {
    reportError("Wait for ManaClub to finish loading before importing a pack.");
    return;
  }

  const fileName = String(file.name || "");
  if (!/\.zip$/i.test(fileName)) {
    reportError("Please select or drop a .zip pack archive.");
    return;
  }
  if (file.size <= 0) {
    reportError("ZIP archive is empty.");
    return;
  }
  if (file.size > MAX_ZIP_ARCHIVE_BYTES) {
    reportError("ZIP archive exceeds maximum size of 24 MiB.");
    return;
  }

  setZipImportInFlight(true);
  showTransferToast("Reading pack ZIP...", false);

  let stageRoot = null;
  let stageCreated = false;
  let needsRollbackFlush = false;

  try {
    const entries = await parseAndValidateDirectoryStreaming(file);

    const nonce = Date.now().toString(36) + "_" + (++zipImportNonce) + "_" + makeRandomHexNonce(8);
    stageRoot = PACKS_ROOT + "/.incoming_" + nonce;
    ensureFsDir(FS, PACKS_ROOT);
    // Create stageRoot directly so any collision fails instead of reusing an existing entry.
    FS.mkdir(stageRoot);
    stageCreated = true;

    // Step 5: Extract ONE entry at a time directly into MEMFS and release buffers immediately.
    let totalActual = 0;
    for (let i = 0; i < entries.length; i += 1) {
      const entry = entries[i];
      const remainingBudget = MAX_ZIP_TOTAL_BYTES - totalActual;
      let data = entry.method === METHOD_STORE
        ? await readStoreEntryBounded(file, entry, remainingBudget)
        : await inflateDeflateEntryBounded(file, entry, remainingBudget);

      if (data.byteLength > MAX_ZIP_ENTRY_BYTES) {
        data = null;
        throw new Error(
          "ZIP entry '" + formatZipEntryLabel(entry.strippedPath) + "' exceeds 8 MiB limit."
        );
      }
      if (data.byteLength > remainingBudget) {
        data = null;
        throw new Error("ZIP archive exceeds 32 MiB total uncompressed limit.");
      }

      const fullPath = stageRoot + "/" + entry.strippedPath;
      const slashIdx = fullPath.lastIndexOf("/");
      if (slashIdx > stageRoot.length) {
        ensureFsDir(FS, fullPath.slice(0, slashIdx));
      }
      FS.writeFile(fullPath, data);
      totalActual += data.byteLength;
      data = null;
    }

    const committedStage = stageRoot;
    stageRoot = null;
    stageCreated = false;
    enqueuePackZipEvent({ ok: true, stagedDir: committedStage });
    showTransferToast("Validating pack archive...", false);
    announceAria("Pack archive staged for validation.", false);
  } catch (err) {
    if (stageCreated && stageRoot) {
      rmTreeFs(stageRoot);
      needsRollbackFlush = true;
    }
    stageRoot = null;
    stageCreated = false;
    reportError(err && err.message ? err.message : String(err));
  } finally {
    setZipImportInFlight(false);
    if (needsRollbackFlush) {
      try {
        await flushIdbfsDefensively("zip_rollback");
      } catch (_flushErr) {
        // Best-effort IDBFS flush after staging rollback.
      }
    }
    onDone();
  }
}
