<!-- Fabulor -->

<!-- markdownlint-disable-next-line MD033 -->
<p align="center">
  <!-- markdownlint-disable-next-line MD033 -->
  <img src="data/icons/Fabulor.svg" alt="Fabulor" width="230" />
</p>

<!-- markdownlint-disable-next-line MD033 -->
<div align="center">


[![Windows Build](https://github.com/Fabulor/fabulor/actions/workflows/windows-build.yml/badge.svg)](https://github.com/Fabulor/fabulor/actions/workflows/windows-build.yml)
[![Tests][tests-badge]][tests-link]
[![Lint][lint-badge]][lint-link]
[![Latest Release][latest-release-badge]][latest-release-link]
[![Licence: GPLv3][licence-badge]][licence-link]
[![.NET 8.0][dot-net-badge]][dot-net-link]
[![IRCv3 Client][ircv3-badge]][ircv3-link]
[![OpenAI Python SDK: optional][openai-badge]][openai-link]

[![Download Latest Release][download-badge]][latest-release-link]
</div>

[Features](./docs/user/features.md) •
[User Manual](./docs/user/README.md) •
[Technical Documentation](./docs/README.md) •
[Change Log](./ChangeLog.md) •
[Plugin Authoring Guides](./docs/plugin-authoring-guides.md) •
[Security Policy](./SECURITY.md) •
[Privacy Policy](./PRIVACY.md)

*Fabulor — from Latin fabulor, “to chat, talk, converse.”*


A GTK4 IRC client for Windows 11+, inspired by [XChat](https://xchat.org/) | [HexChat](https://hexchat.github.io/) | [ZoiteChat](https://zoitechat.org/): fast, simple, and highly scriptable with [C#](https://github.com/dotnet/csharplang/), [Python](https://www.python.org/), and [Tcl](https://www.tcl-lang.org/).

## Support

[ChatLounge](https://www.chatlounge.net/) IRC Network #Fabulor (ircs://irc.chatlounge.net:6697/Fabulor)

## Note

Fabulor targets Windows 11 x64. Windows 10 use remains best-effort and unsupported.

See the [latest release][latest-release-link] for the stable Windows installer.
The [change log](ChangeLog.md) records release changes, including the 1.0.8
Activity List and unread counts. The [roadmap](To-Do.md#108-release)
records 1.0.8 test results and installer validation.

Microsoft has accepted Fabulor's [1.0.7](https://github.com/microsoft/winget-pkgs/pull/481583)
and [1.0.9](https://github.com/microsoft/winget-pkgs/pull/488260) WinGet manifests.
[Check which versions WinGet offers](docs/user/getting-started.md#install-fabulor)
before installing.

---
X-Chat ("xchat") Copyright (c) 1998-2010 by Peter Zelezny.\
HexChat ("hexchat") Copyright (c) 2009-2014 by Berke Viktor.\
HexChat ("hexchat") Copyright (c) 2015-2025 by Patrick Griffis.\
ZoiteChat ("zoitechat") Copyright (c) 2026 by deepend.\
Fabulor ("fabulor") Copyright (c) 2026 by Barry Suridge.

---
Fabulor is licensed under the GNU General Public License version 3.0 only. The current licence text is in [Licence.md](Licence.md); [COPYING](COPYING) is retained for legacy reference.

## Code Signing Policy

[Fabulor's Code signing policy](CODE_SIGNING_POLICY.md) defines the signing
scope, accountable team roles, review requirements, and manual release
approval boundary.

No signing service or certificate is active, and Fabulor is no longer pursuing
SignPath Foundation. The WiX installer remains unsigned and can trigger a Windows SmartScreen
warning. WinGet distribution does not sign the installer.

## Acknowledgements

Fabulor is led and maintained by Barry Suridge. Its project lineage includes XChat, HexChat, and ZoiteChat.

Security review and hardening were assisted by OpenAI Codex through threat analysis, targeted code review, remediation, test design, and security-tool orchestration. Automated scanning includes GitHub CodeQL and Gitleaks. This acknowledgement does not represent independent security certification.

<!-- Badge reference definitions -->
[latest-release-badge]: https://img.shields.io/github/v/release/Fabulor/fabulor?sort=semver
[latest-release-link]: https://github.com/Fabulor/fabulor/releases/latest

[tests-badge]: https://github.com/Fabulor/fabulor/actions/workflows/tests.yml/badge.svg
[tests-link]: https://github.com/Fabulor/fabulor/actions/workflows/tests.yml

[lint-badge]: https://github.com/Fabulor/fabulor/actions/workflows/lint.yml/badge.svg
[lint-link]: https://github.com/Fabulor/fabulor/actions/workflows/lint.yml

[licence-badge]: https://img.shields.io/badge/License-GPLv3-blue.svg
[licence-link]: https://www.gnu.org/licenses/gpl-3.0.en.html

[dot-net-badge]: https://img.shields.io/badge/-.NET%208.0-blueviolet?logo=dotnet
[dot-net-link]: https://learn.microsoft.com/en-us/dotnet/core/whats-new/dotnet-8/overview

[ircv3-badge]: https://img.shields.io/badge/IRCv3-client-orange?style=flat-square
[ircv3-link]: https://ircv3.net/

[openai-badge]: https://img.shields.io/badge/OpenAI%20Python%20SDK-optional-74aa9c?logo=openai&logoColor=white
[openai-link]: https://github.com/openai/openai-python

[download-badge]: https://img.shields.io/badge/Download-Latest%20Release-brightgreen?style=for-the-badge
