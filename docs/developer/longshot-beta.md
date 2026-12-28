# SnapTray Longshot Beta for Windows

This internal build supports Chrome and Edge on Windows 10 version 2004
or later. Install for the current user, then open **SnapTray Longshot Beta**
from Start. The beta has separate preferences. Exit any other SnapTray
instance first to avoid competing global shortcuts. Updates are manual.

1. Open a page in a single unobstructed browser window. Wait for the
   page to settle. For a whole page, start at the top.
2. Choose **Scrolling Capture (Beta)** from the tray. To assign a shortcut,
   open **Settings → Hotkeys → Capture**. It starts unassigned.
3. Point to the desired window. Click inside the article or conversation
   to scroll down. Shift-click to scroll up. The browser stays at the
   final position. To prevent row highlights, SnapTray temporarily moves
   the pointer to the browser toolbar if it is still at the selection
   point. Leave it there to have it return after capture. Do not scroll
   manually or switch windows during capture.
4. Watch the thumbnail and accepted height. **Finish now** keeps verified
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
layouts can interrupt a capture. The current limits are 128 inputs and
64 Mi-pixels per image. For longer pages start another capture and
check the overlap. Avoid elevated windows and windows spanning monitors.
PDFs and other applications are outside this trial.

## Windows 長截圖內測版

建議先結束其他 SnapTray，以免快捷鍵衝突。安裝後從「開始」功能表開啟
**SnapTray Longshot Beta**。本版使用獨立設定，需手動更新。

1. 在 Chrome 或 Edge 開啟頁面，等內容穩定後，從系統匣選「長截圖（Beta）」。
   也可到「設定 → 快捷鍵 → 擷取」自行指定快捷鍵。
2. 在正文或對話區按一下，從目前位置往下擷取。按住 Shift 再點一下會往上擷取。
   滑鼠若停在點選處，程式會暫時將它移到瀏覽器工具列，避免清單反白。留在工具列
   不動，擷取結束時滑鼠會回到原處。擷取中請勿手動捲動或切換視窗，
   結束後瀏覽器會停在最後位置。
3. 「提前完成」保留已驗證的內容。擷取中按 Esc 或取消會捨棄本次結果。
   無法辨識時，請移除遮擋、縮小視窗並重新選取。
4. 用 Page Up、Page Down、Home、End 或右側縮圖檢查首末行和邊緣，
   再複製、儲存或釘選。儲存失敗時可另選位置。
5. 「片段」可能缺少頁面邊緣或後續內容。Edge 在 125% 縮放下可能少了頂端
   3 個像素。單次上限為 128 步或 64 Mi-pixels，長頁請分段擷取並確認接合處。
   本次內測不涵蓋 PDF、跨螢幕視窗或其他應用程式。
