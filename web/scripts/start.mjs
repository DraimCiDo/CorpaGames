import { access, cp } from 'node:fs/promises';

const standalone = new URL('../.next/standalone/', import.meta.url);
const server = new URL('server.js', standalone);

try {
  await access(server);
} catch {
  console.error('Production build missing. Run npm run build before npm start.');
  process.exit(1);
}

await cp(new URL('../.next/static/', import.meta.url), new URL('.next/static/', standalone), { recursive: true });
await cp(new URL('../public/', import.meta.url), new URL('public/', standalone), { recursive: true });
await import(server.href);
