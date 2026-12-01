# OpenWrt for GL-MT3600BE and Cudy TR3000

[OpenWrt 25.12.6](https://downloads.openwrt.org/releases/25.12.6/targets/mediatek/filogic/) for GL-MT3600BE and Cudy TR3000 v1 (`mediatek/filogic`), Linux 6.12.112. Includes LuCI with HTTPS, English and Russian, the Outline theme, Forkop, WireGuard, AmneziaWG, temperature sensors, and zram swap. GL-MT3600BE also includes fan control.

On a fresh install or factory reset: hostname `Beryl7` (GL-MT3600BE) or `TR3000` (Cudy), LAN `192.168.69.1/24`, LuCI at **https://192.168.69.1**. Change the network defaults in [files/etc/board.d/99-local-settings](files/etc/board.d/99-local-settings) and the hostname in `files/devices/<device>/etc/board.d/97-hostname`. These board defaults apply only when OpenWrt generates missing configuration files; upgrades with saved settings preserve the existing hostname and LAN configuration.

## Build

Requires Docker with Compose. Builds run in a Linux container with four parallel jobs by default.

Linux and macOS:

```sh
./build.sh
JOBS=8 ./build.sh                # Override the default JOBS=4
```

Windows: start Docker Desktop with the WSL 2 backend and Linux containers, then run in PowerShell:

```powershell
.\build.ps1
$env:JOBS = '8'; .\build.ps1
```

If PowerShell blocks scripts, run `Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass`. In WSL, use `./build.sh`. Keep shell scripts, patches, and package recipes at LF; `.gitattributes` handles this for new checkouts.

Both launchers use the same device selection and commands.

Select the device with `ROUTERFW_DEVICE`; GL-MT3600BE is the default:

| `ROUTERFW_DEVICE` | Hardware |
| --- | --- |
| `glinet_gl-mt3600be` | GL.iNet GL-MT3600BE |
| `cudy_tr3000-v1` | Cudy TR3000 v1, 128 MB flash |
| `cudy_tr3000-256mb-v1` | Cudy TR3000 v1, 256 MB flash |

The Cudy profiles use different NAND layouts. Match the flash capacity of the router; the images are not interchangeable. Both profiles are defined in the [locked OpenWrt sources](https://github.com/openwrt/openwrt/blob/64900e756efa667774214f9c6b17c113222e01f7/target/linux/mediatek/image/filogic.mk).

```sh
export ROUTERFW_DEVICE=cudy_tr3000-v1  # Or cudy_tr3000-256mb-v1
./build.sh reset-sources             # Required when switching devices
./build.sh
```

```powershell
$env:ROUTERFW_DEVICE = 'cudy_tr3000-256mb-v1'
.\build.ps1 reset-sources
.\build.ps1
```

The source tree is shared locally; changing devices requires `reset-sources`. Downloads, ccache, signing keys, and exported builds are preserved. Unset `ROUTERFW_DEVICE` to return to the default profile. The same variable works with native `python3 scripts/builder.py` commands.

Available commands:

| Command | Action |
| --- | --- |
| `image` | Build only the Docker image |
| `prepare` | Check out sources and feeds; apply patches |
| `configure` | Run and validate defconfig |
| `download` | Download package sources |
| `menuconfig` | Configure packages interactively |
| `shell` | Open Bash in `/work/openwrt` |
| `make -j1 package/htop/compile V=s` | Build a single package |
| `reset-sources` | Remove the source tree and compiled files |

For example, `./build.sh menuconfig`. To keep the selection:

```sh
cp artifacts/menuconfig.config configs/custom/menuconfig.config
```

In PowerShell: `Copy-Item artifacts/menuconfig.config configs/custom/menuconfig.config`.

Output: `artifacts/25.12.6/` for GL-MT3600BE, `artifacts/25.12.6-cudy_tr3000-v1/` or `artifacts/25.12.6-cudy_tr3000-256mb-v1/` for Cudy. Each device's directory is replaced after its successful build. The sysupgrade image is under:

```text
bin/targets/mediatek/filogic/openwrt-25.12.6-mediatek-filogic-glinet_gl-mt3600be-squashfs-sysupgrade.bin
```

The output also contains APKs, configuration, build metadata, and `SHA256SUMS`. Sources, downloads, and ccache stay in the Docker volume `routerfw_work`; signing keys stay in `.keys/`. Docker uses `linux/amd64`, emulated on Apple Silicon.

## Configuration

| Path | Contents |
| --- | --- |
| `configs/device/*.config` | Target, image, build settings, and OpenWrt kernel options |
| `configs/packages/*.config` | Package selections and dependencies of prebuilt APKs |
| `configs/devices/<device>/*.config` | Device selection and hardware-specific package overrides |
| `configs/custom/*.config` | Local overrides and saved menuconfig selections |
| `configs/kernel/*.config` | Linux kernel overrides, merged separately |
| `configs/devices/<device>/kernel/*.config` | Device-specific Linux kernel overrides |

OpenWrt fragments load in order: `device`, `packages`, `devices/<device>`, `custom`; files within each section load alphabetically. The last value wins. Linux overrides load from `kernel`, then `devices/<device>/kernel`. Configuration changes do not require `reset-sources`. Keep exactly the selected device enabled. The PWM fan driver is enabled only in the GL-MT3600BE configuration; the fan-control APK descriptors select that device on their third line.

Add packages to `configs/packages/*.config`:

```config
CONFIG_PACKAGE_htop=y
CONFIG_PACKAGE_curl=y
CONFIG_PACKAGE_tcpdump=m
```

`=y` includes a package in the firmware; `=m` builds a separate APK. Use `configs/custom/*.config` for other OpenWrt options.

Linux overrides in `configs/kernel/` use `CONFIG_*` without the OpenWrt `KERNEL_` prefix. They enable conntrack events and labels, netfilter egress, traffic-control actions, XFRM, TLS offload, FS-Cache, and `/proc/config.gz`, and set 16-port UART limits. They merge after target defaults, remain subject to Kconfig dependencies, and are exported as `kernel.config`.

## Packages and patches

| Path | Contents |
| --- | --- |
| `packages/<name>/` | Local package recipes, files, and patches |
| `apk/` | Prebuilt APKs or download descriptors |
| `files/` | Root filesystem overlay |
| `uci-defaults/` | First-boot shell scripts |
| `patches/openwrt/*.patch` | OpenWrt patches |
| `patches/feeds/<feed>/*.patch` | Feed patches |
| `patches/kernel/*.patch` | Linux source patches |

Each input directory also supports `devices/<device>/`. Shared inputs load first, followed by the selected device's files; a device file replaces a shared file with the same relative path. Other devices' directories and `.gitkeep` files are excluded from the build. For example:

```text
configs/devices/glinet_gl-mt3600be/fan.config
configs/devices/glinet_gl-mt3600be/kernel/thermal.config
apk/devices/cudy_tr3000-v1/example.apk
packages/devices/cudy_tr3000-v1/example/Makefile
files/devices/cudy_tr3000-v1/etc/config/example
files/devices/cudy_tr3000-v1/etc/board.d/97-hostname
patches/devices/glinet_gl-mt3600be/openwrt/150-gl-mt3600be-userspace-fan-control.patch
patches/devices/cudy_tr3000-v1/feeds/luci/100-example.patch
patches/devices/cudy_tr3000-v1/kernel/100-example.patch
```

APK files and UCI scripts must be directly inside their shared or device directory. A UCI script that collides with a file already supplied by the `files/` overlay is still an error.

After changing any of these or `openwrt.lock.json`, reset and rebuild:

```sh
./build.sh reset-sources
./build.sh
```

This preserves downloads, ccache, keys, and exported artifacts. Save source edits made inside Docker as patches before resetting.

OpenWrt and feed patches apply alphabetically within the shared layer, then within the device layer. Replacements retain the shared patch's position. They use `a/...` and `b/...` paths relative to the respective repository root. Kernel patches from both layers are staged together and apply in filename order after the upstream series during `target/linux/prepare`.

- [110-mt76-mt7996-always-apply-txd.patch](patches/openwrt/110-mt76-mt7996-always-apply-txd.patch) addresses slow IPv4 NAT downloads over Wi-Fi ([mt76 #1043](https://github.com/openwrt/mt76/issues/1043#issuecomment-4414905981)).
- The RTL822x SerDes backport corrects PHY initialization. A companion kernel patch enables PHY-mode EEE for the rate-matched RTL8221B WAN link, allowing the PHY to advertise 100/1000BASE-T EEE. The image includes `ethtool` for link diagnostics. ([SerDes backport](patches/openwrt/120-realtek-fix-rtl822x-serdes.patch), [PHY-mode EEE patch](patches/kernel/020-realtek-rtl8221b-enable-phy-mode-eee.patch), [OpenWrt #20967](https://github.com/openwrt/openwrt/issues/20967))
- Cudy TR3000 can still fail initial RTL8221B SerDes setup with `-110` (`ETIMEDOUT`), leaving WAN down. A [recovery patch](patches/kernel/030-realtek-rtl8221b-retry-serdes-timeout.patch) restores one hardware reset and retry for Clause 45 RTL8221B PHYs before configuring EEE. On an affected running image, `ip link set dev eth0 up` retries PHY attachment; a successful gigabit link reports `Speed: 1000Mb/s` in `ethtool eth0`. The firmware change requires a rebuild and boot testing on the router.
- [150-gl-mt3600be-userspace-fan-control.patch](patches/devices/glinet_gl-mt3600be/openwrt/150-gl-mt3600be-userspace-fan-control.patch) hands PWM fan control to LuCI for GL-MT3600BE. The kernel still throttles the CPU at 117 °C and shuts the router down at 125 °C.
- New Wi-Fi configurations default to the RU regulatory domain. On upgrade, an unset or `00` country on a built-in radio takes the other band's configured country, if available, or RU. Wi-Fi starts disabled on a fresh install.

The [GL-MT3600BE backport](patches/README.md) also includes the missing fixes from [plcharriere/gl-mt3600be-openwrt](https://github.com/plcharriere/gl-mt3600be-openwrt/tree/92b668321f968b3bfe3b6a1de23317fe0f3f52ad), adapted to the locked kernel and package versions. It adds MT7987 WED 3.1 and RSS, Ethernet/PPE fixes, Wi-Fi recovery and per-radio settings, hostapd fixes, PHY firmware v7.3, CPU frequency cooling, and board defaults. The NAND image geometry is corrected to 256 KiB erase blocks and 4096-byte pages. Hardware flow offloading is enabled on first boot only when no offloading preference or enabled SQM queue exists.

### WireGuard and AmneziaWG

[vpn.config](configs/packages/vpn.config) enables WireGuard and [AmneziaWG 3.1](https://github.com/Slava-Shchipunov/awg-openwrt/tree/03b62269e2edc168504f057cffaafda11b25ed92) with kernel modules, `wg` / `awg`, and LuCI support. Configure or import profiles in **Network → Interfaces**.

### Prebuilt APKs

| Package | Version | LuCI location |
| --- | --- | --- |
| [Outline](https://github.com/tickcount/luci-theme-outline/releases/tag/v1.4.1) | 1.4.1 | System → System → Language and Style |
| [Forkop](https://github.com/miuirussia/forkop/releases/tag/2.0.19), LuCI app and Russian translation | 2.0.19 | Services → Forkop |
| [sing-box-forkop](https://github.com/miuirussia/sing-box-forkop/releases/tag/v1.14.4-r25) | 1.14.4-r25, `base` with forkop-relay | — |
| [luci-app-h5000m-fancontrol](https://github.com/FAN789/luci-app-h5000m-fancontrol/releases/tag/v2.1.2), Russian translation | 2.1.2-r1 | System → Fan Control |
| [luci-app-temp-status](https://github.com/gSpotx2f/luci-app-temp-status), Russian translation | 0.8.1-r1 | Status page |

Outline is enabled by default and Bootstrap remains available. Fan control starts with the balanced curve and uses the separate `h5000m_fancontrol` UCI configuration. Selecting kernel protection only relinquishes PWM control and leaves CPU thermal protection active. Shared runtime dependencies are selected in `configs/packages/{outline,forkop,system}.config`; the PWM fan driver is selected in `configs/devices/glinet_gl-mt3600be/fan.config`. The `system.config` fragment also enables `zram-swap`.

To add a package, place its `.apk` in `apk/` or `apk/devices/<device>/`, or create `apk/example.apk.txt` with a download URL, SHA-256 and an optional device selector:

```text
https://example.com/example.apk
SKIP
glinet_gl-mt3600be
```

Replace `SKIP` with the checksum to verify the download. The optional third line lists device IDs separated by spaces, for example `cudy_tr3000-v1 cudy_tr3000-256mb-v1`. Omit it or leave it empty to allow every device. Unknown device IDs are errors. A descriptor inside `apk/devices/<device>/` must also match its third-line selector, if present. Excluded descriptors are never downloaded. The builder downloads the example as `example.apk`; a checksum mismatch or conflicting APK inputs stop the build.

Selected APKs enter the firmware without Kconfig entries. Device selection comes from directories and descriptor contents. They must match OpenWrt 25.12 and `aarch64_cortex-a53` or `noarch`. Select dependencies in `configs/packages/` or `configs/devices/<device>/`, or supply their APKs; missing dependencies fail the build. Use regular files with simple filenames. Copies are re-signed with the build key and exported under the device's artifact directory in `apk/`.

Update all download descriptors with Python 3 and either apk-tools 3 or Docker (no additional Python packages required). The updater uses `apk adbdump` to read dependencies; when no native `apk` is available, it runs a pinned Alpine image in Docker. Set `ROUTERFW_APK` to use a specific native APK executable.

```sh
./update.sh                 # Update apk/ filenames, URLs, and SHA-256 checksums
./update.sh --check         # Check without writing: exit 0 = current, 1 = updates, 2 = error
./update.sh /path/to/apk    # Use another descriptor directory
./update.sh --configs /path/to/configs  # Check against another build configuration
```

The updater discovers sources from existing URLs, without a separate package list. It supports GitHub release assets and `raw.githubusercontent.com` files. Versioned release tags follow the latest stable release; named rolling tags such as `continuous` stay on that release and are checked for replaced assets. Raw files follow the default branch within the same directory (for example, `25.12`) and are pinned to a commit; unchanged packages retain their existing pin.

Package names, architectures, variants (such as sing-box `base`), and the third-line device selector are preserved. Descriptors in `apk/devices/<device>/` are updated in place. Before any descriptors are written, dependencies are checked separately for every device using its effective config and APK layers. APKs restricted to another device cannot satisfy dependencies. Dependencies must already be selected with `CONFIG_PACKAGE_...=y` or `=m`, be a base package (`base-files`, `libc`, `kernel`), or be supplied by another local APK. The check respects config fragment order and disabled options and reads local APK `provides`. When a dependency needs a virtual provider, the updater reads `provides` from the official package indexes for the release, target, architecture, and feeds in `openwrt.lock.json`; only packages already selected in the config can provide it. The architecture comes from the checksum-pinned `profiles.json`. Providers available only in custom feeds must be supplied as local APKs. Missing dependencies stop the update with exit code 2 and list the requiring packages and dependency constraints. Configuration files are never updated automatically. Version compatibility and transitive dependencies are still resolved by APK during the firmware build.

Missing or ambiguous matches, failed downloads, invalid APK metadata, and filename conflicts also stop the update before any descriptors are written. Local `.apk` binaries are inspected for dependencies and remain unchanged. New GitHub descriptors using the same filename conventions are picked up automatically. Other sources can be updated manually. Set `GH_TOKEN` or `GITHUB_TOKEN` to raise the GitHub API rate limit.

After updating locally, reset and rebuild. Included descriptors pin SHA-256 checksums. Temp-status URLs are pinned to a commit.

### Phobos kernel relay

`kmod-forkop-relay` is built from the local [forkop-relay package](packages/forkop-relay/README.md) and loaded at boot. With the matching sing-box-forkop APK and `"kernel": true`, it handles Phobos obfuscation in the kernel. Direct IPv4 uses kernel UDP; `detour` uses a Go bridge for outbound transport while keeping obfuscation in the module. Unsupported Phobos settings retain the Go relay. The package documentation describes the control interface, limits and checks.

### Third-party feeds

Add an entry to the `feeds` array in `openwrt.lock.json`:

```json
{
  "name": "extra",
  "url": "https://github.com/OWNER/openwrt-packages.git",
  "commit": "REPLACE_WITH_FULL_40_CHARACTER_COMMIT_SHA"
}
```

Use feeds compatible with OpenWrt 25.12 and APK, then select their packages in `configs/packages/`. Local recipes should pin `PKG_SOURCE_VERSION` and source archive hashes.

### First-boot scripts

Place shell scripts directly in `uci-defaults/`. The builder checks them with `sh -n` and installs them in `/etc/uci-defaults/` with mode `0755`. Subdirectories, symlinks, and filenames duplicated in `files/etc/uci-defaults/` are rejected.

OpenWrt removes scripts after they succeed and retries failed scripts. Make them safe to repeat and return zero only after configuration succeeds.

Scripts from a new image also run after upgrades with saved settings. Use `files/etc/board.d/` (or its device-specific overlay) for hostname and network defaults consumed by `config_generate`, so restored configuration files stay intact.

## Kernel modules

`kernel.vermagic_mode` defaults to `"official"`. The builder writes the release hash `f0a7348f9cb959e1bf4d0447669b031e` to the override file, and `100-vermagic-override.patch` copies it into the kernel build. The builder checks the kernel version before building and the hash before export. The firmware includes the official APK kmod repository. `CONFIG_KERNEL_KALLSYMS` remains disabled.

The backport changes WED, flowtable, and wireless interfaces. The forced hash does not restore their binary compatibility; affected modules need a matching build. Compatibility of unrelated official modules has not been verified. To calculate the hash from the kernel configuration instead, set `kernel.vermagic_mode` to `"native"`, then reset sources and rebuild.

## GitHub Actions

[update.yml](.github/workflows/update.yml) checks APK updates daily at 03:23 UTC (06:23 Moscow) and supports manual runs. It validates dependencies before committing changed descriptors to the selected branch as `github-actions[bot]`, then explicitly starts `build.yml` for that branch. A missing dependency fails the job without a commit or build. No changes means no commit or build. It uses the built-in `GITHUB_TOKEN` with contents and actions write permissions; no additional secret is needed. Branch rules must allow the bot to push. Updater tests also run on pushes and pull requests that change its code or workflow.

[build.yml](.github/workflows/build.yml) builds all three device profiles in parallel on Ubuntu 24.04 on pushes to `main`, `v*` tags, or manual runs. Each profile has its own compiler cache and uploaded artifact. It uses the same builder and inputs as Docker.

After all profiles succeed, builds publish firmware, a supplementary build archive, build metadata, and checksums for each device as a prerelease. The archive contains packages, configuration, supporting build metadata, and its own checksums; firmware images (including initramfs kernel images) and `build-manifest.json` are published separately and excluded from the archive. Cudy metadata and checksum filenames include the device name to avoid collisions:

- `main` updates the rolling `prerelease` release and tag. Failed, cancelled, or outdated builds do not move the tag.
- `v*` tags create separate releases.
- Manual runs on other branches use `ci-<run>-<attempt>` tags.

Generate an OpenWrt APK signing key with OpenSSL and upload it as a repository secret using an authenticated GitHub CLI from the repository root.

```sh
./scripts/generate-apk-key.sh
gh secret set APK_PRIVATE_KEY < .keys/private-key.pem
```

The script reuses an existing private key. To set the secret in the GitHub web UI, open **Settings → Secrets and variables → Actions → New repository secret** and paste the full contents of `.keys/private-key.pem` into `APK_PRIVATE_KEY`, including the PEM header and footer. The builder derives the public key from the private key. Without the secret, each CI build generates a new key.

Actions caches downloads and ccache, including after failed builds. It rebuilds the source tree and toolchain each run; cache statistics appear in the job summary.

## Build reproducibility

`openwrt.lock.json` pins OpenWrt and feed commits, release metadata, and the source epoch. The Ubuntu image and apt packages are not pinned; installed versions are recorded in `builder-packages.txt`. Bit-for-bit reproducibility has not been verified.

Local builds reuse the signing key in `.keys/`. Copy it separately when building on another machine; never publish `private-key.pem`. Only the public key is exported.

## Checks

```sh
./build.sh configure
docker compose run --rm --entrypoint python3 builder -m unittest discover -s /inputs/tests
```

On Windows, use `.\build.ps1 configure`. Launcher checks run without Docker:

```powershell
.\tests\test_build_windows.ps1
```

[test-windows.yml](.github/workflows/test-windows.yml) runs these checks in Windows PowerShell 5.1 and PowerShell 7.
