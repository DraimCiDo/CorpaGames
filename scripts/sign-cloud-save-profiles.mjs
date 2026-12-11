import { createPrivateKey, createPublicKey, sign } from 'node:crypto';
import { readFileSync, writeFileSync } from 'node:fs';

const [profilePath, keyPath, outputPath, ...extra] = process.argv.slice(2);
if (!profilePath || !keyPath || !outputPath || extra.length) {
  console.error('Usage: node scripts/sign-cloud-save-profiles.mjs <profiles.json> <ed25519-private.pem> <signed-profiles.json>');
  process.exitCode = 2;
} else {
  try {
    const key = createPrivateKey(readFileSync(keyPath));
    if (key.asymmetricKeyType !== 'ed25519') throw new Error('Expected an Ed25519 key');
    const payload = readFileSync(profilePath);
    const profiles = JSON.parse(payload);
    if (profiles?.schemaVersion !== 1 || !Array.isArray(profiles.profiles) || profiles.profiles.length > 128)
      throw new Error('Expected a save profile document');
    const envelope = JSON.stringify({
      payload: payload.toString('base64url'),
      signature: sign(null, payload, key).toString('base64url'),
    });
    if (Buffer.byteLength(envelope) + 1 > 256 * 1024) throw new Error('Profile envelope is too large');
    writeFileSync(outputPath, envelope + '\n', { flag: 'wx' });
    console.log(createPublicKey(key).export({ format: 'jwk' }).x);
  } catch (error) {
    console.error('Could not sign save profiles:', error.code ?? error.message);
    process.exitCode = 1;
  }
}
