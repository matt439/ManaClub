"use strict";

const CACHE_PREFIX = "manaclub-pwa-";
const CACHE_NAME = CACHE_PREFIX + "v1";

const PRECACHE_URLS = [
  "./",
  "./index.html",
  "./shell.css",
  "./shell.js",
  "./shell_app.js",
  "./shell_dom.js",
  "./shell_idbfs.js",
  "./shell_audio.js",
  "./shell_overlays.js",
  "./shell_bridge.js",
  "./shell_zip.js",
  "./shell_sw.js",
  "./ManaClub.js",
  "./ManaClub.wasm",
  "./ManaClub.data",
  "./manifest.webmanifest",
  "./icon-192.png",
  "./icon-512.png",
  "./apple-touch-icon.png"
];

const OPTIONAL_AUDIO_URLS = /*__MANACLUB_OPTIONAL_AUDIO_URLS__*/ [];

function buildPathMap(urls) {
  const map = new Map();
  urls.forEach(function (entry) {
    const url = new URL(entry, self.registration.scope);
    map.set(url.origin + url.pathname, url.href);
  });
  return map;
}

function getPrecachePathMap() {
  return buildPathMap(PRECACHE_URLS);
}

function getOptionalAudioPathMap() {
  return buildPathMap(OPTIONAL_AUDIO_URLS);
}

async function warmOptionalAudio(requestedUrls) {
  const allowedMap = getOptionalAudioPathMap();
  const candidates = [];
  if (Array.isArray(requestedUrls) && requestedUrls.length > 0) {
    requestedUrls.forEach(function (entry) {
      try {
        const parsed = new URL(String(entry), self.registration.scope);
        const canonical = allowedMap.get(parsed.origin + parsed.pathname);
        if (canonical && candidates.indexOf(canonical) === -1) {
          candidates.push(canonical);
        }
      } catch (_err) {
        // Ignore malformed optional audio URLs.
      }
    });
  } else {
    allowedMap.forEach(function (canonical) {
      candidates.push(canonical);
    });
  }
  if (candidates.length === 0) {
    return;
  }
  try {
    const cache = await caches.open(CACHE_NAME);
    await Promise.allSettled(
      candidates.map(async function (canonicalUrl) {
        const existing = await cache.match(canonicalUrl);
        if (existing) {
          return;
        }
        const response = await fetch(new Request(canonicalUrl, { cache: "no-cache" }));
        if (!response.ok || response.status !== 200 || response.type !== "basic") {
          return;
        }
        const clean = await normalizeResponse(response);
        await cache.put(canonicalUrl, clean);
      })
    );
  } catch (_err) {
    // Background warming is best-effort for offline mode audio.
  }
}

function normalizeResponse(response) {
  if (!response.redirected) {
    return Promise.resolve(response);
  }
  return response.blob().then(function (body) {
    const headers = new Headers(response.headers);
    headers.delete("content-encoding");
    headers.delete("content-length");
    return new Response(body, {
      status: response.status,
      statusText: response.statusText,
      headers: headers
    });
  });
}

// Atomic precache: fetch every release artifact bypassing the browser HTTP cache,
// validate all responses are OK, and only then commit them into the versioned
// cache so a stale .wasm can never be paired with a newer .js or .data.
async function atomicPrecache() {
  try {
    const fetched = await Promise.all(
      PRECACHE_URLS.map(async function (entry) {
        const request = new Request(entry, { cache: "reload" });
        const response = await fetch(request);
        if (!response.ok) {
          throw new Error("Precache failed for " + entry + " (HTTP " + response.status + ")");
        }
        const clean = await normalizeResponse(response);
        return [new URL(entry, self.registration.scope).href, clean];
      })
    );

    const cache = await caches.open(CACHE_NAME);
    await Promise.all(
      fetched.map(function (pair) {
        return cache.put(pair[0], pair[1]);
      })
    );
  } catch (err) {
    try {
      await caches.delete(CACHE_NAME);
    } catch (_deleteErr) {
      // Preserve the original precache error.
    }
    throw err;
  }
}

self.addEventListener("install", function (event) {
  event.waitUntil(atomicPrecache());
});

self.addEventListener("activate", function (event) {
  event.waitUntil(
    caches.keys().then(function (keys) {
      return Promise.all(
        keys.map(function (key) {
          if (key !== CACHE_NAME && key.startsWith(CACHE_PREFIX)) {
            return caches.delete(key);
          }
          return Promise.resolve(false);
        })
      );
    }).then(function () {
      return self.clients.claim();
    })
  );
});

self.addEventListener("message", function (event) {
  const data = event.data;
  if (data === "SKIP_WAITING" || (data && data.type === "SKIP_WAITING")) {
    self.skipWaiting();
  } else if (data && data.type === "WARM_OPTIONAL_AUDIO") {
    event.waitUntil(warmOptionalAudio(data.urls));
  }
});

self.addEventListener("fetch", function (event) {
  const request = event.request;
  if (request.method !== "GET") {
    return;
  }

  const requestUrl = new URL(request.url);
  if (requestUrl.origin !== self.location.origin) {
    return;
  }

  const precacheMap = getPrecachePathMap();
  const reqPathKey = requestUrl.origin + requestUrl.pathname;
  const canonicalUrl = precacheMap.get(reqPathKey);

  if (request.mode === "navigate") {
    const scopeUrl = new URL("./", self.registration.scope);
    const indexUrlObj = new URL("./index.html", self.registration.scope);
    const scopeRoot = scopeUrl.href;
    const indexUrl = indexUrlObj.href;
    const scopePathKey = scopeUrl.origin + scopeUrl.pathname;
    const indexPathKey = indexUrlObj.origin + indexUrlObj.pathname;
    if (reqPathKey !== scopePathKey && reqPathKey !== indexPathKey) {
      return;
    }

    event.respondWith(
      caches.open(CACHE_NAME).then(async function (cache) {
        const cached = (await cache.match(canonicalUrl || requestUrl.href))
          || (await cache.match(indexUrl))
          || (await cache.match(scopeRoot));
        if (cached) {
          return cached;
        }
        return fetch(request);
      })
    );
    return;
  }

  // Normalize query strings only for known precached paths.
  if (!canonicalUrl) {
    const optionalAudioMap = getOptionalAudioPathMap();
    const optionalUrl = optionalAudioMap.get(reqPathKey);
    if (!optionalUrl) {
      return;
    }
    event.respondWith(
      caches.open(CACHE_NAME).then(async function (cache) {
        const cached = await cache.match(optionalUrl);
        if (cached) {
          return cached;
        }
        const canCacheCanonical = requestUrl.search === "";
        const response = await fetch(request);
        if (canCacheCanonical && response && response.status === 200 && response.type === "basic") {
          const clean = await normalizeResponse(response.clone());
          cache.put(optionalUrl, clean).catch(function () {});
        }
        return response;
      })
    );
    return;
  }

  event.respondWith(
    caches.open(CACHE_NAME).then(async function (cache) {
      const cached = await cache.match(canonicalUrl);
      if (cached) {
        return cached;
      }
      return fetch(request);
    })
  );
});
