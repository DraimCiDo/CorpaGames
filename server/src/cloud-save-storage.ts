import { DeleteObjectCommand, GetObjectCommand, PutObjectCommand, S3Client } from '@aws-sdk/client-s3';
import { getSignedUrl } from '@aws-sdk/s3-request-presigner';
import { maxSaveBytes, sha256 } from './cloud-save-manifest.js';

export type SaveStorage = {
  put(id: string, bytes: Buffer): Promise<void>;
  download(id: string): Promise<string>;
  remove(id: string): Promise<void>;
  read(id: string): Promise<Buffer>;
};

const objectKey = (id: string) => `corpagames/saves/${id}`;
export const saveDownloadSeconds = 120;

function endpoint(value: string) {
  const parsed = new URL(value);
  if (!['http:', 'https:'].includes(parsed.protocol) || parsed.username || parsed.password || parsed.search || parsed.hash
    || parsed.pathname !== '/') throw new Error('Invalid cloud save S3 endpoint');
  return parsed.origin;
}

export function configuredSaveStorage(env: NodeJS.ProcessEnv): SaveStorage | undefined {
  const bucket = env.CLOUD_SAVE_S3_BUCKET;
  if (!bucket) return undefined;
  const region = env.CLOUD_SAVE_S3_REGION ?? 'us-east-1';
  const internalEndpoint = env.CLOUD_SAVE_S3_ENDPOINT ? endpoint(env.CLOUD_SAVE_S3_ENDPOINT) : undefined;
  const publicEndpoint = env.CLOUD_SAVE_S3_DOWNLOAD_ENDPOINT ? endpoint(env.CLOUD_SAVE_S3_DOWNLOAD_ENDPOINT) : internalEndpoint;
  const accessKeyId = env.CLOUD_SAVE_S3_ACCESS_KEY;
  const secretAccessKey = env.CLOUD_SAVE_S3_SECRET_KEY;
  if (Boolean(accessKeyId) !== Boolean(secretAccessKey)) throw new Error('Incomplete cloud save S3 credentials');
  const credentials = accessKeyId && secretAccessKey ? { accessKeyId, secretAccessKey } : undefined;
  const settings = { region, credentials, maxAttempts: 2, requestChecksumCalculation: 'WHEN_REQUIRED' as const };
  const store = new S3Client({ ...settings, endpoint: internalEndpoint, forcePathStyle: Boolean(internalEndpoint) });
  const signer = publicEndpoint === internalEndpoint ? store
    : new S3Client({ ...settings, endpoint: publicEndpoint, forcePathStyle: true });

  return {
    async read(id) {
      const response = await store.send(new GetObjectCommand({ Bucket: bucket, Key: objectKey(id) }),
        { abortSignal: AbortSignal.timeout(12_000) });
      if (!response.Body) throw new Error('Missing cloud save object body');
      const parts: Buffer[] = [];
      let size = 0;
      for await (const chunk of response.Body as AsyncIterable<Uint8Array>) {
        size += chunk.length;
        if (size > maxSaveBytes) throw new Error('Cloud save object exceeds the size limit');
        parts.push(Buffer.from(chunk));
      }
      return Buffer.concat(parts, size);
    },
    async put(id, bytes) {
      await store.send(new PutObjectCommand({
        Bucket: bucket, Key: objectKey(id), Body: bytes, ContentLength: bytes.length,
        ContentType: 'application/octet-stream',
        ChecksumSHA256: Buffer.from(sha256(bytes), 'hex').toString('base64'),
      }), { abortSignal: AbortSignal.timeout(12_000) });
    },
    async download(id) {
      return getSignedUrl(signer, new GetObjectCommand({
        Bucket: bucket, Key: objectKey(id),
        ResponseCacheControl: 'private, no-store', ResponseContentDisposition: 'attachment',
      }), { expiresIn: saveDownloadSeconds });
    },
    async remove(id) {
      await store.send(new DeleteObjectCommand({ Bucket: bucket, Key: objectKey(id) }),
        { abortSignal: AbortSignal.timeout(12_000) });
    },
  };
}
