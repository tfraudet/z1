const repository = 'tfraudet/za0';
const api = `https://api.github.com/repos/${repository}`;

class RepositoryAccessError extends Error {
  constructor(status) {
    super(`Cannot access GitHub repository: HTTP ${status}`);
    this.status = status;
  }
}

class ReleaseAccessError extends Error {
  constructor(status) {
    super(`Cannot fetch latest GitHub release: HTTP ${status}`);
    this.status = status;
  }
}

// Releases up to 1.0.1 were published under the former name, Z1.
export const downloads = [
  { id: 'mac-installer', platform: 'macOS', format: 'Installer', pattern: /^(?:ZA0|Z1)-.+-macOS\.pkg$/ },
  { id: 'mac-vst3', platform: 'macOS', format: 'VST3', pattern: /^(?:ZA0|Z1)-.+-macOS-VST3\.zip$/ },
  { id: 'mac-au', platform: 'macOS', format: 'AU', pattern: /^(?:ZA0|Z1)-.+-macOS-AU\.zip$/ },
  { id: 'mac-standalone', platform: 'macOS', format: 'Standalone', pattern: /^(?:ZA0|Z1)-.+-macOS-Standalone\.zip$/ },
  { id: 'win-vst3', platform: 'Windows', format: 'VST3', pattern: /^(?:ZA0|Z1)-.+-Windows-VST3\.zip$/ },
  { id: 'win-standalone', platform: 'Windows', format: 'Standalone', pattern: /^(?:ZA0|Z1)-.+-Windows-Standalone\.zip$/ },
];

export function mapRelease(release) {
  if (!release || release.draft || release.prerelease || typeof release.tag_name !== 'string'
      || typeof release.html_url !== 'string' || !Array.isArray(release.assets)) {
    throw new Error('GitHub returned invalid or non-stable release metadata');
  }
  return {
    version: release.tag_name,
    url: release.html_url,
    assets: downloads.map(({ pattern, ...download }) => {
      const matches = release.assets.filter((asset) =>
        typeof asset.name === 'string' && pattern.test(asset.name)
        && typeof asset.browser_download_url === 'string');
      if (matches.length > 1) throw new Error(`Multiple release assets match ${download.id}`);
      return { ...download, url: matches[0]?.browser_download_url ?? null };
    }),
  };
}

export async function getLatestRelease({ fetcher = fetch, token = process.env.GITHUB_TOKEN } = {}) {
  const headers = { Accept: 'application/vnd.github+json', 'X-GitHub-Api-Version': '2022-11-28' };
  if (token) headers.Authorization = `Bearer ${token}`;
  const request = (url) => fetcher(url, { headers });
  const response = await request(`${api}/releases/latest`);
  if (response.status === 404) {
    // GitHub also returns 404 for inaccessible private repositories.
    const repo = await request(api);
    if (!repo.ok) throw new RepositoryAccessError(repo.status);
    return null;
  }

  if (!response.ok) throw new ReleaseAccessError(response.status);
  return mapRelease(await response.json());
}

export async function getReleaseForSite({ dev = false, token = process.env.GITHUB_TOKEN, fetcher = fetch } = {}) {
  try {
    return { release: await getLatestRelease({ token, fetcher }), releaseUnavailable: false };
  } catch (error) {
    const inaccessibleRepository = error instanceof RepositoryAccessError && error.status === 404;
    const accessDenied = (error instanceof ReleaseAccessError || error instanceof RepositoryAccessError)
      && (error.status === 403 || error.status === 429);
    if (!dev || (!inaccessibleRepository && !accessDenied)) throw error;
    console.warn(`${error.message}. Release data unavailable in local development; check GITHUB_TOKEN permissions or GitHub API rate limits.`);
    return { release: null, releaseUnavailable: true };
  }
}
