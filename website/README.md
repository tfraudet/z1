# ZA0 website

The website is a static Astro project. It uses the project screenshot and icon in `../assets`, and builds download links from the latest published, non-prerelease GitHub Release. It does not host binaries or ROMs.

## Development

Use Node.js 22 (or another Node version supported by the installed Astro version):

```sh
cd website
npm ci
npm test
npm run dev
npm run build
npm run preview
```

The development server and build call the GitHub API. For a private repository or to avoid unauthenticated rate limits, set `GITHUB_TOKEN` to a token with read access to repository contents:

```sh
GITHUB_TOKEN="$(gh auth token)" npm run dev
# For a production build:
GITHUB_TOKEN="$(gh auth token)" npm run build
```

The token is used only on the server and must never be committed. Local development still renders if the repository is inaccessible or GitHub rejects the request (403 or 429), with a warning in the downloads section and terminal. Check the token's access and GitHub API rate limits, and restart the server after changing the token. A repository with no release shows an unavailable message; inaccessible repositories, rate limits, and other API failures still fail production builds.

English and French text lives in `src/lib/site.mjs` and `src/components/Guide.astro`. Keep both languages and their corresponding pages in sync. Download asset patterns are defined in `src/lib/release.mjs`; update them and the tests if the release workflow's package names change. URLs come from actual release assets, not inferred versions.

Icons use Astro Icon with the Font Awesome Solid and Brands icon sets and are rendered as static SVGs. Font Awesome icons are licensed under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/); attribution is in the site footer.
If you see `Cannot find module 'virtual:astro-icon'` during development, stop and restart `npm run dev` so Astro loads the integration from `astro.config.mjs`.

## GitHub Pages

In repository settings, enable Pages and select **GitHub Actions** as the source. `.github/workflows/pages.yml` builds and deploys changes from `main`, supports manual dispatch, and refreshes on published release events. The existing binary build workflow also invokes it directly after creating a tagged release: releases created with `GITHUB_TOKEN` do not reliably trigger another workflow through a release event. The deployment always builds the `main` branch website.

The current configuration targets `https://tfraudet.github.io/za0/`. Update `site` and `base` in `astro.config.mjs` if the repository location or domain changes. GitHub Pages availability and visibility depend on the repository's visibility and GitHub plan. This repository is currently private; anonymous visitors cannot download private release assets, and public distribution requires appropriate repository/asset visibility and Pages configuration.

## Analytics

Visits are counted with [Umami Cloud](https://cloud.umami.is) (cookieless). The script is added in `src/layouts/Layout.astro`, only in production builds where `UMAMI_WEBSITE_ID` is set (the Pages workflow reads it from the repository variable of the same name, **Settings > Secrets and variables > Actions > Variables**). It only counts visits on the host name of `site` in `astro.config.mjs` (`data-domains`), so local previews are not counted. To check the generated markup locally, run `UMAMI_WEBSITE_ID=<id> npm run build`.

The website ID can be shared with other sites, so every pageview and event is tagged `za0` (`data-tag`, filterable in the dashboard) and carries `site: "za0"` and `lang` in its data. Custom events, set with `data-umami-event` attributes: `download` (with `platform`, `format` and `version`), `hero-download` and `footer-source`.
