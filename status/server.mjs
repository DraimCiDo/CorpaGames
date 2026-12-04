import { readFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { checkServices } from './checks.mjs';
import { History, minute } from './history.mjs';
import { renderPage } from './page.mjs';

const website = new URL(process.env.STATUS_WEB_ORIGIN ?? 'http://web:3000');
const api = new URL(process.env.STATUS_API_ORIGIN ?? 'http://api:3000');
const history = new History(process.env.STATUS_DB ?? '/data/checks.sqlite');
const css = readFileSync(new URL('./style.css', import.meta.url));
let cachedStatus;

function snapshot() {
  const now = Date.now();
  if (!cachedStatus || now - cachedStatus.at >= 5000) {
    const data = history.snapshot(now);
    cachedStatus = { at: now, json: JSON.stringify(data), html: renderPage(data) };
  }
  return cachedStatus;
}

async function sample() {
  const started = Date.now();
  try {
    history.record(await checkServices(website, api), started);
    cachedStatus = undefined;
  } catch (error) {
    console.error('Could not write status history', error.message);
  } finally {
    setTimeout(sample, minute - Date.now() % minute);
  }
}

const server = createServer((request, response) => {
  const path = request.url?.split('?')[0];
  response.setHeader('Cache-Control', 'no-store');
  response.setHeader('Content-Security-Policy', "default-src 'none'; style-src 'self'; frame-ancestors 'none'; base-uri 'none'");
  response.setHeader('X-Content-Type-Options', 'nosniff');
  if (request.method !== 'GET' && request.method !== 'HEAD') {
    response.writeHead(405, { Allow: 'GET, HEAD' }).end();
    return;
  }
  try {
    if (path === '/status/style.css') {
      response.writeHead(200, { 'Content-Type': 'text/css; charset=utf-8' }).end(css);
    } else if (path === '/status/data.json') {
      const { json } = snapshot();
      response.writeHead(200, { 'Content-Type': 'application/json' }).end(json);
    } else if (path === '/status' || path === '/status/') {
      const { html } = snapshot();
      response.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8' }).end(html);
    } else {
      response.writeHead(404).end();
    }
  } catch (error) {
    console.error('Could not read status history', error.message);
    response.writeHead(503, { 'Content-Type': 'text/plain; charset=utf-8' }).end('История проверок временно недоступна.');
  }
});

server.listen(Number(process.env.PORT ?? 3000), process.env.HOST ?? '0.0.0.0');
void sample();
