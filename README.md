# Deskflow Wired

Deskflow Wired is an independent fork of [Deskflow](https://github.com/deskflow/deskflow) for sharing a keyboard, mouse, and clipboard between a Windows computer and an Ubuntu desktop connected by an Ethernet cable.

Get the Windows MSI and Ubuntu Flatpak from [Deskflow Wired releases](https://github.com/IenDonshin/deskflow_wired/releases).

## Using a build

The default roles are Windows for the keyboard and mouse and Ubuntu for the client. Sign in on both computers, start Deskflow Wired, and connect the cable. Direct Ethernet uses link-local addressing, so neither computer needs a fixed address. On the first connection, compare and confirm the Deskflow certificate fingerprints on both computers. The Windows app then opens the Ubuntu SSH terminal. On that first SSH connection, confirm the SSH host key and authenticate to Ubuntu so the app can register its dedicated public key. Future cable connections reuse the trusted identity and key. The Windows menu allows disabling the automatic SSH terminal.

Copy text or an image in its source application, or select files and folders in Explorer or Nautilus and copy them. Switch to the other computer and paste. File selections are copied in both directions and cached locally on receipt. File payloads are bounded at 64 MiB, and the server's clipboard size setting can impose a lower limit. The existing Linux Wayland clipboard path requires compositor support for the remote desktop clipboard portal. The X11 path uses native GNOME file-selection and URI formats.

Wired mode runs the Windows core as the signed-in desktop user by default. Windows-to-Ubuntu file copying requires this mode. Selecting **Always run as system** enables control at the login screen and UAC prompts.

## Build and install

Use the upstream [build guide](https://github.com/deskflow/deskflow/blob/master/docs/dev/build.md) for compiler and Qt prerequisites.

- **Windows** runs the generated MSI to install the app, login startup, and the discovery firewall rule. The OpenSSH Client can be enabled as part of installation with [the Windows installer script](deploy/windows/install-deskflow-wired.ps1).
- **Ubuntu** can use a native DEB on versions that provide the required libraries. The package includes a low-priority NetworkManager profile for direct Ethernet and depends on OpenSSH Server. On Ubuntu versions with older libraries, build a Flatpak with [the manifest](deploy/linux/flatpak/org.deskflow.deskflow.yml) and install it with [the Ubuntu installer script](deploy/linux/install-deskflow-wired). Keep `deskflow-wired.nmconnection` and `deskflow-wired-update` beside the installer.

## Updates

Windows checks for stable releases at startup and every 12 hours while the app is running. Click **Update available** to download and verify the MSI and open Windows Installer. **Help → Check for Updates** runs an on-demand check. Native Linux packages can open the release page and use their distribution's package manager for installation.

The Ubuntu Flatpak installer enables a user timer that checks approximately twice a day and installs a verified bundle for the current architecture. A running Deskflow session keeps its current version until the app is reopened. The **Check for updates** setting controls background checks on both platforms.

GitHub Actions embeds the publisher when building this repository as `owner/deskflow_wired`. For a local build, pass `-DDESKFLOW_WIRED_RELEASE_REPOSITORY=owner/deskflow_wired` to CMake. Publish stable tags in the form `vX.Y.Z`, with `deskflow-wired-X.Y.Z-win-x64.msi` or `-win-arm64.msi` and `deskflow-wired-X.Y.Z-linux-x86_64.flatpak` or `-linux-aarch64.flatpak`. The updater uses the asset size and SHA-256 digest reported by that repository's GitHub Releases API. Development builds without a configured publisher can run with updates disabled.

This fork retains Deskflow's [GPL-2.0 license](LICENSE) and upstream attribution.
