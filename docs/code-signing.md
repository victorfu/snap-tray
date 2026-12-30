---
layout: page
title: Code signing policy
permalink: /code-signing/
lang: en
route_key: code_signing
---

Victor Fu maintains SnapTray, reviews contributions and manages releases. The release workflow builds packages from tagged source. The project signs its own builds when signing is enabled. Third-party components have their own publishers.

## Check a Windows download

The Windows installer for v1.0.76 is unsigned. For other versions, check the file before running it. A valid signature identifies the publisher. Compare the signer with the release notes. If the signature is invalid or the publisher is unexpected, stop and report it.

```powershell
Get-AuthenticodeSignature .\SnapTray-1.0.76-Setup.exe |
    Format-List Status, SignerCertificate, TimeStamperCertificate
```

The Windows EXE installer adds or replaces the **SnapTray Device Sync** inbound firewall rule for private networks, including during silent installs and upgrades. The rule remains when sync is off. Uninstalling removes it.

## Update signatures

WinSparkle verifies Windows updates separately. Its signature does not identify the installer’s publisher in Windows. macOS direct downloads use Developer ID signing and notarization. Linux AppImage updates use OpenPGP signatures.

[Releases](https://github.com/victorfu/snap-tray/releases) · [Privacy Policy](/privacy/) · [Report an issue](https://github.com/victorfu/snap-tray/issues)
