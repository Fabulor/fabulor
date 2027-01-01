# Getting Started

This page covers a normal first installation and connection on Windows 11 x64.
The installer contains Fabulor and its required GTK4 runtime; a separate GTK or
language-runtime installation is not required for ordinary use.

## Before Installation

You need:

- a 64-bit Windows 11 computer;
- WinGet or the Fabulor installer from GitHub Releases;
- permission to approve the Windows administrator prompt; and
- the address and account details for an IRC network or bouncer.

Close Fabulor before installing an upgrade, changing installed features, or
uninstalling it.

## Windows SmartScreen And Unsigned Installers

Current Fabulor installers, including `1.1.2`, are not
Authenticode-signed. WinGet distribution does not sign these files. Windows
SmartScreen can therefore show **Windows protected your PC** or an
**Unknown publisher** warning even when the installer is an authentic Fabulor
release.

A matching SHA-256 confirms that the downloaded file matches the expected
installer. It does not verify the publisher's identity, prove the file is safe,
or replace a code-signing certificate.

Proceed only when all of the following are true:

1. The installer came from the official `Fabulor/fabulor` GitHub Releases page,
   either directly or through the public WinGet source.
2. The filename and version match the release notes.
3. The installer's SHA-256 hash matches the hash published with that release.

For WinGet, check the installer URL and SHA-256 for the version you intend
to install. Replace `1.0.9` with your chosen version:

```powershell
winget show --id Fabulor.Fabulor --exact --source winget --version 1.0.9
```

For a manual download, open PowerShell in the folder containing the installer
and calculate its hash:

```powershell
Get-FileHash -Algorithm SHA256 .\FabulorSetup-v1.1.2.exe
```

Compare the complete `Hash` value, not just its beginning or end. If the
source, filename, version, and hash all match, select **More info**, confirm
that the displayed application is the expected Fabulor installer, and then
select **Run anyway**.

Do not disable Microsoft Defender or SmartScreen. Do not continue when the
hash differs, Windows reports malware or quarantine rather than an
unrecognized publisher, or the installer came from a mirror, chat attachment,
or other unverified location. A future signed release will be identified
explicitly on its release page.

## Install Fabulor

### Install With WinGet

Fabulor is available in the public WinGet catalogue as `Fabulor.Fabulor`.
To see which versions WinGet offers, run this in PowerShell:

```powershell
winget show --id Fabulor.Fabulor --exact --source winget --versions
```

New releases can take time to appear in WinGet. If the version you want is
missing, [install it from GitHub](#install-from-github).

To install the latest version in the WinGet catalogue, run:

```powershell
winget install --id Fabulor.Fabulor --exact --source winget
```

Approve the Windows administrator prompt. For a choice of features or Portable
mode, add `--interactive` to the install command to open Setup.

### Install From GitHub

Download the versioned setup program from the
[official releases](https://github.com/Fabulor/fabulor/releases) and
[verify its hash](#windows-smartscreen-and-unsigned-installers).

1. Start the versioned setup program you downloaded, such as `FabulorSetup-v1.1.2.exe`.
2. Approve the Windows administrator prompt.
3. Keep the default install folder unless you have a specific reason to change
   it.
4. Leave the Start Menu, Desktop shortcut, and IRC/theme integration options
   selected unless you do not want one of those Windows integrations.
5. Open **Advanced options** only when you need Portable mode, optional plugin
   runtimes, translations, or individual built-in plugins.
6. Select **Install** and wait for setup to report completion.
7. Select **Launch Fabulor** to start the installed client, or **Close** to
   leave setup without launching it.

From version 1.1.0, **Advanced options** offers **OpenAI SDK for Python
add-ons** under the Python runtime. Select it if an add-on requires the SDK.
The option is off by default. Enter any API credentials in the add-on's own
configuration.

Installed mode normally places the application under:

```text
C:\Program Files\Fabulor
```

Your personal settings, networks, history, logs, sounds, themes, and add-ons
are kept separately under:

```text
%APPDATA%\Fabulor
```

An upgrade replaces application files while retaining that profile. **Modify**
changes installed features, **Repair** restores the selected installation, and
**Uninstall** removes the installed application. Keep a separate backup of the
profile before making major changes or moving to another computer.

Modify cannot change an existing installation between Installed and Portable
mode or move it to another folder. Setup locks those choices during
maintenance. To change mode or location, uninstall Fabulor and run Setup again;
profile data is not migrated automatically.

When Fabulor is already installed, setup opens in a maintenance layout. It
shows the detected installation and selected features instead of presenting a
second first-install workflow. Installed-mode integration can create:

- **Fabulor** and **Fabulor Safe Mode** Start Menu shortcuts;
- an optional **Fabulor** Desktop shortcut; and
- the selected IRC protocol and theme-file associations.

Portable mode disables all three installed-mode integration choices.

## Setup Progress And Logs

The progress bar and current status remain visible during setup. Detailed
operation messages are collapsed under **Show details** during normal work and
open automatically if setup reports an error. The error view can copy the
displayed diagnostic details or open the log folder.

Setup writes a timestamped log for every run beneath:

```text
%LOCALAPPDATA%\Fabulor\Installer\Logs
```

The filenames begin with `FabulorSetup-`. Setup retains the ten most recent
ordinary logs and keeps failed-session logs for up to 90 days. These logs are
machine-specific diagnostics and do not roam with the Fabulor user profile.

The client accepts validated `irc://` and `ircs://` addresses through its
`--url` startup option. Installed mode publishes Fabulor in Windows Default
Apps for both link types without replacing an existing user choice. If Windows
asks which application to use, assign the required link types under **Windows
Settings > Apps > Default apps > Fabulor**.

## Portable Mode

Portable mode creates a `portable-mode` marker and keeps configuration in the
`Config` folder beside `fabulor.exe`. It also omits installed-mode Start Menu
and Desktop shortcuts, protocol registration, and theme registration.

Choose portable mode only when you specifically need a self-contained folder.
The installer defaults Portable mode to `%USERPROFILE%\Fabulor Portable` and
rejects protected locations beneath `Program Files` or the Windows directory.
Setup displays a warning and does not begin installation when such a location
is selected. Choose another ordinary user-writable folder when a different
location is needed. Do not run the portable client as administrator to work
around folder permissions.

### Add The OpenAI SDK To The Portable Archive

If a Python add-on needs the SDK, download
`Fabulor-OpenAI-SDK-v1.1.2-Portable-x64.zip` from the same release as your
portable Fabulor archive. Extract the portable Fabulor archive first. Close
Fabulor if it is running, then set the SDK ZIP's extraction destination to
the folder containing `fabulor.exe`. The SDK ZIP already contains the
`Runtime` folder structure.

After extraction, `Runtime\Python314\openai-sdk\openai\__init__.py` should
be present beneath the folder containing `fabulor.exe`. Restart Fabulor and
configure any API credentials in the add-on that uses them.

## First Start

On first start, Fabulor opens the **Network List** unless **Skip network list on
startup** is enabled.

Complete the global **User Information** fields:

- **Nick name**: the name other IRC users will normally see;
- **Second choice** and **Third choice**: alternatives used when the preferred
  nickname is unavailable; and
- **User name**: the IRC username sent during connection.

These are defaults. An individual network can override them in its editor.
Avoid placing a password, email address, or other secret in an identity field.

## Make A First Connection

1. Select a network in the **Networks** list.
2. Select **Edit...** if its server, identity, TLS, authentication, or autojoin
   settings need changing.
3. Select **Connect**.
4. Read the connection and authentication messages in the network's server
   tab.
5. When connected, join a channel with **Server > Join a Channel...** or use an
   autojoin entry configured for that network.

The server tab is the authoritative place for connection progress, TLS
messages, authentication results, the message of the day, and connection
errors. Fabulor keeps that output available even when a fast bouncer moves the
view into an autojoined channel.

For detailed network, SASL, ZNC, and SOCKS5 settings, continue with
[Networks And Connections](networks-and-connections.md).

## Start Automatically Next Time

In the selected network's editor, enable **Connect to this network
automatically**. Enable **Skip network list on startup** in the main Network
List only after your automatic connections work reliably.

When several networks connect automatically, each receives its own server tab.
The first automatic connection remains the initial network context while the
others connect in the background.

## Close Fabulor Normally

Use **Fabulor > Quit** or the tray menu's **Quit** command. A normal shutdown
allows preferences and saved input history to be written safely. Closing a
window may minimize Fabulor to the notification area when tray minimization is
enabled.

## If The First Connection Fails

- Reopen **Fabulor > Network List** and confirm the selected server and port.
- Read the last messages in the server tab before retrying.
- Confirm that TLS is enabled when using a TLS-only port.
- Confirm the selected login method matches the credentials issued by the
  network or bouncer.
- Temporarily bypass a configured proxy to separate proxy errors from IRC
  connection errors.
- Do not enable **Accept invalid TLS certificates** merely to silence a
  certificate error.

See [Troubleshooting](troubleshooting.md) for safe mode, installation repair,
runtime loading, display faults, clean-profile diagnosis, and useful bug
reports.
