---
layout: page
title: 코드 서명 정책
permalink: /ko/code-signing/
lang: ko
route_key: code_signing
---

Victor Fu가 SnapTray 유지 관리, 기여 검토 및 배포를 담당합니다. 태그가 지정된 소스에서 배포 패키지를 빌드합니다. 서명이 활성화된 경우 자체 빌드에 서명합니다. 외부 구성 요소에는 각각의 게시자가 있습니다.

## Windows 설치 파일 확인

Windows v1.0.76 설치 파일은 서명되지 않았습니다. 다른 버전도 실행 전에 아래 명령으로 확인하고 유효한 서명의 게시자를 릴리스 정보와 비교하세요. 서명이 유효하지 않거나 게시자가 다르면 설치를 중단하고 신고하세요.

```powershell
Get-AuthenticodeSignature .\SnapTray-1.0.76-Setup.exe |
    Format-List Status, SignerCertificate, TimeStamperCertificate
```

Windows EXE 설치 프로그램은 자동 설치와 업그레이드 시에도 개인 네트워크 전용 인바운드 방화벽 규칙 **SnapTray Device Sync** 를 추가하거나 교체합니다. 동기화를 꺼도 규칙은 유지되며 앱 제거 시 삭제됩니다.

## 업데이트 검증

WinSparkle은 Windows 업데이트를 별도로 검증하며 설치 파일 게시자를 증명하지 않습니다. macOS 직접 배포판은 Developer ID 서명과 공증을, Linux AppImage 업데이트는 OpenPGP 서명을 사용합니다.

[릴리스](https://github.com/victorfu/snap-tray/releases) · [개인정보 처리방침](/ko/privacy/) · [문제 신고](https://github.com/victorfu/snap-tray/issues)
