---
layout: page
title: Privacy Policy
seo_title: "SnapTray privacy policy"
permalink: /privacy/
description: "The desktop app does not collect usage statistics. On snaptray.cc, Google Analytics 4 measures visits and link clicks only if you allow it. You can change your choice in Analytics settings at the bottom of the page."
lang: en
route_key: privacy
---

<p><strong>Last Updated:</strong> December 2026</p>

## Overview

SnapTray saves captures locally. The desktop app uses the network for updates and, if you enable Device Sync, for transfers between devices.

This policy covers the SnapTray desktop app. The snaptray.cc website has its own section: [Website (snaptray.cc)](#website).

## Data Collection

- No telemetry or usage analytics
- No crash reports sent to external servers
- The desktop app does not track your activity.

## Data Storage

| Data Type | Storage Location | Purpose |
|-----------|------------------|---------|
| Screenshots | User-specified folder (default: Pictures) | Your captured images |
| Recordings | User-specified folder (default: Downloads) | Your exported screen recordings |
| Settings | OS settings storage* | Your preferences |

*Settings storage locations:
- **macOS:** `~/Library/Preferences/cc.snaptray.plist`
- **Windows:** `HKEY_CURRENT_USER\Software\SnapTray`
- **Linux beta:** Qt/Linux user configuration storage under the user's config directory, commonly `~/.config/<organization>/<application>.conf`
- On macOS, obsolete pre-`cc.snaptray` preference files are removed during cleanup and are not imported. Windows legacy settings are migrated before cleanup.

## Permissions

SnapTray requires certain system permissions to function. Here is why:

### macOS

| Permission | Why It Is Needed |
|------------|------------------|
| Screen Recording | Core functionality for screenshots and recordings |
| Accessibility | Window detection for smart capture features |

### Windows

| Permission | Why It Is Needed |
|------------|------------------|
| Full Trust | Required for screen capture (DXGI), audio capture (WASAPI), and OCR functionality |

**Optional permissions:**
- Microphone access is requested only if you choose to record audio.

## Network Communication

### [Device Sync](/docs/device-sync/)

Device Sync is off by default. When enabled, SnapTray looks for peers on your local network using multicast, known addresses and subnet discovery. Devices can see names and network addresses. A six-digit code pairs your devices. SnapTray stores pairing keys locally.

You choose which images to send. Transfers are encrypted end to end. Paired devices save incoming images automatically in the Library. During a timed nearby session, you see a preview and can accept or decline each image. Accepted images go to your chosen folder. Turning sync off stops listening and leaves saved copies on recipients’ devices.

The Windows EXE installer adds or replaces the **SnapTray Device Sync** inbound firewall rule for private networks, including during silent installs and upgrades. The rule remains when sync is off. Uninstalling removes it.

### Update Check {#updates}

Automatic update checks are on by default and can be disabled in Settings. Direct downloads for Windows and macOS check snaptray.cc. Linux AppImage checks api.github.com. Downloads may contact GitHub. Hosts can see the IP address and request headers such as app version. Checks do not include captures. Store installations use the store’s updater.

### What SnapTray does not do

- Does not include any tracking SDKs or analytics
- Does not use cookies or similar technologies
- Does not send telemetry or crash reports

## Website (snaptray.cc) {#website}

This section applies to the website only.

The website asks before using analytics. Only if you choose **Allow** in the website's analytics prompt does it load Google Analytics 4 (provided by Google) to count visits and download interest. If you choose **Decline**, ignore the prompt, or your browser sends Global Privacy Control or Do Not Track, Google Analytics is not loaded.

After you allow it, the website sends:

- Page views include the page address and language. Only recognized campaign parameters are kept in the address.
- For referrals from other sites, only the origin is sent. For links within snaptray.cc, the referring page path is also included.
- Campaign tags from the link you arrived through (`utm_source`, `utm_medium`, `utm_campaign`, `utm_content`), only when they match the website's predefined list; other values are recorded as "other"
- Clicks on download, Microsoft Store and GitHub links: platform, release version, and where the link is on the page

Google also receives your IP address and browser details as part of providing the service; Google Analytics 4 does not log or store IP addresses. Google signals and ad personalization are turned off. The website does not send form input, full query strings, email addresses, or anything from the SnapTray app.

Cookies and browser storage:

| Name | Type | Set when | Purpose | Duration |
|------|------|----------|---------|----------|
| `_ga`, `_ga_<ID>` | Cookie (Google Analytics) | After you allow analytics | Tell repeat visits and sessions apart | Up to 2 years, or until you decline |
| `snaptray.analyticsConsent` | Local storage | When you choose Allow or Decline | Remember your choice | 12 months |
| `snaptray.attribution` | Session storage | After you allow analytics | Keep the campaign you arrived from while you browse | Until the tab closes, or after 30 minutes without a page view |

GA4 retains user and event data for 2 months. New activity does not restart the user data retention period. Aggregated reports may be available for longer.

To change your choice, use **Analytics settings** at the bottom of any page. Declining after allowing stops analytics and deletes this website's Google Analytics cookies in that browser.

Analytics counts are approximate: ad blockers, declined prompts and network problems mean some visits are never counted.

## Open Source

SnapTray is open source software released under the MIT License. You can review the complete source code to verify our privacy practices:

- [GitHub Repository](https://github.com/victorfu/snap-tray)

## Children's Privacy

SnapTray does not collect any personal information from anyone, including children under 13 years of age.

## Changes to This Policy

If we make changes to this privacy policy, we will update the "Last Updated" date at the top of this page. You can check this page periodically, review release notes, or enable update notifications in Settings to stay informed.

## Contact

If you have questions about this privacy policy or SnapTray's privacy practices, open an issue on our [GitHub repository](https://github.com/victorfu/snap-tray/issues).

---

## Summary

| Question | Answer |
|----------|--------|
| [Device Sync](/docs/device-sync/) | Off by default. Paired devices accept images automatically. |
| Does SnapTray track my usage? | No |
| Does SnapTray include analytics? | No |
| [Update Check](#updates) | On by default. Turn off in Settings. |
| Where are my files stored? | Locally and on devices you send images to |
| Can I verify these claims? | Yes, the source code is open |
| Does the snaptray.cc website use analytics? | Only Google Analytics 4, and only after you allow it in the website prompt. See [Website](#website) |
