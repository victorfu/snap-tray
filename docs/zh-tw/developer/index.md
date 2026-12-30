---
last_modified_at: 2026-12-25
layout: docs
title: 開發者文件
seo_title: "SnapTray 開發者文件：集中整理建置、打包、架構與除錯整合資訊"
description: SnapTray 的技術文件主入口，集中整理建置、打包、架構與除錯整合資訊，不再把 GitHub README 撐成長文總表。
permalink: /zh-tw/developer/
lang: zh-tw
route_key: developer_home
nav_data: developer_nav
docs_copy_key: developer
---

這裡是 SnapTray 技術文件的主入口。根 README 會保持產品導向；原本放在 README 與 AGENTS 的技術長文，現在集中整理於此。

## 參考文件

這些頁面描述專案目前的運作方式。修改程式碼時，請在同一個變更中更新對應頁面。

- [從原始碼建置](build-from-source.md)：前置需求、腳本、手動 CMake 流程、快取工具與本地建置排錯
- [發佈與打包](release-packaging.md)：DMG / NSIS / MSIX / AppImage 打包、簽章、公證、Store 提交流程與圖示資產
- [架構總覽](architecture.md)：專案結構、library 邊界、架構模式、平台對照與開發慣例
- [錄影同步驗證矩陣](recording-sync-matrix.md)：以故障注入端到端驗證錄影、報告與 A/B 比較，以及實機流程
- [UI 設計規範](../../developer/ui-design-guidelines.md)（英文）：共用視覺方向、互動規則，以及各介面的契約與驗收證據
- [選框邊界吸附](../../developer/boundary-snap.md)（英文）：像素評分、裁切幾何、互動限制與效能驗證，另附[驗收矩陣](../../developer/boundary-snap-acceptance.md)
- [網站分析](../../developer/site-analytics.md)（英文）：snaptray.cc 的選擇加入式 GA4、事件契約、活動歸因與唯讀報表

繁體中文頁面的更新可能落後於英文版，內容有出入時以英文版為準。

## 功能筆記

單一功能的設計與驗證筆記，皆為英文的純 Markdown，請在 GitHub 上閱讀。

- [標註對齊輔助](https://github.com/victorfu/snap-tray/blob/main/docs/developer/annotation-alignment.md)：吸附幾何、座標規則與驗證
- [Mosaic 增量預覽](https://github.com/victorfu/snap-tray/blob/main/docs/developer/performance/mosaic-stroke.md)：tile 快取、相容性限制與基準測試
- [區域擷取效能檢查](https://github.com/victorfu/snap-tray/blob/main/docs/developer/performance/region-capture.md)：擷取、工具列、放大鏡與 OCR 的計時流程與實測結果
- [長截圖交接](https://github.com/victorfu/snap-tray/blob/main/docs/developer/scrolling-capture-handoff.md)：[#265](https://github.com/victorfu/snap-tray/issues/265) 的平台分工與下一個 Windows 里程碑，第一版範圍見[互動設計](https://github.com/victorfu/snap-tray/blob/main/docs/superpowers/specs/2026-12-12-scrolling-capture-design.md)，macOS 瀏覽器容許小範圍循環動畫的做法見[動畫區設計](https://github.com/victorfu/snap-tray/blob/main/docs/superpowers/specs/2026-12-29-scroll-capture-animated-spots-design.md)

## 驗收紀錄

有日期的驗收證據。每份紀錄都會註明對應的 issue 與環境、已知的版本，以及尚未測試的項目。

- [長截圖驗收](https://github.com/victorfu/snap-tray/blob/main/docs/developer/validation/scroll-capture.md)：#265 的實測結果與待測項目
- [Design System 2.0 驗收](https://github.com/victorfu/snap-tray/blob/main/docs/developer/validation/design-system-2.md)：[#516](https://github.com/victorfu/snap-tray/issues/516) 的視覺檢查與 Windows 計時
- [Windows 錄影驗收（2026-11-28）](https://github.com/victorfu/snap-tray/blob/main/docs/developer/validation/recording-windows-2026-11-28/README.md)：錄影同步驗證矩陣引用的實機報告
- [#238 Windows UI 驗收](https://github.com/victorfu/snap-tray/blob/main/docs/developer/validation/windows-ui-acceptance-238.md)：UI 設計規範引用的 Windows 11 測試紀錄
- [截圖剪貼簿相容性](https://github.com/victorfu/snap-tray/blob/main/docs/developer/validation/clipboard-image-file.md)：「圖片與檔案」剪貼簿格式測過的接收端

## 本區以外的文件

- [設計規格](https://github.com/victorfu/snap-tray/tree/main/docs/superpowers/specs)：功能實作前寫下的設計文件，記錄當時的決策，之後不再更新
- 根目錄、`src/recording/` 與 `tests/` 的 `AGENTS.md`：給 coding agent 的規則。`CLAUDE.md` 是指向根目錄 `AGENTS.md` 的符號連結
- [`tools/scroll-probe/README.md`](https://github.com/victorfu/snap-tray/blob/main/tools/scroll-probe/README.md)、[`tests/Video/fixtures/README.md`](https://github.com/victorfu/snap-tray/blob/main/tests/Video/fixtures/README.md)、[`packaging/windows/assets/README.md`](https://github.com/victorfu/snap-tray/blob/main/packaging/windows/assets/README.md) 與 [`resources/recording-cursors/README.md`](https://github.com/victorfu/snap-tray/blob/main/resources/recording-cursors/README.md)：說明同目錄的檔案
- [`CHANGELOG.md`](https://github.com/victorfu/snap-tray/blob/main/CHANGELOG.md)：使用者導向的版本紀錄，也是 GitHub Release 與網站版本頁的來源

## 新文件放哪裡

| 文件 | 位置 | 保留期限 |
| --- | --- | --- |
| 參考頁面 | `docs/developer/<name>.md`，需有 front matter，並在 `docs/_data/routes.yml` 加上路由。要顯示在側欄時再加入 `docs/_data/developer_nav.yml`。 | 隨程式碼持續更新 |
| 功能筆記 | `docs/developer/<name>.md`，不加 front matter | 功能存在期間保留 |
| 量測流程與結果 | `docs/developer/performance/` | 流程仍可執行時保留 |
| 驗收證據 | `docs/developer/validation/`，附資料檔時使用有日期的資料夾 | issue 關閉後移除；仍被參考頁面引用，或記載的流程仍在使用時保留 |
| 設計規格 | `docs/superpowers/specs/` | 作為有日期的紀錄保留 |
| 實作計畫 | `docs/superpowers/plans/` | 工作合併後刪除 |

Review 追蹤表、進度報告與 PR 回饋紀錄請放在 issue 或 pull request。被移除的文件都留在 Git 歷史中。新增文件後，請把它列在本頁。

## 受眾分工

- GitHub `README`：產品著陸頁、下載入口與高階工作流概覽
- `/docs/*`：使用者教學、功能參考、疑難排解、FAQ 與 CLI 使用方式
- `/developer/*`：貢獻者與 agent 需要的技術參考

## 真實來源原則

- 產品介紹與價值主張放在 README 與網站首頁
- 使用者操作細節放在 `/docs/*`
- 建置、打包、架構、debug-only 整合資訊放在 `/developer/*`
- `AGENTS.md` 只保留精簡操作索引，避免重複維護會漂移的長清單

## 建議閱讀順序

1. [從原始碼建置](build-from-source.md)
2. [架構總覽](architecture.md)
3. [發佈與打包](release-packaging.md)

## 相關使用者文件

- [快速開始](../docs/getting-started.md)
- [命令列](../docs/cli.md)
- [疑難排解](../docs/troubleshooting.md)
- [常見問題](../docs/faq.md)
