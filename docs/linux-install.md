# Install BWinfo on Debian or Ubuntu

Download the `bwinfo-X.Y.Z-linux-amd64.deb` release asset on a 64-bit x86 system. Open a terminal in the download directory and replace `X.Y.Z` with the downloaded version.

```sh
sudo apt install ./bwinfo-X.Y.Z-linux-amd64.deb
bwinfo --version
```

Open **BWinfo** from the application menu or run `bwinfo --ui` as your regular user. The dashboard requires a working Vulkan driver. APT installs the recommended Mesa Vulkan driver by default if a compatible Vulkan provider is missing. The CLI and diagnostics run without a graphical session.

If APT reports an unavailable library version, check the package requirements with `dpkg-deb -f ./bwinfo-X.Y.Z-linux-amd64.deb Depends`.

## Upgrade or remove

Download a newer `.deb` and run `sudo apt install ./bwinfo-X.Y.Z-linux-amd64.deb` with the new filename. To uninstall, run `sudo apt remove bwinfo`.

## Diagnostics and replay

Run `bwinfo --diagnose` for a readable report or `bwinfo --diagnose --json` for structured output. The diagnostics guide, desktop controls, and wgpu-native license are in `/usr/share/doc/bwinfo/`. To try the dashboard with a bundled recording, run:

```sh
bwinfo --replay /usr/share/doc/bwinfo/example.ndjson
```
