// SPDX-License-Identifier: AGPL-3.0-only
import { packager } from '@electron/packager';
import { fileURLToPath } from 'node:url';

const directory = fileURLToPath(new URL('.', import.meta.url));
const [platform, arch, out = 'dist'] = process.argv.slice(2);
if (!['darwin', 'win32'].includes(platform) || !['arm64', 'x64', 'universal'].includes(arch) ||
    (platform !== 'darwin' && arch === 'universal')) {
  console.error('Usage: node package.mjs darwin|win32 arm64|x64 [output directory]');
  process.exit(2);
}

const paths = await packager({
  dir: directory, platform, arch, out, overwrite: true,
  name: 'SamplOS Remote', appBundleId: 'org.opensampl.remote',
  appCategoryType: 'public.app-category.music',
  electronZipDir: process.env.OPENSAMPL_ELECTRON_ZIPS,
  download: process.env.ELECTRON_CACHE ? { cacheRoot: process.env.ELECTRON_CACHE } : undefined,
  extendInfo: {
    NSLocalNetworkUsageDescription: 'SamplOS Remote receives the MPC display over its USB network connection.',
    NSCameraUsageDescription: 'SamplOS Remote uses the MPC Sample USB camera to show its display.',
  },
  ignore: path => /^\/(?:dist|test|node_modules)(?:\/|$)|^\/(?:package-lock\.json|package\.mjs|\.gitignore)$/.test(path),
});
paths.forEach(path => console.log(path));
