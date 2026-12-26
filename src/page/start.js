// start.js: the page program's own script, turned into bytecode at build time. The C side gives __url, __html and __emit.
import './shims.js';
import 'core-js/web/url';
import 'core-js/web/url-search-params';
import {parseHTML} from 'linkedom';
import {flatten} from './flatten.js';

const {document} = parseHTML(/<html[\s>]/i.test(__html) ? __html : '<!DOCTYPE html><html><head></head><body>' + __html + '</body></html>');
const base = document.querySelector('base[href]');
let href = __url;
if (base) try { href = new URL(base.getAttribute('href'), __url).href; } catch {}
flatten(document, href, __emit);
