"use strict";

const CACHE_PREFIX = "manaclub-pwa-";
const CACHE_NAME = CACHE_PREFIX + "v1";

const PRECACHE_URLS = [
  "./",
  "./index.html",
  "./ManaClub.js",
  "./ManaClub.wasm",
  "./ManaClub.data",
  "./manifest.webmanifest",
  "./icon-192.png",
  "./icon-512.png",
  "./apple-touch-icon.png"
];

function getPrecachePathMap() {
  const map = new Map();
  PRECACHE_URLS.forEach(function (entry) {
    const url = new URL(entry, self.registration.scope);
    map.set(url.origin + url.pathname, url.href);
  });
  return map;
}

function normalizeResponse(response) {
  if (!response.redirected) {
    return Promise.resolve(response);
  }
  return response.blob().then(function (body) {
    return new Response(body, {
      status: response.status,
      statusText: response.statusText,
      headers: response.headers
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
