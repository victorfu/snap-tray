# LongShot in SnapTray Debug

Use the [developer build](build-from-source.md) on macOS or Windows.
Build with `./scripts/build.sh` on macOS or `scripts\build.bat` in the
Windows MSVC developer environment. Quit any running Debug instance
before launching the rebuilt app. The controller, tray command and
optional shortcut are available only in Debug.

## macOS area capture

1. Grant Screen Recording to SnapTray Debug. Open Safari or Chrome and choose
   **Scrolling Capture (Debug)** from the tray on that display.
2. Drag over content in one unobstructed window, excluding fixed bars. Move the
   box or drag a corner to adjust it. Click **Start Capture** or press Return.
3. Wait for the thumbnail, then scroll down or right. Keep to one axis. To use
   **Auto-Scroll**, grant Accessibility, choose the down or right arrow and
   move inside the selection. Moving out pauses automatic input.
4. If alignment is lost, scroll back to the content at the end of the preview.
   **Done** keeps the accepted area. **Cancel** or Esc discards it.
5. Inspect the result before copying, saving or pinning. The 64 Mi-pixel limit,
   animated areas and repeated content can prevent a complete capture. The
   result describes a selected area, not verified coverage of a whole document.

## Windows window capture

Test Chrome or Edge on Windows.

1. Open a page in a single unobstructed browser window. Wait for the
   page to settle. For a whole page, start at the top.
2. Choose **Scrolling Capture (Debug)** from the tray. To assign a shortcut,
   open **Settings → Hotkeys → Capture**. It starts unassigned.
3. Point to the desired window. Click inside the article or conversation
   to scroll down. Shift-click to scroll up. The browser stays at the
   final position. If asked, move the pointer off the list immediately.
   Otherwise leave the pointer still. Do not scroll manually or switch windows.
4. Watch the thumbnail and accepted height. Use the chevron to hide or
   show the preview. SnapTray remembers your choice. When space is tight
   it temporarily shows only the toolbar. **Finish now** keeps verified
   rows. **Cancel** or Esc during capture discards the attempt. If the
   target is unavailable, shrink the window or clear overlays and choose
   **Reselect**.
5. Review the coverage label, first and last lines, and both margins.
   Page Up and Page Down move through the image. Home and End jump to
   its ends. Drag the overview to navigate while zoomed in.
6. Choose **Copy**, **Save** or **Pin**. Partial results use segment
   labels. If saving fails, **Save as…** lets you pick another location.
   Closing an unsaved, uncopied image asks you to confirm.

Only a verified range covers the selected scroll area from top to bottom.
A segment can omit page edges, sidebars or later content. At 125% Edge
can lose three pixels at the top. Fixed content, moving ads and dynamic
layouts can interrupt a capture. Confirmed browser documents
allow up to 512 inputs. Other targets, including nested Windows panes,
use 128. The 64 Mi-pixel image limit applies to both. For longer pages
start another capture and check the overlap. Avoid elevated windows and
windows spanning monitors.
PDFs and other applications are outside this trial.

## macOS 與 Windows 長截圖開發版

重新編譯後先退出正在執行的 Debug 版，再開啟 SnapTray-Debug。
### macOS 區域擷取

1. 授予螢幕錄製權限。從選單選擇「長截圖（Debug）」，框選單一視窗內的正文，避開固定欄。
2. 可移動選框或拖曳四角。按「開始擷取」後等縮圖出現，再手動向下或向右捲動。
3. 自動捲動需要輔助使用權限。選擇方向後將游標移入範圍，移出即可暫停。
4. 若失配，回捲至預覽末端的內容。按「完成」檢查選取的片段，再複製、儲存或釘選。
   按 Esc 或「取消」會捨棄結果。圖片上限為 64 Mi-pixels。

### Windows 視窗擷取

請使用 Chrome 或 Edge。

1. 等內容穩定後，從系統匣選「長截圖（Debug）」。
   也可到「設定 → 快捷鍵 → 擷取」自行指定快捷鍵。
2. 在正文或對話區按一下，從目前位置往下擷取。按住 Shift 再點一下會往上擷取。
   若提示移開游標，請立即將游標移到清單外。擷取中請勿手動捲動或切換視窗。
   點選箭頭可收合或展開即時預覽，空間不足時的自動收合不會改變上次的選擇。
3. 「提前完成」保留已驗證的內容。擷取中按 Esc 或取消會捨棄本次結果。
   無法辨識時，請移除遮擋、縮小視窗並重新選取。
4. 用 Page Up、Page Down、Home、End 或右側縮圖檢查首末行和邊緣，
   再複製、儲存或釘選。儲存失敗時可另選位置。
5. 「片段」可能缺少頁面邊緣或後續內容。Edge 在 125% 縮放下可能少了頂端
   3 個像素。已確認的瀏覽器文件最多 512 步，其他目標最多 128 步。
   每張圖上限為 64 Mi-pixels，長頁請分段擷取並確認接合處。
   本次內測不涵蓋 PDF、跨螢幕視窗或其他應用程式。
