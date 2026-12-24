import assert from 'node:assert/strict';
import test from 'node:test';
import { downloads, getLatestRelease, getReleaseForSite, mapRelease } from '../src/lib/release.mjs';

const names = [
  'ZA0-1.0.1-macOS.pkg', 'ZA0-1.0.1-macOS-VST3.zip', 'ZA0-1.0.1-macOS-AU.zip',
  'ZA0-1.0.1-macOS-Standalone.zip', 'ZA0-1.0.1-Windows-VST3.zip',
  'ZA0-1.0.1-Windows-Standalone.zip',
];
const release = {
  tag_name: 'v1.0.1', html_url: 'https://github.com/tfraudet/za0/releases/tag/v1.0.1',
  draft: false, prerelease: false,
  assets: names.map((name) => ({ name, browser_download_url: `https://example.com/${name}` })),
};
const response = (status, data) => ({ status, ok: status >= 200 && status < 300, json: async () => data });

test('maps all six actual assets, independent of tag version', () => {
  const result = mapRelease({ ...release, tag_name: 'v-different' });
  assert.equal(result.assets.length, downloads.length);
  assert.deepEqual(result.assets.map((asset) => asset.url), names.map((name) => `https://example.com/${name}`));
});
test('maps the assets of the releases published as Z1', () => {
  const oldNames = names.map((name) => name.replace(/^ZA0-/, 'Z1-'));
  const assets = oldNames.map((name) => ({ name, browser_download_url: `https://example.com/${name}` }));
  assert.deepEqual(mapRelease({ ...release, assets }).assets.map((asset) => asset.url),
    oldNames.map((name) => `https://example.com/${name}`));
});
test('marks missing assets and rejects duplicate or unstable releases', () => {
  assert.equal(mapRelease({ ...release, assets: [] }).assets[0].url, null);
  assert.throws(() => mapRelease({ ...release, prerelease: true }));
  assert.throws(() => mapRelease({ ...release, assets: [release.assets[0], release.assets[0]] }));
});
test('distinguishes no release from inaccessible repository and API errors', async () => {
  let calls = 0;
  assert.equal(await getLatestRelease({ fetcher: async () => response(++calls === 1 ? 404 : 200) }), null);
  await assert.rejects(getLatestRelease({ fetcher: async () => response(404) }), /repository.*404/);
  await assert.rejects(getLatestRelease({ fetcher: async () => response(403) }), /release.*403/);
  await assert.rejects(getLatestRelease({ fetcher: async () => { throw new Error('offline'); } }), /offline/);
});
test('sends token to GitHub and returns the mapped release', async () => {
  const result = await getLatestRelease({ token: 'test-token', fetcher: async (url, options) => {
    assert.match(url, /\/releases\/latest$/);
    assert.equal(options.headers.Authorization, 'Bearer test-token');
    return response(200, release);
  } });
  assert.equal(result.version, 'v1.0.1');
});
test('local development warns on access and rate-limit errors without hiding production errors', async () => {
  const fetcher = async () => response(404);
  const warning = console.warn;
  const messages = [];
  console.warn = (message) => messages.push(message);
  try {
    const unavailable = { release: null, releaseUnavailable: true };
    assert.deepEqual(await getReleaseForSite({ dev: true, token: '', fetcher }), unavailable);
    assert.match(messages[0], /GITHUB_TOKEN/);
    await assert.rejects(getReleaseForSite({ dev: false, token: '', fetcher }), /repository.*404/);
    assert.deepEqual(await getReleaseForSite({ dev: true, token: 'invalid', fetcher }), unavailable);
    for (const status of [403, 429]) {
      for (const token of ['', 'token']) {
        assert.deepEqual(await getReleaseForSite({ dev: true, token, fetcher: async () => response(status) }), unavailable);
        await assert.rejects(getReleaseForSite({ dev: false, token, fetcher: async () => response(status) }), new RegExp(`release.*${status}`));
      }
    }
    await assert.rejects(getReleaseForSite({ dev: true, token: '', fetcher: async () => response(500) }), /release.*500/);
    await assert.rejects(getReleaseForSite({ dev: true, token: '', fetcher: async () => { throw new Error('offline'); } }), /offline/);
  } finally {
    console.warn = warning;
  }
});
