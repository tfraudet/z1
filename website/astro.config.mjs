import { defineConfig } from 'astro/config';
import icon from 'astro-icon';

export default defineConfig({
  site: 'https://tfraudet.github.io',
  base: '/za0',
  output: 'static',
  integrations: [icon()],
  // The screenshot and the icon are imported from the assets folder of the repository.
  vite: { server: { fs: { allow: ['.', '../assets'] } } },
});
