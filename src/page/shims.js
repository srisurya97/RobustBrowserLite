// shims.js: names the libraries look for when they load and QuickJS does not have. Loaded before them.
if (!globalThis.Intl) globalThis.Intl = {NumberFormat: class { format(n) { return String(n); } resolvedOptions() { return {locale: 'en'}; } }, DateTimeFormat: class { format(d) { return new Date(d ?? Date.now()).toISOString().slice(0, 10); } resolvedOptions() { return {locale: 'en', timeZone: 'UTC'}; } }};
if (!globalThis.console) globalThis.console = {log() {}, info() {}, warn() {}, error() {}, debug() {}};
