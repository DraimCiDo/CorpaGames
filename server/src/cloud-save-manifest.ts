import { createHash } from 'node:crypto';

export const maxSaveBytes = 8 * 1024 * 1024;
export const maxSaveFiles = 256;
export const maxSaveRequestBytes = Math.ceil(maxSaveBytes / 3) * 4 + 512 * 1024;

export type SaveFile = { path: string; size: number; sha256: string };
export type SaveUploadFile = SaveFile & { data: string };

export function sha256(data: string | Buffer) {
  return createHash('sha256').update(data).digest('hex');
}

function portablePath(path: string) {
  if (Buffer.byteLength(path) > 240 || path.normalize('NFC') !== path) return false;
  return path.split('/').every(part =>
    part !== '' && !/[<>:"\\|?*\p{Cc}\p{Cf}\p{Cs}]/u.test(part)
    && !/[. ]$/.test(part) && !part.startsWith(' ')
    && !/^(?:con|prn|aux|nul|conin\$|conout\$|(?:com|lpt)[1-9¹²³]) *$/i.test(part.split('.')[0]));
}

export function prepareSave(files: SaveUploadFile[]) {
  const entries = new Map<string, { file: SaveFile; bytes: Buffer }>();
  const directories = new Map<string, string>();
  let total = 0;
  for (const { path, size, sha256: expected, data } of files) {
    const key = path.toUpperCase();
    if (!portablePath(path) || entries.has(key) || directories.has(key)) return null;
    for (let split = path.indexOf('/'); split !== -1; split = path.indexOf('/', split + 1)) {
      const directory = path.slice(0, split);
      const folded = directory.toUpperCase();
      const existing = directories.get(folded);
      if (entries.has(folded) || (existing !== undefined && existing !== directory)) return null;
      directories.set(folded, directory);
    }

    total += size;
    if (total > maxSaveBytes || data.length !== Math.ceil(size / 3) * 4) return null;
    const bytes = Buffer.from(data, 'base64');
    if (bytes.length !== size || bytes.toString('base64') !== data || sha256(bytes) !== expected) return null;
    entries.set(key, { file: { path, size, sha256: expected }, bytes });
  }
  const ordered = [...entries.keys()].sort().map(key => entries.get(key)!);
  return { manifest: ordered.map(entry => entry.file), bytes: Buffer.concat(ordered.map(entry => entry.bytes), total) };
}
