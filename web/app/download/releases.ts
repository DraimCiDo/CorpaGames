const repository = 'https://github.com/DraimCiDo/CorpaGames';
export const officialReleases = repository + '/releases';
const latestRelease = 'https://api.github.com/repos/DraimCiDo/CorpaGames/releases/latest';

type ReleaseAsset = { name?: unknown; browser_download_url?: unknown; digest?: unknown; size?: unknown };
type Asset = { name: string; url: string; sha256: string | null; size: number | null };
type Release = { version: string; url: string; windows: Asset | null; linux: Asset | null; checksums: Asset | null };

export function parseStableRelease(value: unknown): Release | null {
  if (!value || typeof value !== 'object') return null;
  const { tag_name: tag, draft, prerelease, assets } = value as Record<string, unknown>;
  if (typeof tag !== 'string' || !/^v[0-9]+\.[0-9]+\.[0-9]+$/.test(tag)
      || draft !== false || prerelease !== false || !Array.isArray(assets)) return null;

  const version = tag.slice(1);
  const releaseAssets = assets as (ReleaseAsset | null)[];
  function asset(name: string): Asset | null {
    const url = officialReleases + '/download/' + tag + '/' + name;
    const match = releaseAssets.find((item) => item?.name === name && item.browser_download_url === url);
    if (!match) return null;
    const sha256 = typeof match.digest === 'string' ? /^sha256:([a-f0-9]{64})$/i.exec(match.digest)?.[1] : null;
    return {
      name, url, sha256: sha256 ?? null,
      size: typeof match.size === 'number' && Number.isSafeInteger(match.size) && match.size > 0 ? match.size : null,
    };
  }
  return {
    version, url: officialReleases + '/tag/' + tag,
    windows: asset('CorpaGames-' + version + '-Setup.exe'),
    linux: asset('CorpaGames-' + version + '-x86_64.AppImage'),
    checksums: asset('checksums.sha256'),
  };
}

export async function readStableRelease(): Promise<Release | null> {
  try {
    const response = await fetch(latestRelease, {
      headers: { accept: 'application/vnd.github+json', 'x-github-api-version': '2022-11-28' },
      next: { revalidate: 900 },
      signal: AbortSignal.timeout(5000),
    });
    return response.ok ? parseStableRelease(await response.json()) : null;
  } catch {
    return null;
  }
}
