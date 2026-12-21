import { defineConfig } from 'astro/config';
import icon from 'astro-icon';

export default defineConfig({
  site: 'https://tfraudet.github.io',
  base: '/z1',
  output: 'static',
  integrations: [icon()],
});
