// Cloudflare Workers configuration for `cf` CLI (v1.3+).
// Plain default export avoids requiring `package.json` / `node_modules/cf` in this C++ repo.
// Deploy the prebuilt static WebAssembly bundle with:
//   cf deploy ./out/build/wasm-release/web-dist/manaclub
// (cf 1.3.0 passes the static assets directory positionally instead of via `assets.directory`.)
export default {
	worker: {
		name: "manaclub",
		compatibilityDate: "2026-12-31",
		assets: {
			htmlHandling: "auto-trailing-slash",
			notFoundHandling: "none",
		},
		observability: {
			enabled: true,
			logs: {
				enabled: true,
			},
			traces: {
				enabled: true,
			},
		},
	},
};
