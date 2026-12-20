# UAC Switch

[![Windows build and tests](https://github.com/xxxNULLxxx/uac-switch/actions/workflows/windows.yml/badge.svg?branch=main)](https://github.com/xxxNULLxxx/uac-switch/actions/workflows/windows.yml)
[MIT license](LICENSE) · Windows 11 x64 · C++20 / Win32

See whether User Account Control (UAC) is active **right now** and whether a different setting is waiting for a restart. Open the panel from the taskbar or from a small desktop indicator.

![UAC Switch in light and dark mode. The first panel shows UAC enabled. The second shows a pending change with options to undo or restart.](docs/preview.png)

> [!WARNING]
> Disabling UAC reduces protection for every user of the computer. Keep UAC enabled for everyday use. Review [Microsoft’s UAC guidance](https://learn.microsoft.com/en-us/windows/security/application-security/application-control/user-account-control/settings-and-configuration) before changing the policy.

## Build and install

The installer uses the [Windows per-user Programs folder](https://learn.microsoft.com/en-us/windows/win32/shell/knownfolderid), normally `%LOCALAPPDATA%\Programs\UAC Switch`. It creates a Start menu entry and leaves the desktop free of files and shortcuts.

**Upgrading from 1.0.0?** Unpin the old icon and use Installed Apps to uninstall the desktop version first. Install the new version and pin it from Start. Your UAC policy stays unchanged.

Use Windows 11 x64 and Visual Studio 2022 or 2026 with **Desktop development with C++**, a Windows SDK and the C++ CMake tools. Use CMake 3.24 or newer for VS 2022, or [4.2 or newer for VS 2026](https://cmake.org/cmake/help/latest/generator/Visual%20Studio%2018%202026.html).

From Developer PowerShell for Visual Studio, build the app and setup program together. If you downloaded the source ZIP, open the extracted project folder and start with the first `cmake` command.

```powershell
git clone https://github.com/xxxNULLxxx/uac-switch.git
Set-Location uac-switch
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
```

Building leaves Windows settings alone. The single setup file contains the app and uninstaller. You can copy it anywhere or run it directly from the build folder.

```powershell
& ".\build\Release\Install UAC Switch.exe"
```

1. Review the destination, choose whether the desktop indicator should start at sign-in, then select **Install**. Choose **Open UAC Switch** or open it later from Start. To pin it, right-click the Start result and choose **Pin to taskbar**.
2. You can remove the source and build directories after installation. The Start shortcut, sign-in entry and uninstaller all use the installed copy.
3. To upgrade, uninstall the old version first. The installer refuses to overwrite an existing installation.

Setup runs as the current user and requires no administrator rights. For unattended deployment, `--quiet` uses the default indicator and sign-in settings, returns a Windows error code on failure and leaves the app closed. Installation never changes the machine's UAC policy.

The installation and Start menu folders must be on local fixed drives. Setup rejects paths redirected through junctions or symbolic links. Running the app directly from the build directory leaves the installed indicator controls unavailable.

## Use the indicator

- **Click** the badge to open the panel. **Right-click** it or select the gear to choose a corner of the primary display, toggle **Always on top**, or exit.
- Turn off **Desktop indicator** to hide the badge and remove its sign-in entry. Closing the panel keeps the app running only while the indicator is enabled.
- Opening the panel leaves the policy unchanged. The app names the proposed action and asks for confirmation. Windows can request administrator approval. Restarting requires a separate confirmation.

| Badge | Meaning |
| --- | --- |
| UAC enabled / UAC disabled | The current session and saved configuration agree. |
| UAC on · Prompts off | UAC is active, but the administrator prompt policy allows automatic approval. |
| Restart required | The saved setting differs from the current session. You can undo the pending change before restarting. |
| UAC unverified | The app could not verify the current session or subscribe to changes. Open the panel for details. |
| UAC unavailable | The saved policy could not be read or validated. The panel offers a retry. |

## What gets installed

The per-user installer places `UAC Switch.exe` and `Uninstall UAC Switch.exe` in the application's own folder under the current user's Programs directory. The panel and badge share a process. Windows registry notifications drive status updates. No service, scheduled task or network connection is required.

| Current-user registry location | Purpose |
| --- | --- |
| `HKCU\Software\UAC Switch` | Indicator position, window order and installation identifier |
| `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` | One `UAC Switch` value while the indicator is enabled |
| `HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\UAC Switch` | Installed Apps and Control Panel registration |

The machine-wide setting is separate. A confirmed policy change updates `EnableLUA`. UAC Switch reads the administrator prompt setting and leaves it unchanged.

## Uninstall

Choose **UAC Switch → Uninstall** in Windows Installed Apps or Control Panel, or open `Uninstall UAC Switch.exe` in the installation folder. All three routes run the same program.

The uninstaller closes the app, removes its files, shortcut and registration, and asks Windows to unpin it. If Windows keeps the pin, follow the prompt to unpin it manually. The uninstaller uses a temporary copy to remove itself. It keeps unrelated files and leaves the saved UAC policy **unchanged**, including any pending change.

## Development

See [Contributing](CONTRIBUTING.md) for the source layout, test commands and implementation notes. The code and original icons are available under the [MIT license](LICENSE).
