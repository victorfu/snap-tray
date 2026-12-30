---
layout: page
title: นโยบายการลงนามโค้ด
permalink: /th/code-signing/
lang: th
route_key: code_signing
---

Victor Fu ดูแล SnapTray ตรวจสอบการเปลี่ยนแปลงและจัดการรุ่นเผยแพร่ ระบบสร้างแพ็กเกจจากซอร์สโค้ดที่ติดแท็ก เมื่อตั้งค่าให้ลงนาม โครงการจะลงนามในงานที่สร้างเอง ส่วนประกอบภายนอกมีผู้เผยแพร่ของตนเอง

## ตรวจสอบตัวติดตั้ง Windows

ตัวติดตั้ง Windows รุ่น v1.0.76 ไม่มีลายเซ็น สำหรับรุ่นอื่นให้ใช้คำสั่งด้านล่างก่อนเปิดไฟล์ ตรวจสอบว่าลายเซ็นถูกต้องและผู้เผยแพร่ตรงกับบันทึกประจำรุ่น หากลายเซ็นไม่ถูกต้องหรือผู้เผยแพร่ไม่ตรงกัน ให้หยุดติดตั้งและแจ้งปัญหา

```powershell
Get-AuthenticodeSignature .\SnapTray-1.0.76-Setup.exe |
    Format-List Status, SignerCertificate, TimeStamperCertificate
```

ตัวติดตั้ง EXE ของ Windows เพิ่มหรือแทนที่กฎไฟร์วอลล์ขาเข้า **SnapTray Device Sync** สำหรับเครือข่ายส่วนตัวเท่านั้น รวมถึงการติดตั้งแบบเงียบและการอัปเกรด กฎยังอยู่เมื่อปิดการซิงค์และจะถูกลบเมื่อถอนการติดตั้ง

## การตรวจสอบอัปเดต

WinSparkle ตรวจสอบการอัปเดต Windows แยกต่างหาก ลายเซ็นนี้ไม่ยืนยันผู้เผยแพร่ตัวติดตั้ง รุ่นดาวน์โหลดโดยตรงของ macOS ใช้ Developer ID และการรับรองจาก Apple ส่วนการอัปเดต Linux AppImage ใช้ลายเซ็น OpenPGP

[รุ่นเผยแพร่](https://github.com/victorfu/snap-tray/releases) · [นโยบายความเป็นส่วนตัว](/th/privacy/) · [แจ้งปัญหา](https://github.com/victorfu/snap-tray/issues)
