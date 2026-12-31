# Install BWinfo on Windows

Use **BWinfo-Setup.exe** from the 0.4.0 build or a later [release](https://github.com/hasnaina955/BWinfo/releases) for Windows 10 or 11 x64. The app requires an x86-64-v3 CPU, including AVX2. Setup and the update manager use .NET Framework 4.8. No administrator account is required.

1. Compare the result of `Get-FileHash .\BWinfo-Setup.exe -Algorithm SHA256` with the matching entry in `SHA256SUMS.txt` from the same build. Windows may warn that the publisher is unknown. The current Windows binaries are unsigned.
2. Open the installer as your regular Windows user. Setup includes the application and works offline. Leave **Automatically install stable updates from GitHub each day** checked, or clear the checkbox for manual updates only.
3. Choose **Install**, then open **BWinfo** from Start. The files are in `%LOCALAPPDATA%\Programs\BWinfo`. Setup adds shortcuts for the current user and an entry in Windows Settings. It does not install drivers or enable elevated sensors.

For a portable copy, use the [standalone application](https://github.com/hasnaina955/BWinfo/releases/latest/download/bwinfo.exe) or Windows ZIP. Portable copies do not register an updater or contact GitHub for updates.

## Update or remove BWinfo

- **Check now** — Close BWinfo, then open **BWinfo - Check and install updates** in Start. This installs a newer stable release if available. The result appears after the check completes.
- **Change the schedule** — Open **BWinfo - Update settings** in Start. Saving with the checkbox cleared removes the scheduled task. Saving with it selected creates or refreshes the task. If your organization blocks scheduled tasks, use the manual check.
- **Remove** — Close BWinfo. In Windows Settings, open **Apps**, find **BWinfo**, and select **Uninstall**. This removes the application, updater, scheduled task and shortcuts for your account. Recordings, settings and other files are preserved. Windows may retain a retired update manager as a temporary file until Temp cleanup.

The scheduled task is named `BWinfo update <user SID>`. Its first check is scheduled about 15 minutes after you enable it. It runs daily with your regular permissions while signed in. Windows can run a missed check later. A running app, network failure or rejected download defers the update until a later check. No background service runs continuously. Reopen BWinfo after a successful update. To refresh the update manager itself, run the latest installer.

If Windows cannot reach Task Scheduler, disabling updates still switches off automatic requests. Uninstall continues and reports any task it could not verify or remove. Saving the disabled setting again retries cleanup while BWinfo is installed. A task with conflicting ownership is left alone.

To repair an installation, run the same or a newer version of Setup. If Setup or the uninstaller cannot identify the installed application, it asks before renaming the file to a unique `bwinfo.exe.<id>.preserved` in the same folder. Declining leaves the original in place. Automatic updates never move an unrecognized file aside.

## What the updater trusts

The updater requests the [latest stable release](https://api.github.com/repos/hasnaina955/BWinfo/releases/latest) over HTTPS. It uses no login token and sends no sensor readings or recordings. GitHub receives ordinary request data, including your IP address. The updater accepts a stable `vMAJOR.MINOR.PATCH` tag and fixed release asset names. It checks both downloads against the GitHub API's SHA-256 digests, requires the published checksum for `bwinfo.exe` to agree, and checks the executable's size, Windows x64 format, product and version before replacement.

GitHub and this repository's release permissions are the trust boundary. The checks detect corrupt or inconsistent downloads. They cannot protect against someone with control of the official release publishing malicious files and matching checksums. The updater never runs the downloaded app. It stages the file in the installation directory, replaces the closed app with a backup, and restores the backup if verification or version registration fails.

## Build and check the installer

From the repository root on Windows, use the release-built x64 application with matching file version metadata.

```powershell
$version = (Get-Item .\dist\bwinfo.exe).VersionInfo.ProductVersion
.\tools\build-installer.ps1 -Exe .\dist\bwinfo.exe -Version $version -Destination .\dist
.\tools\test-installer.ps1 -Exe .\dist\bwinfo.exe -Setup .\dist\BWinfo-Setup.exe
```

The offline test creates a temporary installation and supplies simulated release data. It checks the embedded files, a version upgrade, integrity failures, rollback, downgrade protection, a locked app and preservation of user files during removal. It leaves Windows registration, shortcuts and scheduling untouched. Test those integrations in a disposable standard-user Windows session before publishing.
