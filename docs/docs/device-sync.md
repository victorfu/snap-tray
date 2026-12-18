---
last_modified_at: 2026-12-18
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

1. On the computer you are adding, choose **Join My Devices…**. It shows a code for two minutes.
2. On a computer that is already set up (or any other one for the first pair), choose **Add Device…** and type the code.
3. Both computers list each other under **My Devices**.

To add a third computer, choose **Join My Devices…** on the new computer, then **Add Device…** on any computer that is already paired and type the code. Every paired computer learns about the new one.

Each device shows a short four-character code next to its name, such as `Work Laptop · 3F9A`. Use it to tell devices with the same name apart.

To remove a device, choose **Remove** next to it. On the device itself, **Leave** takes it out of the group.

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

Under **Settings → Device Sync → Advanced**, type the other device's IPv4 address and choose **Connect**. Both devices must be on the same network, and Device Sync must be on for both.

## Security

- Pictures are end-to-end encrypted (Noise protocol with X25519, ChaCha20-Poly1305 and BLAKE2b).
- Pairing uses the six-digit code with a password-authenticated key exchange, so the code is never sent over the network. Five wrong codes end the attempt.
- Nothing leaves your local network. SnapTray uses no server or cloud service.
- On Windows the device keys are protected with your Windows account (DPAPI).
- On macOS the device keys are encrypted with a key kept in your login Keychain. The first time, macOS may ask whether SnapTray can use it.
- On Linux the device keys are encrypted with a key kept in your keyring (GNOME Keyring or KWallet). If no keyring is running, they are stored unencrypted in a folder that only your user account can open, the same way SSH keys are.
- If the keychain or keyring cannot be reached the first time the keys are saved (on macOS too, for example when access is refused), they are stored the same unencrypted way. SnapTray encrypts them the next time Device Sync starts with the keychain available.
- If the keychain or keyring is locked once the keys are encrypted, Device Sync waits instead of starting over: unlock it, then choose **Try Again** in Settings.
