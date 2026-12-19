---
last_modified_at: 2026-12-19
layout: docs
title: Device Sync
seo_title: "SnapTray Device Sync: Send Screenshots Between Computers on Your Network"
description: Take a screenshot on one computer and paste it on another, or send it to someone nearby, over your local network.
permalink: /docs/device-sync/
lang: en
route_key: docs_device_sync
doc_group: workflow
doc_order: 5
---

Device Sync sends screenshots over your local network. It has two parts:

- **My Devices**: your own computers. Pictures arrive without asking.
- **Receive from Others**: someone nearby sends you a picture, like AirDrop. You accept each one.

Device Sync is **off by default**. While it is off, SnapTray opens no network ports.

## Turn it on

Open **Settings → Device Sync** and turn on **Turn on Device Sync**. Do this on every computer that should take part.

The first time, your system may ask for permission:

- **Windows**: allow SnapTray on **private** networks. The installer adds this rule for you.
- **macOS**: allow SnapTray to find devices on your local network (System Settings → Privacy & Security → Local Network).

## Pair your own devices

You pair two computers once, with a six-digit code.

1. On the computer you are adding, choose **Pair device**. It shows a code for two minutes.
2. On a computer that is already set up (or any other one for the first pair), choose **Pair device → Enter code** and type the code.
3. Both computers list each other under **My Devices**.

To add a third computer, choose **Pair device** on the new computer, then **Pair device** on any computer that is already paired and type the code. Every paired computer learns about the new one.

Each device shows a short four-character code next to its name, such as `Work Laptop · 3F9A`. Use it to tell devices with the same name apart.

To remove a device, choose **⋯ → Remove** next to it. To leave the group, expand **Advanced**, then choose **⋯ → Leave** on this device.

## Send a screenshot

- **Region Capture**: select a region, then choose the **Send to Device** button in the toolbar and pick a device.
- **Pin Window**: use the **Send to Device** toolbar button, or right-click the pin and choose **Send to**.
- **Hotkey**: **Send to My Devices** sends the picture on your clipboard to all of your online devices. It has no default key; set one in **Settings → Hotkeys**.
- **Tray menu**: **Device Sync → Send Clipboard to My Devices**.

## Receive from your own devices

A picture from your own device is added to the **Library**, and a card shows it with **Copy** and **Pin**.

Turn on **Put pictures from my devices on the clipboard** to copy each one automatically. It is off by default.

**Copy from My Devices** (hotkey or tray menu) puts the last picture from your devices on the clipboard again.

## Receive from others

To let someone nearby send you a picture:

1. Open the tray menu and choose **Device Sync → Receive from Others**, then 10, 20 or 30 minutes. You can also do this in Settings.
2. The sender picks you under **Nearby** in their send menu.
3. You see who is sending, with a preview. Choose **Accept** or **Decline**.

Accepted pictures are saved to **Settings → Device Sync → Save received pictures to**. They are never copied to your clipboard automatically; use **Copy** on the card.

Receive mode turns off by itself when the time runs out.

## When devices cannot find each other

SnapTray finds devices with multicast, then tries addresses it saw before, then scans your subnet. Some networks (guest Wi-Fi, some office networks) block this.

If discovery is limited, choose **Network settings**. SnapTray checks again when you return. To pair directly, choose **Pair using IP address** before entering the six digits. Enter the other computer’s IPv4 address and choose **Pair**.

Under **Settings → Device Sync → Advanced**, type the other device's IPv4 address and choose **Connect**. Both devices must be on the same network, and Device Sync must be on for both.

## Security

- Pictures are end-to-end encrypted (Noise protocol with X25519, ChaCha20-Poly1305 and BLAKE2b).
- Pairing uses the six-digit code with a password-authenticated key exchange, so the code is never sent over the network. Five wrong codes end the attempt.
- Nothing leaves your local network. SnapTray uses no server or cloud service.
- On Windows the device keys are protected with your Windows account (DPAPI).
- On macOS, SnapTray stores device keys without additional encryption in a folder restricted to your account. Other programs running as you may be able to read them. New pairings and normal startup do not access Keychain.
- If an older version encrypted your pairing, sync pauses. Choose **Settings → Device Sync → Import pairing…** to let SnapTray read the old Keychain item once. Cancelling leaves the pairing intact and sync paused. Import does not delete the old Keychain item.
- On Linux, SnapTray uses the system keyring (GNOME Keyring or KWallet). If unavailable at first use, keys are saved unencrypted with owner-only permissions and encrypted when the keyring becomes available on a later start. If an existing encrypted pairing is locked, unlock the keyring and choose **Try Again**.
