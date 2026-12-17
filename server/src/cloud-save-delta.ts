import { prepareSave, sha256 } from './cloud-save-manifest.js';
import type { SaveFile, SaveUploadFile } from './cloud-save-manifest.js';

export type SaveDeltaFile = SaveFile & { data?: string };

export function expandSaveDelta(files: SaveDeltaFile[], manifest: SaveFile[], bytes: Buffer) {
  const stored = new Map<string, SaveUploadFile>();
  let offset = 0;
  for (const file of manifest) {
    if (!Number.isInteger(file.size) || file.size < 0 || file.size > bytes.length - offset)
      throw new Error('Invalid stored save manifest');
    const data = bytes.subarray(offset, offset + file.size);
    if (sha256(data) !== file.sha256) throw new Error('Stored save checksum mismatch');
    stored.set(file.path, { ...file, data: data.toString('base64') });
    offset += file.size;
  }
  if (offset !== bytes.length) throw new Error('Invalid stored save length');

  const expanded: SaveUploadFile[] = [];
  for (const file of files) {
    if (file.data !== undefined) {
      expanded.push({ ...file, data: file.data });
      continue;
    }
    const previous = stored.get(file.path);
    if (!previous || previous.size !== file.size || previous.sha256 !== file.sha256) return null;
    expanded.push(previous);
  }
  return prepareSave(expanded);
}
