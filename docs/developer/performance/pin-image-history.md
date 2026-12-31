# Image Undo and Redo memory

The [PhotoCraft history implementation](https://github.com/storytold/photocraft/blob/bd86784f15d82552c4d9c108d063a33d03f72d00/crates/ops/src/lib.rs#L1589-L1655) combines a state limit with a pixel budget and keeps the newest edit. SnapTray uses the measurements below to choose the budget.

Each pin retains up to ten image edits, subject to a 512 MiB pixel budget.
The current canvas counts once as an endpoint of the chain. Adjacent snapshots
can share a pixmap and multiple layout regions can share an image. The estimate
uses physical dimensions and depth for pixmaps, and `sizeInBytes()` for region
images. Cache keys are deduplicated separately for each Qt type.

The [image edit history](../../../src/PinWindow.cpp) discards the oldest prefix
when a new crop, strip, cutout or layout edit commits. Undo and Redo move entries
between stacks without changing the set of retained snapshots. A new edit after
Undo discards the prior Redo branch and its dependent annotation commands.
The newest edit remains reversible even if its two endpoints alone exceed the
budget. Annotation history, display caches, temporary allocations and other pins
are outside this budget.

## Reproduce the measurement

Start at the repository root with a test-enabled Windows Debug build. Each size needs a
fresh process because the peak working set covers the process lifetime.

```batch
call scripts\setup-msvc.bat
call scripts\detect-qt.bat
set "PATH=%QT_PATH%\bin;%PATH%"
cmake --build build --parallel 8 --target PinWindow_CropUndo
build\tests\PinWindow_CropUndo.exe -platform offscreen imageHistoryBudget imageHistoryCountsSharedRegions -o build/history-checks.txt,txt
set SNAPTRAY_HISTORY_BENCHMARK=1
build\tests\PinWindow_CropUndo.exe -platform offscreen benchmarkImageHistory:4k -o build/history-4k.txt,txt
build\tests\PinWindow_CropUndo.exe -platform offscreen benchmarkImageHistory:long -o build/history-long.txt,txt
set SNAPTRAY_HISTORY_BENCHMARK=
```

The [benchmark](../../../tests/PinWindow/tst_CropUndo.cpp) uses a hidden pin
with a gradient at DPR 1. It removes eight rows from the bottom ten times,
undoes all retained edits, redoes them and clears history. Each `IMAGE_HISTORY`
line reports the phase, Undo depth, Redo depth, private bytes, working set
bytes and peak working set bytes. Process counters are Windows-only.

## Results

Windows 11 x64, Qt 6.12.0 Debug, MSVC, offscreen. One run per size and policy on the development build based on 87e2c831, with the mosaic zoom fix present in both runs.
Private memory is sampled after crop ten and after clearing the restored
history. Peak includes transient allocations throughout the run. All memory
values below are MiB.

| Original pixels | Policy | Undo steps | Private after edits | Private after clear | Peak working set |
| --- | --- | ---: | ---: | ---: | ---: |
| 3840 × 2160 | Ten steps | 10 | 379.2 | 99.1 | 441.6 |
| 3840 × 2160 | Ten steps and 512 MiB | 10 | 379.2 | 99.1 | 441.7 |
| 1440 × 30000 | Ten steps | 10 | 1984.9 | 500.8 | 2176.7 |
| 1440 × 30000 | Ten steps and 512 MiB | 2 | 830.3 | 500.9 | 1025.2 |

The 4K sequence requires about 342 MiB of distinct 32-bit canvas pixels.
At the end of the long sequence, the latest three canvases require 493 MiB
and four require 658 MiB. A 512 MiB budget preserves two long-image edits
and all ten 4K edits. Peak working set fell by 52.9% for the long case.
Large temporary copies still occur before an edit commits.
