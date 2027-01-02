# LongShot in SnapTray Debug

Use the [developer build](build-from-source.md) on macOS or Windows.
Build with `./scripts/build.sh` on macOS or `scripts\build.bat` in the
Windows MSVC developer environment. Quit any running Debug instance
before launching the rebuilt app. The controller, tray command and
optional shortcut are available only in Debug.

Test Safari or Chrome on macOS and Chrome or Edge on Windows. On macOS,
grant the Debug app Screen Recording and Accessibility access when prompted.

Choose **Scrolling Capture (Debug)**, then click once in the page text to start
**Auto down**. There is no need to select a mode or use the wheel.

### Manual scrolling

Select **Manual** in the panel before clicking.
Click inside the article or chat. You can also hold **Option** on macOS or
**Alt** on Windows to override an automatic selection. On macOS you can start over a link,
video thumbnail or embedded ad. To dismiss hover previews, LongShot may
move the idle pointer once to a verified edge of the same scrolling area.
You can move the pointer during capture. Once LongShot detects that you
moved it, it leaves it alone when capture ends. Keep scrolling the same
pane. If a popup persists, move off it. Wait for the first thumbnail, then scroll
down slowly in that pane. If the height stops growing and a warning appears,
scroll back up until the warning clears. If you cannot reconnect, choose **Review segment** to inspect only the verified
part, or **Reselect** if there is no verified extension. If you went above
the starting position, scroll down to it. Pause and choose **Finish** to
review the segment. Esc cancels. Check animated areas and seams before
saving. Local motion may be frozen and changes to layout can require a new
capture. The preview shows the longest accepted segment even when rewinding.

### Automatic scrolling

1. Open a page in a single unobstructed browser window. Wait for the
   page to settle. For a whole page, start at the top.
2. Choose **Scrolling Capture (Debug)** from the tray. To assign a shortcut,
   open **Settings → Hotkeys → Capture**. It starts unassigned.
3. Click once in the article or conversation for **Auto down**.
   For **Auto up**, select it before clicking. Shift-click also starts **Auto up**. The browser stays at the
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

On Windows with two displays, press **F11** in Chrome or Edge before
starting LongShot to avoid the maximized browser frame. Wait for the
fullscreen hint to disappear and keep the pointer away from the top
edge. LongShot places the toolbar on the other display. Leave fullscreen
after finishing or cancelling. With one display, leave space for the toolbar.

Only a verified range covers the selected scroll area from top to bottom.
A segment can omit page edges, sidebars or later content. On Windows,
check the top and bottom edge warnings in review. At 125%,
Edge can lose three pixels at the top and one at the bottom. At 150%,
Edge can lose the first row. Chrome can lose the last at both scales. LongShot omits pixels
hidden by the browser frame. Fixed content, moving ads and dynamic
layouts can interrupt a capture. Confirmed browser documents
allow up to 512 inputs. Other targets, including nested Windows panes,
use 128. The 64 Mi-pixel image limit applies to both. For longer pages
start another capture and check the overlap. Avoid elevated windows and
windows spanning monitors.
In fullscreen Manual mode a nested PDF viewer can produce a segment.
Check every page and the trailing whitespace. In Edge, page transitions
can disagree with UI Automation by a pixel and require a rewind. For
video feeds, select a clear margin in the document away from players
and ad controls. A nested scroller can interrupt capture until it clears.
Other applications are outside this trial.

## macOS 與 Windows 長截圖開發版

重新編譯後先退出正在執行的 Debug 版，再開啟 SnapTray-Debug。
macOS 請使用 Safari 或 Chrome，並依提示授予螢幕錄製和輔助使用權限。
Windows 請使用 Chrome 或 Edge。若有兩台螢幕，可先按 **F11** 進入全螢幕，
避開最大化視窗的邊框。等全螢幕提示消失後再啟動 LongShot，游標請避開畫面頂端。
工具列會移到另一台螢幕。完成或取消後再退出全螢幕。單螢幕請預留工具列空間。

從系統匣選「長截圖（Debug）」，在正文點一下就會自動向下捲動，不必先選模式或操作滾輪。

### 手動捲動

在面板選「手動」，再點選正文或對話區。
若已選自動模式，也能按住 macOS 的 **Option** 或 Windows 的 **Alt** 點選以改用手動。等第一張縮圖出現後，在同一區域慢慢往下捲。若出現提示，請捲回最後擷取的位置，等警告消失後再往下捲。回捲時預覽保留先前已接好的長圖。
若超過起點，請往下捲回起點。停下後按「完成」檢查片段，按 Esc 可取消。
動態區域可能保留較早的畫面，儲存前請檢查接縫。若版面重排後無法接回，請重新擷取。

### 自動捲動

1. 等內容穩定後，從系統匣選「長截圖（Debug）」。
   也可到「設定 → 快捷鍵 → 擷取」自行指定快捷鍵。
2. 直接點一下正文或對話區即可自動向下擷取。若要向上，先選「自動向上」再點正文。也可按住 Shift 點選以自動向上擷取。
   若提示移開游標，請立即將游標移到清單外。擷取中請勿手動捲動或切換視窗。
   點選箭頭可收合或展開即時預覽，空間不足時的自動收合不會改變上次的選擇。
3. 「提前完成」保留已驗證的內容。擷取中按 Esc 或取消會捨棄本次結果。
   無法辨識時，請移除遮擋、縮小視窗並重新選取。
4. 用 Page Up、Page Down、Home、End 或右側縮圖檢查首末行和邊緣，
   再複製、儲存或釘選。儲存失敗時可另選位置。
5. 「片段」可能缺少頁面邊緣或後續內容。Windows 請留意預覽中的頂部與底部裁切提示。
   Edge 在 125% 縮放下可能少了頂端 3 個像素和底端 1 個像素。150% 時，
   Edge 可能少了首列像素。Chrome 在這兩種縮放下都可能少了末列。瀏覽器邊框遮住的像素會略過。
   已確認的瀏覽器文件最多 512 步，其他目標最多 128 步。
   每張圖上限為 64 Mi-pixels，長頁請分段擷取並確認接合處。
   全螢幕手動模式可嘗試擷取內建 PDF 閱讀器的片段，請核對每頁及末頁空白。
   Edge 換頁時的實際捲動量可能和 UIA 回報相差一個像素，遇到警告請回捲。
   影片頁請點選文件內的空白邊界，避開播放器和廣告控制項。
   本次內測不涵蓋跨螢幕視窗或其他應用程式。
