# Scrolling capture on macOS

Use a macOS Debug build. Windows, Linux and release builds do not expose a scrolling capture action.

1. Choose **Scrolling Capture (Debug)** in the tray. Grant Screen Recording access if requested.
2. Drag inside one visible window. Keep fixed bars, floating video and scrollbars outside the selection. Move the rectangle or drag its corners to adjust it. Select at least 100 × 100 points.
3. For manual capture, use Vision or switch to Classic, choose **Start Capture** and scroll down or right. The preview follows the leading direction until three direction votes lock one axis. For a horizontal capture, wait for three rightward matches before choosing Done. Until then the vertical image remains the primary output. If alignment fails, return to the last visible match and continue slowly.
4. For automatic capture, choose **↓ Auto-Scroll** directly or use the down or right control before the first manual extension. Grant Accessibility access for automatic input. Move the pointer inside to run, outside to pause. Stop returns to manual capture. An unchanged frame does not end capture.
5. Choose **Done** to open the current image in a pin for review, editing, saving or copying. Cancel or Escape discards it.

## What to check

Run `ScrollCapture_AreaMosaic` and the `areaGrab` cases in `App_MainApplicationTrayMenu`. The latter include a macOS-only Vision registration check. On a Mac, check a numbered document at 1× and 2× in both axes. Compare the saved PNG to the document, including the first and last rows. Repeat after pausing, reversing, switching windows and cancelling with a capture pending. Verify the output excludes the preview and toolbar.

A full initial image anchors the result. Later frames replace the overlapping bottom 75% or right 70% of the selection. Repeated patterns, sticky content and animations can produce ambiguous matches. Automatic capture can reuse a learned displacement. Review seams and the final edge before sharing. The image size guard is 64 Mi pixels.

## macOS 長截圖

在 Debug 版選擇「長截圖」，於單一視窗內框選捲動範圍，避開固定欄。按「開始擷取」後可向下或向右捲動。選擇自動捲動時，將游標移入選區即可開始，移出則暫停。按「完成」會開啟釘選視窗，可在這裡檢查、編輯、複製或儲存。動態內容與重複圖樣可能造成錯接，請檢查接縫與最後一列。
