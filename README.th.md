<p align="center">
  <img src="resources/icons/snaptray.png" alt="SnapTray" width="88" />
</p>

<h1 align="center">SnapTray</h1>

<p align="center">
  <strong>ขีดเขียนบนภาพหน้าจอแล้วปักหมุดไว้เหนือหน้าต่างที่กำลังใช้งาน</strong><br />
  เครื่องมือจับภาพและบันทึกหน้าจอฟรีแบบโอเพนซอร์สสำหรับ macOS, Windows และ Linux
</p>

<p align="center">
  <strong><a href="https://snaptray.cc/#download">ดาวน์โหลด</a></strong> ·
  <a href="docs/th/docs/getting-started.md">เริ่มต้นใช้งาน</a> ·
  <a href="https://github.com/victorfu/snap-tray/releases">GitHub Releases</a> ·
  <a href="https://snaptray.cc/th/code-signing/">นโยบายการลงนามโค้ด</a>
</p>

<p align="center">
  <img src="docs/assets/images/snaptray-demo.gif" width="840" alt="ตัวอย่างการใช้ SnapTray บน macOS จับภาพบัตรขึ้นเครื่อง ใช้ลูกศรชี้ประตูขึ้นเครื่อง คัดลอกหมายเลขเที่ยวบินด้วย OCR แล้วปักหมุดภาพไว้เหนือหน้าต่างโน้ตและวางหมายเลขเที่ยวบิน" />
</p>

<p align="center">
  <a href="README.md">English</a> | <a href="README.zh-TW.md">繁體中文</a> | <a href="README.ja.md">日本語</a> | <a href="README.ko.md">한국어</a> | <strong>ไทย</strong>
</p>

## ลองใช้ใน 30 วินาที

เมื่อเปิด SnapTray ไอคอนจะปรากฏบนแถบเมนูหรือในถาดระบบ กด <kbd>F2</kbd> แล้วลากเลือกพื้นที่บนหน้าจอ

- **[รายงานบั๊ก](docs/th/docs/tutorials/bug-report.md)** — ใช้ลูกศรชี้ปุ่มที่มีปัญหา ใส่หมายเลขขั้นตอน เบลอข้อมูลส่วนตัว แล้วคัดลอกภาพไปวางในรายงานได้ทันที
- **[เทียบหน้าจอกับแบบ](docs/th/docs/pin-window.md)** — ปักหมุดภาพต้นแบบไว้เหนือหน้าต่างแก้ไขโค้ด แล้วปรับความโปร่งใสเพื่อเทียบกับผลงานจริง
- **[คัดลอกข้อความจากภาพ](docs/th/docs/annotation-tools.md)** — ใช้ OCR เพื่อคัดลอกข้อความแสดงข้อผิดพลาดบน macOS และ Windows และสแกนคิวอาร์โค้ดได้ด้วย
- **[สาธิตวิธีใช้งาน](docs/th/docs/recording.md)** — วาดบนหน้าจอโดยตรง หรือเริ่มบันทึกจากเมนูถาดระบบแล้วส่งออกเป็น MP4, GIF หรือ WebP

**macOS 14+** · **Windows 10+** ([Microsoft Store](https://apps.microsoft.com/detail/9p38m1hx9hvc)) · **Ubuntu 22.04 X11** (AppImage beta)

<details>
<summary>Linux: AppImageLauncher รุ่นเก่า</summary>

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

</details>

## เรียนรู้เพิ่มเติม

- รุ่นที่เผยแพร่: [GitHub Releases](https://github.com/victorfu/snap-tray/releases)
- เอกสารผู้ใช้: [หน้าแรกเอกสาร](docs/th/docs/index.md)
- บทช่วยสอน: [ศูนย์รวมบทช่วยสอน](docs/th/docs/tutorials/index.md)
- CLI: [ข้อมูลอ้างอิง CLI](docs/th/docs/cli.md)
- การแก้ไขปัญหา: [การแก้ไขปัญหา](docs/th/docs/troubleshooting.md)

## สำหรับนักพัฒนา

หากต้องการบิลด์ SnapTray จากซอร์สโค้ดหรือร่วมพัฒนาโค้ดเบส เริ่มที่ [เอกสารสำหรับนักพัฒนา](docs/developer/index.md) (ภาษาอังกฤษ)

<details>
<summary>สร้างและทดสอบในเครื่อง</summary>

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

</details>

ข้อมูลอ้างอิงสำหรับนักพัฒนาเพิ่มเติม (ภาษาอังกฤษ):

- [บิลด์จากซอร์สโค้ด](docs/developer/build-from-source.md)
- [การเผยแพร่และแพ็กเกจ](docs/developer/release-packaging.md)
- [ภาพรวมสถาปัตยกรรม](docs/developer/architecture.md)

## สัญญาอนุญาต

[MIT License](LICENSE)
