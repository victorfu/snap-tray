<p align="center">
  <img src="resources/icons/snaptray.png" alt="SnapTray logo" width="144" />
</p>

<h1 align="center">SnapTray</h1>

<p align="center">
  <a href="README.md">English</a> | <a href="README.zh-TW.md">繁體中文</a> | <a href="README.ja.md">日本語</a> | <a href="README.ko.md">한국어</a> | <strong>ไทย</strong>
</p>

---

<p align="center">
  จับภาพ มาร์กอัป และปักหมุด ได้โดยไม่ต้องออกจากเดสก์ท็อป การบันทึกหน้าจอใช้ได้บน macOS, Windows และ Ubuntu 22.04 X11
</p>

<p align="center">
  macOS 14+ · Windows 10+ · Ubuntu 22.04 X11 beta
</p>

<p align="center">
  <a href="https://github.com/victorfu/snap-tray/releases">ดาวน์โหลด</a> ·
  <a href="docs/th/docs/index.md">เอกสาร</a> ·
  <a href="docs/th/docs/tutorials/index.md">บทช่วยสอน</a>
</p>

SnapTray คือแอปสกรีนช็อตและมาร์กอัปที่สร้างด้วย Qt 6 รองรับ macOS, Windows และ Ubuntu 22.04 X11 beta ออกแบบมาเพื่อเวิร์กโฟลว์บนเดสก์ท็อปที่รวดเร็ว: จับภาพเฉพาะส่วน อธิบายได้ทันที และเก็บภาพอ้างอิงไว้บนหน้าจอ บันทึกหน้าจอได้บน macOS, Windows และ Ubuntu 22.04 X11 OCR ใช้ได้เฉพาะบน macOS และ Windows

## ทำไมต้อง SnapTray

- จับภาพได้รวดเร็วด้วยการเลือกแบบแว่นขยาย การตรวจจับหน้าต่าง การจับภาพหลายส่วน การรวมเคอร์เซอร์ และการดูดสี
- มาร์กอัปได้ทันทีด้วยลูกศร มาร์กเกอร์ รูปทรง ข้อความ โมเสก แบดจ์ขั้นตอน อีโมจิ QR Code Scan และเบลออัตโนมัติ ส่วน OCR ใช้ได้เฉพาะ macOS/Windows
- ปักหมุดสกรีนช็อตไว้เหนือหน้าต่างอื่น เพื่อให้ภาพอ้างอิงมองเห็นได้ตลอดขณะทำงาน
- บน macOS, Windows และ Ubuntu 22.04 X11 บันทึกหน้าจอทั้งจอจากเมนูถาดระบบหรือปุ่มลัดการบันทึก โดยเริ่มได้ทันทีเมื่อมีจอเดียว และเลือกหน้าจอเมื่อมีหลายจอ
- เรียกใช้ขั้นตอนที่ทำซ้ำได้จากปุ่มลัดส่วนกลาง เมนูถาดระบบ หรือ CLI
- AppImage สำหรับ Ubuntu 22.04 X11 รองรับการบันทึกหน้าจอ ส่วน OCR ใช้ได้บน macOS และ Windows และ Linux รุ่นนี้ไม่รองรับเซสชัน Wayland

## ออกแบบมาเพื่องานจริง

### จับภาพและมาร์กอัปในขั้นตอนเดียว

กด `F2` ลากเลือกพื้นที่ แล้วคัดลอก บันทึก ปักหมุด หรือเบลอได้จากแถบเครื่องมือเดียวกัน บน macOS/Windows ยังใช้ OCR ได้จากที่นั่นด้วย

> **หมายเหตุ:** การแชร์รูปภาพ (อัปโหลดเพื่อสร้าง URL สำหรับแชร์) ถูกปิดใช้งานอยู่ในขณะนี้ ปุ่มแชร์ถูกซ่อนจากแถบเครื่องมือของการจับภาพและหน้าต่างปักหมุด จึงไม่สามารถเรียกใช้จากส่วนติดต่อผู้ใช้ได้ โค้ดของฟีเจอร์แชร์ยังคงถูกเก็บไว้โดยตั้งใจ เพื่อให้เปิดใช้งานใหม่ในบิลด์ถัดไปได้โดยไม่ต้องเขียนใหม่

### วาดบนเดสก์ท็อปได้โดยตรง

ใช้ `Ctrl+F2 / Cmd+F2` เพื่อเปิดสกรีนแคนวาสสำหรับการสาธิต การอธิบายขั้นตอน การนำเสนอ และการอธิบายแบบสด

### เก็บภาพอ้างอิงไว้ในที่ที่ต้องการ

ภาพที่ปักหมุดจะอยู่เหนือแอปอื่นเสมอ และรองรับการซูม ความโปร่งใส การหมุน การพลิก การรวม/จัดวาง และการมาร์กอัปในตัว

### บันทึกเฉพาะสิ่งที่สำคัญ

บน macOS/Windows เริ่มจากเมนูถาดระบบหรือปุ่มลัดการบันทึก เลือกหน้าจอเมื่อจำเป็น จากนั้นใช้แถบควบคุมแบบลอยเพื่อดูระยะเวลาและหยุดการบันทึก บน X11 ให้หยุดชั่วคราวหรือหยุดบันทึกจากเมนูถาดระบบ

## Linux: AppImageLauncher รุ่นเก่า

AppImageLauncher รุ่นเก่า (รวมถึงรุ่นปี 2022 จาก Ubuntu PPA) อาจทำให้ AppImage ของ SnapTray เปิดไม่ได้ โดยแสดงข้อผิดพลาด เช่น `fuse: memory allocation failed`, `Can't open squashfs image: Bad address` หรือ `execv error: No such file or directory` ข้อความเหล่านี้อาจเกิดจาก[ปัญหาความเข้ากันได้ของ AppImageLauncher](https://github.com/AppImage/type2-runtime/issues/121) ไม่จำเป็นต้องหมายถึงหน่วยความจำไม่เพียงพอ

หากติดตั้ง AppImageLauncher ไว้ ให้อัปเดตด้วยไฟล์ `.deb` ที่ตรงกับระบบจาก[หน้าเผยแพร่ทางการ](https://github.com/TheAssassin/AppImageLauncher/releases) สำหรับ Ubuntu x86_64 ให้เลือก `amd64.deb` เนื่องจาก PPA เดิมอาจยังมีเฉพาะรุ่นที่มีปัญหา โปรดทำตาม[คำแนะนำการติดตั้งบน Ubuntu อย่างเป็นทางการ](https://github.com/TheAssassin/AppImageLauncher/wiki/Install-on-Ubuntu-or-Debian)

หากหลังอัปเดตแล้วการเปิดแอปดูเหมือนค้าง ให้กด `Ctrl+C` ในเทอร์มินัลนั้น แล้วลองโหลดบริการของผู้ใช้ใหม่โดยไม่ต้องรีบูต:

```bash
systemctl --user daemon-reload
systemctl --user restart appimagelauncherd.service
# แทนที่ <version> และพาธให้ตรงกับ AppImage ที่ดาวน์โหลดมา
timeout 15s ./SnapTray-<version>-x86_64.AppImage --version
```

ข้อความ `Created symlink ... appimagelauncherd.service` เป็นข้อความปกติจากการตั้งค่าบริการ เมื่อตรวจสอบเวอร์ชันสำเร็จแล้ว สามารถเปิด SnapTray ได้ตามปกติ หรือเรียกใช้ในเบื้องหลังเพื่อให้ใช้เทอร์มินัลต่อได้:

```bash
nohup ./SnapTray-<version>-x86_64.AppImage > /tmp/snaptray.log 2>&1 &
```

SnapTray ทำงานอยู่ในถาดระบบและจะไม่เปิดหน้าต่างหลักโดยอัตโนมัติ ให้มองหาไอคอนในถาดระบบ หากรีสตาร์ตบริการแล้วยังแก้ปัญหาไม่ได้ โปรดดู[วิธีแตกไฟล์แล้วเรียกใช้](docs/developer/release-packaging.md#linux) (ภาษาอังกฤษ)

## เรียนรู้เพิ่มเติม

- รุ่นที่เผยแพร่: [GitHub Releases](https://github.com/victorfu/snap-tray/releases)
- เอกสารผู้ใช้: [หน้าแรกเอกสาร](docs/th/docs/index.md)
- บทช่วยสอน: [ศูนย์รวมบทช่วยสอน](docs/th/docs/tutorials/index.md)
- CLI: [ข้อมูลอ้างอิง CLI](docs/th/docs/cli.md)
- การแก้ไขปัญหา: [การแก้ไขปัญหา](docs/th/docs/troubleshooting.md)

## สำหรับนักพัฒนา

หากต้องการบิลด์ SnapTray จากซอร์สโค้ดหรือร่วมพัฒนาโค้ดเบส เริ่มที่ [เอกสารสำหรับนักพัฒนา](docs/developer/index.md) (ภาษาอังกฤษ)

จุดเริ่มต้นอย่างรวดเร็ว:

```bash
# macOS/Linux beta
./scripts/build.sh
./scripts/run-tests.sh
```

```batch
REM Windows
scripts\build.bat
scripts\run-tests.bat
```

ข้อมูลอ้างอิงสำหรับนักพัฒนาเพิ่มเติม (ภาษาอังกฤษ):

- [บิลด์จากซอร์สโค้ด](docs/developer/build-from-source.md)
- [การเผยแพร่และแพ็กเกจ](docs/developer/release-packaging.md)
- [ภาพรวมสถาปัตยกรรม](docs/developer/architecture.md)

## สัญญาอนุญาต

MIT License
