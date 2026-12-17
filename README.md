# FLSUN QQ-S Pro 自製 Marlin 韌體

給 **FLSUN QQ-S Pro**（Delta，HiSpeed 主板，STM32F103VE）用的 Marlin 2.1.2.1 韌體，觸控介面有中文和英文，原廠的 MKS Wi-Fi 模組也可以照常使用。

目前版本 **v3.4.3**。各版本跟 commit 的對照請看 [`VERSIONS.md`](VERSIONS.md)。

> ⚠️ 這是個人改機用的韌體，主要在一台機器上用過。預設是 **BMG 擠出機**（E 反向、415 步/mm），原廠擠出機請刷完到「設定 → 機器參數 → 擠出機」改成原廠 367、方向調整後存檔。刷之前先用 `M503` 把原本的設定記下來。

## 支援的硬體

| 項目 | 支援 |
|---|---|
| 主板 | FLSUN **HiSpeed V1.0**（STM32F103VE，MKS Robin mini 系） |
| 馬達驅動 | **TMC220x**（TMC2208／TMC2209，standalone）或 **A4988**。Release 裡兩種都有，第一次開機自動判斷（見下方） |
| Wi-Fi | 主板上的 **MKS Wi-Fi 模組**（ESP8266）。測試機有裝；沒裝模組的情況沒有測過 |
| 螢幕 | 原廠 320×240 觸控螢幕 |

- **驅動自動判斷**（v3.2.39 起）：A4988 跟 TMC 的馬達方向相反。Release 裡有 `Robin_mini.bin`（TMC 版）和 `QQSP_FW/`（`TMC.BIN`、`A4988.BIN`）。第一次開機會先做馬達方向測試：三塔從中間高度往上動 10 mm，任何一個限位開關碰到就停。往上＝這個版本對；往下＝自動換成另一個版本，請重新開機再確認一次。確認之前不會歸零、不會移動塔。確認後 `QQSP_FW/` 資料夾會自動刪除。
- A4988 版目前只有少數使用者在測，歡迎回報。

**Supported hardware (English)**: FLSUN QQ-S Pro with the **HiSpeed V1.0** board, **TMC220x** (TMC2208/2209, standalone) or **A4988** drivers, and the **MKS Wi-Fi (ESP8266) module**. A4988 and TMC need opposite motor directions: the release has both bins, and the first boot runs a motor direction test (towers move 10 mm up from mid-height, any endstop stops it; down = it swaps to the other bin and asks for a restart). Default extruder is a BMG (415 steps/mm, reversed); stock extruder users set 367 steps/mm and the direction under Settings → Machine → Extruder. The UI language can be switched to English (asked on first boot, or Settings → Features).

## 功能

- **中文／英文觸控介面**（`Marlin/src/lcd/tft/qqs/`）：主畫面、檔案瀏覽（新的檔案排在前面）、列印畫面，還有動畫（圖是自己畫的）。第一次開機會問語言，之後在「功能開關」切換
- **設定頁分組**：校準／檢測／韌體／Wi-Fi／PID 調整／機器參數／功能開關／G-code／觸控校準／恢復預設
- **校準**：
  - 手動 Delta 校準（影印紙，13 或 19 點，解出高度、塔柱偏移、半徑、塔角；剩下的誤差自動做成網格）
  - **手動網格**：用紙片量 49 點做網格，**不需要探頭**
  - Z 偏移（第一層高度）、Bowden 管長校正、PID 調校（結束時在畫面中間問要不要存）
- **磁吸探頭工具**：探頭高度、G33 Delta 自動校準、G29 網格、一鍵完成全部
  - 裝上探頭後先在中心量 5 次。範圍 ≤ 0.02 mm 直接繼續，0.02～0.04 mm 先問，超過 0.04 mm 就歸零並提示重新安裝
  - 探頭工作中按「取消」：量完這一步就停，並讀回存檔的值，不會留下改到一半的參數
- **網格頁**：建立網格（探頭）／手動網格（紙片）／開關網格／存檔，量不到的外圈每次重新外推；列印開始時網格沒開會提醒
- **檢測**：感測器即時狀態、限位開關一致性、探頭一致性、傳動診斷
- **歸零跟原廠一樣**：三塔一起快速上升，三塔一起退開，再慢速碰一次，最後往下 2 mm 放開開關；開關不穩會指出是哪一塔
- **Wi-Fi**（MKS ESP8266 模組）：
  - 切片軟體上傳後直接開印
  - 在印表機上掃描網路、輸入密碼、開熱點
  - 從印表機備份或刷寫 ESP8266 的韌體（不需要 USB 轉序列）
  - 搭配 [qqsp-mks-wifi](https://github.com/Georgeeee6yt/qqsp-mks-wifi) 的網頁，可以看列印狀態、從網頁選 SD 卡的檔案來印（中文長檔名也行），列印中可以暫停、繼續、停止
- **G-code 頁**：內建終端機，可以過濾 Wi-Fi 模組的背景輪詢和狀態回報
- **Smooth Linear Advance**（從上游 Marlin 移植，加上 S 曲線支援），預設 K = 0
- `M2011` 效能量測（步進中斷、planner 的 CPU 用量）
- Marlin 原本的選單已經整個拿掉，換成這套介面
- **調校精靈**：一步一步帶做限位一致性、PID、Delta 校準與網格（探頭或紙片）、第一層確認；新刷的機器開機會問一次
- **傳動診斷**（需探頭）：比對探頭和紙片在同一批點量到的高度，判斷皮帶、滑車這類傳動有沒有問題；異常時標出可疑的塔和滑車高度區段
- `M48` 會開啟探頭一致性測試，結果在串口印一行

## 刷韌體

下載：[Releases](https://github.com/Georgeeee6yt/qqsp-marlin/releases)（目前都是測試版 Pre-release，歡迎回報）。

| 版本 | 驅動 | 適合 |
|---|---|---|
| **v3.4.3** | TMC／A4988 自動判斷 | 建議用這版。調校精靈、傳動診斷、提示音 |
| v3.2.47 | TMC／A4988 自動判斷 | 手動網格、設定頁重新分組 |
| v3.2.37 | 只有 TMC | 舊版 |

### 刷機順序

**0. 刷之前**
- 確認硬體符合上面「支援的硬體」。
- 想留原廠設定的話，用 USB 連電腦（Pronterface 等）送 `M503`，把輸出存起來。
- 準備一張 SD 卡（FAT32）。原廠韌體的 `Robin_mini.bin` 也留一份，要刷回去時用。

**1. 主板韌體**
1. 把 Release 的 zip 解壓，`Robin_mini.bin` 和 `QQSP_FW` 資料夾放到 SD 卡根目錄（檔名、資料夾名不能改；舊的 `ROBIN_MINI.CUR` 可以刪掉）。
2. 關機插卡，開機。開機程式會自動更新，等它進到主畫面。
3. 出現「EEPROM 資料不符」→ 按「存成預設」。
4. 選語言（中文／English）。
5. 馬達方向測試：照畫面做。塔往下動的話會自動換版本，重開機後再做一次。

**2. 刷完一定要做（列印之前）**
1. **擠出機**：設定 → 機器參數 → 擠出機。預設是 BMG（415 步、方向相反）；原廠擠出機按「原廠 367」，再退料、取下 PTFE 管，按「擠出 10 mm」確認料往外走，反了就按「相反」，最後存檔。
2. **手動校準**：設定 → 校準 → 手動校準，用影印紙做一次。**預設的高度和塔柱偏移是開發者那台機器的值**，不校準直接印，噴嘴可能壓到熱床。
3. PID：設定 → PID 調整，噴頭、熱床各跑一次並存檔。
4. 第一次列印用小東西，盯著第一層。

**3. Wi-Fi 模組（選用）**

模組韌體和網頁在 [qqsp-mks-wifi 的 Releases](https://github.com/Georgeeee6yt/qqsp-mks-wifi/releases)。主板刷好後，可以直接在印表機上刷模組，不用拆、不用 USB 轉序列：
1. 把 `MksWifi.bin`、`MksWifi_WebView.bin` 放到 SD 卡根目錄。
2. 印表機：設定 → Wi-Fi → 模組韌體。每個按鈕都要 **3 秒內按兩次**。
3. **先按「備份模組」**：整顆模組存成 SD 卡上的 `ESPBAK.BIN`，刷壞了可以用「寫回模組」救回來。
   ⚠️ 這個備份檔裡有你的 **Wi-Fi 名稱和明文密碼**，不要分享、不要上傳。
4. 「更新模組」→ 完成後「更新網頁」。過程中不要關機。
5. 在印表機的 Wi-Fi 頁設定網路，或用瀏覽器打開印表機的 IP（網頁右上角可以切英文）。

**刷回原廠**（⚠️ 步驟是照原始碼和原廠檔案比對整理的，還沒有完整實機驗證，歡迎回報）

1. **Wi-Fi 模組先換回原廠韌體**（只有刷過 qqsp-mks-wifi 的人需要；趁主板還是這個韌體時做）：
   - 下載 Makerbase 官方的 [`MksWifi_CS1.0.4_200227.zip`](https://github.com/makerbase-mks/MKS-WIFI/tree/master/firmware_release)，解出 `MksWifi.bin`（347,664 bytes，SHA-256 開頭 `29b097c7735e8e05`）放到 SD 卡根目錄。
   - 設定 → Wi-Fi → 模組韌體 →「更新模組」。這個功能是從 ESP8266 晶片內建的燒錄模式寫入，**不需要 `ESPBAK.BIN`，模組韌體壞掉或空白也能刷**；Wi-Fi 設定會保留。
   - 有自己的 `ESPBAK.BIN` 的話，也可以用「寫回模組」還原成你那顆模組原本的樣子。
2. **主板換回原廠**：從 [FLSUN 官方支援頁](https://flsun3d.com/pages/qqs-support) 下載跟驅動相符的原廠包：
   - A4988 驅動：Default Firmware（`QQ-S_ProV2.5.rar`）
   - TMC2208／TMC2209：`4TMC2208_E_Acceleration_300.rar`
   - 兩包的 `Robin_mini.bin` 完全相同，差別只在 `robin_mini_config.txt`（XYZ 馬達方向、擠出機方向、擠出機加速度）。**選錯設定檔，歸零時滑車會往反方向走。**
   - 整包解壓到 SD 卡根目錄（`Robin_mini.bin`、`robin_mini_config.txt`、`mks_font/`、`mks_pic/`，不要多包一層資料夾），開機等它更新完。
   - 第一次歸零時手放在電源開關上，滑車往下走就馬上關機。
3. 原廠韌體開好後，確認 Wi-Fi 能連、能上傳。
- GD32 主控的板子：上面的原廠包是給 STM32 的，GD32 能不能用沒有確認，請先回報。

### Flashing (English)

Download from [Releases](https://github.com/Georgeeee6yt/qqsp-marlin/releases) (pre-releases; reports welcome). Use **v3.4.3** (TMC and A4988 in one release, tuning wizard, drive check, manual mesh).

1. Check the hardware (HiSpeed V1.0, TMC220x or A4988, MKS Wi-Fi module). Optionally save `M503` over USB, and keep the stock `Robin_mini.bin`.
2. Unzip the release and put `Robin_mini.bin` and the `QQSP_FW` folder in the SD card root (keep the names), power on and wait for the home screen. On "EEPROM mismatch" tap "Save as Default", pick the language, then follow the motor direction test (if the towers go down it swaps to the other bin; restart and test again).
3. **Before printing**: Settings → Machine → Extruder (stock extruder: "Stock 367", test 10 mm with the filament unloaded and the PTFE tube off, flip the direction if needed, Save); **Settings → Calibrate → Manual with a sheet of paper** (the default height and tower offsets are the developer's machine, the nozzle may hit the bed otherwise); PID for hotend and bed.
4. Wi-Fi module (optional): files from [qqsp-mks-wifi Releases](https://github.com/Georgeeee6yt/qqsp-mks-wifi/releases) to the SD root; Settings → Wi-Fi → Module; every button needs two taps within 3 s. **Back Up Module first** (`ESPBAK.BIN`; it holds your Wi-Fi name and password in plain text, do not share it), then Update Module, then Update Web UI.
5. Back to stock (from source and file comparison, not fully tested on hardware yet): first, while this firmware is still on the board, put Makerbase's official [`MksWifi.bin`](https://github.com/makerbase-mks/MKS-WIFI/tree/master/firmware_release) (CS1.0.4_200227, SHA-256 `29b097c7735e8e05…`) on the SD card and use Wi-Fi → Module → Update Module (works through the ESP8266 ROM loader, no backup needed). Then unpack the matching [FLSUN stock package](https://flsun3d.com/pages/qqs-support) to the SD root: Default for A4988, `4TMC2208_E_Acceleration_300` for TMC2208/2209. Both have the same `Robin_mini.bin`; only `robin_mini_config.txt` differs (motor and extruder directions), so pick the right one and keep a hand on the power switch at the first homing.

## 編譯

用 PlatformIO：

```sh
pio run -e flsun_hispeedv1
# 產出 .pio/build/flsun_hispeedv1/Robin_mini.bin
```

- Flash 上限是 491,520 bytes（512 KB 扣掉 bootloader 的 28 KB），v3.4.3 用了約 486 KB（上限約 491 KB，幾乎滿了）。看 bin 檔的大小就好，pio 顯示的百分比不準。
- 中文字型是 `qqs_tools/gen_assets.py` 從原始碼裡實際用到的字產生的，有加新字的話要重新產生。

## 程式碼來源

| 部分 | 來源 |
|---|---|
| Marlin 核心 | [Marlin](https://github.com/MarlinFirmware/Marlin) 2.1.2.1 |
| MKS Wi-Fi、SDIO、FatFs | [Sergey1560/Marlin_FB4S](https://github.com/Sergey1560/Marlin_FB4S) 的 `FB4S_WIFI` 分支（`99d168a`，原本的說明在 [`README_FB4S.md`](README_FB4S.md)） |
| QQ-S Pro 機器設定 | Marlin 官方 Configurations 的 `delta/FLSUN/QQS-Pro` 範例 |
| Smooth Linear Advance | 上游 Marlin bugfix-2.1.x（dbuezas），經 BIQU B1 版本移植 |
| 中文介面、工具、ESP 燒錄、各種修正 | George＋Claude |

這個 repo 的第一個 commit 是 FB4S 當時的原始碼（沒有帶上游的歷史紀錄），之後的 commit 才是 QQ-S Pro 的修改。

## 授權

GPL-3.0，跟 Marlin 一樣，見 [`LICENSE`](LICENSE)。
