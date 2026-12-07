# Deskflow Wired

Deskflow Wired is an independent fork of [Deskflow](https://github.com/deskflow/deskflow) for sharing a keyboard, mouse, and clipboard over a direct Ethernet connection between computers running Windows, macOS, or Ubuntu.

Get the Windows MSI, macOS DMG, and Ubuntu Flatpak from [Deskflow Wired releases](https://github.com/IenDonshin/deskflow_wired/releases).

## Using a build

1. Open Deskflow Wired on both computers and check **Edit → Direct Ethernet**. Set the computer with the keyboard and mouse to **Server** and the other to **Client**. Windows defaults to Server, and macOS and Ubuntu default to Client. For two Windows PCs, select Client on the controlled PC.
2. Connect the computers with an Ethernet cable. A built-in port, USB Ethernet adapter, or dock Ethernet port works. Leave IPv4 set to automatic on the direct Ethernet connection. Discovery uses the self-assigned `169.254.x.x` addresses on that connection and starts when it finds the other app. Plug the cable back in to reconnect to the paired computer.
3. On the first connection, compare and confirm the Deskflow certificate fingerprints on both computers. To switch to a different computer, disconnect the previous one and choose **Edit → Pair another wired computer** on any side that is still paired to a different computer.

On macOS, drag `Deskflow.app` from the DMG into Applications. Allow Deskflow and `deskflow-core` in **System Settings → Privacy & Security → Accessibility**. On macOS versions that prompt for Local Network access, allow it so Deskflow can discover and connect to the other computer. To launch Deskflow at sign-in, add it under **System Settings → General → Login Items**.

When Windows controls Ubuntu, the Windows app can open the Ubuntu SSH terminal. On the first SSH connection, confirm the SSH host key and authenticate to Ubuntu so the app can register its dedicated public key. Future cable connections reuse the trusted identity and key. Use **Edit → Open wired SSH terminal** on Windows to control this behavior.

Copy text or an image in its source application, switch to the other computer, and paste. On Windows and Ubuntu, you can also copy files and folders in Explorer or Nautilus. File selections are copied in both directions and cached locally on receipt. File payloads are bounded at 64 MiB, and the server's clipboard size setting can impose a lower limit. The existing Linux Wayland clipboard path requires compositor support for the remote desktop clipboard portal. The X11 path uses native GNOME file-selection and URI formats.

Wired mode runs the Windows core as the signed-in desktop user by default. Windows-to-Ubuntu file copying requires this mode. Selecting **Always run as system** enables control at the login screen and UAC prompts.

## Build and install

Use the upstream [build guide](https://github.com/deskflow/deskflow/blob/master/docs/dev/build.md) for compiler and Qt prerequisites.

- **Windows** runs the generated MSI to install the app, login startup, and the discovery firewall rule. The OpenSSH Client can be enabled as part of installation with [the Windows installer script](deploy/windows/install-deskflow-wired.ps1).
- **macOS** builds a DMG with `cmake --build build --target package`. Use the DMG for your Mac's architecture (`arm64` for Apple silicon, `x86_64` for Intel).
- **Ubuntu** can use a native DEB on versions that provide the required libraries. The package includes a low-priority NetworkManager profile for direct Ethernet and depends on OpenSSH Server. On Ubuntu versions with older libraries, build a Flatpak with [the manifest](deploy/linux/flatpak/org.deskflow.deskflow.yml) and install it with [the Ubuntu installer script](deploy/linux/install-deskflow-wired). Keep `deskflow-wired.nmconnection` and `deskflow-wired-update` beside the installer.

## Updates

Windows checks for stable releases at startup and every 12 hours while the app is running. Click **Update available** to download and verify the MSI and open Windows Installer. **Help → Check for Updates** runs an on-demand check. Native Linux packages can open the release page and use their distribution's package manager for installation.

The Ubuntu Flatpak installer enables a user timer that checks approximately twice a day and installs a verified bundle for the current architecture. A running Deskflow session keeps its current version until the app is reopened. The **Check for updates** setting controls background checks on both platforms.

GitHub Actions embeds the publisher when building this repository as `owner/deskflow_wired`. For a local build, pass `-DDESKFLOW_WIRED_RELEASE_REPOSITORY=owner/deskflow_wired` to CMake. Publish stable tags in the form `vX.Y.Z`. Packages use `deskflow-wired-X.Y.Z` followed by `-win-x64.msi` or `-win-arm64.msi`, `-macos-arm64.dmg` or `-macos-x86_64.dmg`, and `-linux-x86_64.flatpak` or `-linux-aarch64.flatpak`. The Windows and Flatpak updaters use the asset size and SHA-256 digest reported by that repository's GitHub Releases API. On macOS, the update notification opens the release page. Development builds without a configured publisher can run with updates disabled.

This fork retains Deskflow's [GPL-2.0 license](LICENSE) and upstream attribution.
