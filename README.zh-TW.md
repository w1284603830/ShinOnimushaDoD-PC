# 新鬼武者 DAWN OF DREAMS PC 移植

[English](README.md)

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

以靜態重編譯（[PS2Recomp-Fixer](https://github.com/w1284603830/PS2Recomp-Fixer)）把 PlayStation 2 版《新鬼武者 DAWN OF DREAMS》轉成 Windows 原生程式。
畫面由 PCSX2 的硬體 GS（DX11/DX12）繪製，VU1 用 PCSX2 的 microVU，IOP 模組照原樣執行。

**本倉庫不含任何遊戲內容。** 遊戲程式碼是在你自己的電腦上，從你自己的光碟映像產生的；產生的程式碼、編好的 `dod.exe` 都含有遊戲本身的程式，請勿上傳或散布。

## 需要的光碟

日版《新鬼武者 DAWN OF DREAMS》：

| | 產品編號 | 版本 | Redump |
|---|---|---|---|
| Disc 1 | SLPM-66275 | VER 1.02 | [32488](http://redump.org/disc/32488/) |
| Disc 2 | SLPM-66276 | VER 1.02 | [32487](http://redump.org/disc/32487/) |

- 也接受以日版為底的中文版（雙碟，或兩碟合為一個映像的 PC 合盤）。
- **美版、歐版不支援**（主程式不同，PC 程式碼是從日版主程式產生的）。
- 檢查方式：讀取光碟的 `SYSTEM.CNF` 與主程式。主程式要跟 Redump 日版逐位元組相同；中文版的主程式在日版上改了三個字（換碟檢查與序章字幕載入），還原後也要完全相同。檢查只讀取，不修改映像。
- 自己檢查：`python -I tools/prepare_game.py check <映像>`。

## 玩家：下載啟動器

到 [Releases](../../releases) 下載啟動器，選擇光碟映像即可。第一次啟動時：

1. 檢查光碟（上面的條件），顯示「日版」或「日版為底的中文版」；不支援就說明原因。
2. 從光碟的主程式產生遊戲程式碼（幾分鐘）。
3. 在本機編譯遊戲。需要 Microsoft 的 **Visual Studio 2022 Build Tools**（「使用 C++ 的桌面開發」）；沒有的話啟動器會開啟微軟官方安裝程式。第一次編譯需要較長時間，之後直接啟動。

Releases 只提供啟動器、引擎（GS DLL、ps2_recomp 等）與原始碼，不提供遊戲程式或任何遊戲檔案。

### 用 RecompLauncher

[RecompLauncher](https://recomplauncher.com) 也可以安裝並準備遊戲（僅限 Windows）。
它會要求 Disc 1，以及 Disc 2（PC 合盤不需要；Disc 2 可以不放，但遊戲到換碟處會停住），然後在背景執行同一套建置（`DodLauncher.exe --prepare`，不開視窗），按「Play」就直接啟動遊戲（`DodLauncher.exe --play`）。
請先安裝 Visual Studio 2022 Build Tools（「使用 C++ 的桌面開發」，[安裝程式](https://aka.ms/vs/17/release/vs_BuildTools.exe)），RecompLauncher 不會替你安裝。
更新後只有在遊戲程式碼有變動時才會重新編譯。存檔（`savedata\`）、設定（`dod.ini`）與日誌（`logs\`）都留在遊戲資料夾。
尚未在 Linux / Proton 或 Steam Deck 上測試；編譯需要 Visual Studio，在那些環境無法執行。

## 自行建置

需要 Windows 10/11 x64、Visual Studio 2022（或 Build Tools）的 C++ 桌面開發、Git、Python 3.9 以上。在 PowerShell 中：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File fetch_deps.ps1     # 下載固定版本的相依套件（SHA256 核對）
powershell -NoProfile -ExecutionPolicy Bypass -File build_all.ps1      # kzvu、pcsx2gs.dll、ps2_recomp
python -I tools/prepare_game.py generate <Disc 1 映像> --boot-files dist/game/discA
powershell -NoProfile -ExecutionPolicy Bypass -File build_all.ps1 -Part game
powershell -NoProfile -ExecutionPolicy Bypass -File build_all.ps1 -Part install   # 裝到 dist\
```

`prepare_game.py generate` 會：把中文版主程式還原為日版 → 用 `recomp/functions.csv`（Ghidra 函式表）與 `recomp/dod.toml.in` 執行 `ps2_recomp` → 把產生的程式碼放進 `third_party/src/PS2Recomp/ps2xRuntime/src/runner` → 套用 `tools/patches/` 的修正（劇情 CG、寬螢幕、金手指選單開關、晚取樣輸入、高畫質 CG、派送表；中文版另加序章字幕）。

接著在 `dist\` 放一個 `dod.ini`（啟動器會自動寫）：

```ini
disc_a = D:\Games\SLPM-66275.iso
disc_b = D:\Games\SLPM-66276.iso
aspect = 16:9
window = 1600x900
fullscreen = 0
```

PC 合盤用 `disc_merged = <映像>` 取代 `disc_a` / `disc_b`。

玩家下載包由乾淨的 clone 打包（執行過 `fetch_deps.ps1` 與 `build_all.ps1`、尚未 `prepare_game.py generate`）：
`tools/make_release.ps1 -Version <x.y.z>`；資料夾裡有生成的程式碼時它會拒絕打包。

## 選用：clang-cl／PGO 建置

正式版本用 MSVC 編譯。想試試用 LLVM 的 clang-cl 編譯、或加上以自己遊玩資料訓練的 PGO（profile-guided optimization），可用
`tools/build_clang.ps1`，它會編譯並覆蓋安裝 `dod.exe`。除了上面的需求，還要安裝 [LLVM](https://github.com/llvm/llvm-project/releases)
19 以上（Windows 安裝程式 `LLVM-<版本>-win64.exe`；需要 `clang-cl`、`lld-link`、`llvm-lib`，PGO 另需 `llvm-profdata`）。
在倉庫資料夾執行；用啟動器下載包的話，在 `source` 資料夾執行並加上 `-Dist ..`（遊戲資料夾）：

```powershell
# 一般 clang-cl 版本
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build_clang.ps1 -Dist ..
# PGO 第 1 步：插樁版本（執行較慢）。玩一段時間（戰鬥、劇情、選單）後正常結束遊戲，
#             每次遊玩都會累積到 dod.exe 旁的 dod-*.profraw
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build_clang.ps1 -Mode generate -Dist ..
# PGO 第 2 步：合併這些資料並編譯最佳化版本
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build_clang.ps1 -Mode use -Dist ..
```

LLVM 不在 `C:\Program Files\LLVM` 時加上 `-Llvm <clang-cl.exe 所在資料夾>`。要換回正式版本：
`powershell -NoProfile -ExecutionPolicy Bypass -File build_all.ps1 -Part install -Dist ..`（或按啟動器的重新產生）。
clang 版本的編譯選項與 MSVC 版相同，另加 SSE4.1（執行環境的最低 CPU 需求）。

## 內容

- 寬螢幕（`aspect = 16:9`，Hor+ 投影）、內部解析度與 SSAA、全螢幕／視窗
- 手把（SDL2）與鍵盤、雙人、遊戲內選單（長按 Esc 或手把 START）
- F2 金手指選單、劇情 CG 去交錯與節奏修正、可選的高畫質 CG（自備影片）

不包含：任何遊戲檔案、高畫質材質、中文化內容，以及開發時的角色／戰鬥 MOD（其程式含有其他遊戲的資料，不公開；相關程式碼以 `DOD_WITH_MODS` 排除，GS 端的 MOD 圖像以無資料的替身取代）。

## 授權

GPL-3.0（`LICENSE`），各元件授權見 [THIRD_PARTY.md](THIRD_PARTY.md)。圖示是原創的抽象圖形（`launcher/Assets/make_icon.py`）。

《新鬼武者》是 CAPCOM 的商標，PlayStation 2 是 Sony Interactive Entertainment 的商標。本專案與 CAPCOM、Sony 及 PCSX2 團隊無關。
