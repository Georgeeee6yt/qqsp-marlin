# FLSUN QQ-S Pro 自製 Marlin 韌體

給 **FLSUN QQ-S Pro**（Delta，HiSpeed 主板）的 Marlin 韌體：中英文觸控介面、原廠 MKS Wi-Fi 模組照常可用，校準、網格、檢測都在螢幕上完成，不用接電腦。

- **目前版本：v3.4.3**　[下載（Releases）](https://github.com/Georgeeee6yt/qqsp-marlin/releases)
- 各版本與 commit 的對照：[`VERSIONS.md`](VERSIONS.md)
- English: see [English quick guide](#english-quick-guide) below.

> ⚠️ **刷之前先看**
> - 原本是為自己的 QQ-S Pro 寫的，後來整理成所有 QQ-S Pro 都能用的版本，不需要改硬體。目前在 TMC 驅動的機器上驗證過，其他配置歡迎回報。
> - 預設是 **BMG 擠出機**（415 步/mm、方向相反）。用原廠擠出機的話，刷完要到「設定 → 機器參數 → 擠出機」改成原廠 367。
> - 預設的高度和塔柱偏移是開發者那台機器的值，**刷完一定要先校準再列印**，不然噴嘴可能壓到熱床。

---

## 功能

**介面**
- 中文／英文觸控介面，第一次開機選語言，之後在「功能開關」切換
- 主畫面、檔案瀏覽（新檔案在前）、列印畫面與動畫；Marlin 原本的選單整個換掉
- G-code 頁：內建終端機，可以過濾 Wi-Fi 模組的背景訊息

**校準與網格**
- **調校精靈**：一步一步帶做限位一致性、PID、Delta 校準與網格、第一層確認；有探頭和紙片兩條路線，新刷的機器開機會問一次
- 手動 Delta 校準（影印紙，13 或 19 點，解出高度、塔柱偏移、半徑、塔角，剩下的誤差自動做成網格）
- 磁吸探頭工具：探頭高度、Delta 自動校準（G33）、建立網格（G29）、一鍵完成；開始前先量 5 次確認探頭裝穩
- **手動網格**：用紙片量 49 點做網格，不需要探頭
- Z 偏移（第一層高度）、Bowden 管長校正、PID 調校

**檢測與診斷**
- 感測器即時狀態、限位開關一致性、探頭一致性（`M48` 也會開啟這個測試）
- **傳動診斷**（需探頭）：比對探頭和紙片在同一批點量到的高度，判斷皮帶、滑車這類傳動有沒有問題；異常時標出可疑的塔和滑車高度區段

**Wi-Fi（原廠 MKS ESP8266 模組）**
- 切片軟體上傳後直接開印
- 在印表機上掃描網路、輸入密碼、開熱點
- 從印表機備份或刷寫模組韌體，不用拆、不用 USB 轉序列
- 搭配 [qqsp-mks-wifi](https://github.com/Georgeeee6yt/qqsp-mks-wifi) 的網頁：看列印狀態、選 SD 卡檔案列印、暫停／繼續／停止

**其他**
- 歸零方式跟原廠一樣（三塔一起上升、慢速再碰一次），開關不穩會指出是哪一塔
- Smooth Linear Advance（含 S 曲線支援），預設 K = 0
- 提示音：存檔、等人操作（到溫、要裝探頭）時會叫

## 支援的硬體

| 項目 | 支援 |
|---|---|
| 主板 | FLSUN **HiSpeed V1.0**（STM32F103VE）。GD32 主控沒有測過 |
| 馬達驅動 | **TMC2208／TMC2209**（standalone）或 **A4988**，第一次開機自動判斷 |
| Wi-Fi | 主板上的 **MKS Wi-Fi 模組**（ESP8266）。沒裝模組的情況沒有測過 |
| 螢幕 | 原廠 320×240 觸控螢幕 |

A4988 和 TMC 的馬達方向相反，所以 Release 裡兩種都有：`Robin_mini.bin`（TMC 版）和 `QQSP_FW/`（`TMC.BIN`、`A4988.BIN`）。第一次開機會做馬達方向測試，三塔往上動 10 mm 就是對的；往下的話會自動換成另一個版本，重開機再確認一次。A4988 版目前測試的人還少，歡迎回報。

## 安裝

**1. 刷之前**
- 確認硬體符合上表。
- 想保留原廠設定的話，用 USB 連電腦（Pronterface 等）送 `M503`，把輸出存起來。
- 準備一張 SD 卡（FAT32），原廠韌體的 `Robin_mini.bin` 也留一份。

**2. 刷主板韌體**
1. 下載 Release 的 zip 解壓，把 `Robin_mini.bin` 和 `QQSP_FW` 資料夾放到 SD 卡根目錄（名稱不能改；舊的 `ROBIN_MINI.CUR` 可以刪掉）。
2. 關機插卡，開機，等它刷完進到主畫面。
3. 出現「EEPROM 資料不符」→ 按「存成預設」。
4. 選語言，照畫面做馬達方向測試。

**3. 列印之前一定要做**

最簡單的方式是直接跑 **設定 → 調校精靈**，它會照順序帶你做完。想自己來的話：
1. **擠出機**：設定 → 機器參數 → 擠出機。原廠擠出機按「原廠 367」，退料、取下 PTFE 管後按「擠出 10 mm」，料要往外走，反了就按「相反」，存檔。
2. **校準**：設定 → 校準 → 手動校準（影印紙），或用探頭的自動校準。
3. **PID**：設定 → PID 調整，噴頭、熱床各跑一次並存檔。
4. 第一次列印用小東西，盯著第一層。

**4. Wi-Fi 模組（選用）**

模組韌體和網頁在 [qqsp-mks-wifi 的 Releases](https://github.com/Georgeeee6yt/qqsp-mks-wifi/releases)。
1. 把 `MksWifi.bin`、`MksWifi_WebView.bin` 放到 SD 卡根目錄。
2. 設定 → Wi-Fi → 模組韌體。每個按鈕都要 **3 秒內按兩次**。
3. **先按「備份模組」**，存成 SD 卡上的 `ESPBAK.BIN`，刷壞了可以用「寫回模組」救回來。
   ⚠️ 備份檔裡有你的 **Wi-Fi 名稱和明文密碼**，不要分享、不要上傳。
4. 「更新模組」，完成後「更新網頁」。過程中不要關機。
5. 在印表機的 Wi-Fi 頁設定網路，或用瀏覽器打開印表機的 IP。

## 刷回原廠

⚠️ 步驟是照原始碼和原廠檔案比對整理的，還沒有完整實機驗證，歡迎回報。

1. **Wi-Fi 模組先換回原廠韌體**（只有刷過 qqsp-mks-wifi 的人需要；趁主板還是這個韌體時做）：
   - 下載 Makerbase 官方的 [`MksWifi_CS1.0.4_200227.zip`](https://github.com/makerbase-mks/MKS-WIFI/tree/master/firmware_release)，解出 `MksWifi.bin`（347,664 bytes，SHA-256 開頭 `29b097c7735e8e05`）放到 SD 卡根目錄。
   - 設定 → Wi-Fi → 模組韌體 →「更新模組」。這個功能走 ESP8266 晶片內建的燒錄模式，**不需要 `ESPBAK.BIN`，模組韌體壞掉也能刷**；Wi-Fi 設定會保留。有自己的 `ESPBAK.BIN` 也可以用「寫回模組」還原。
2. **主板換回原廠**：從 [FLSUN 官方支援頁](https://flsun3d.com/pages/qqs-support) 下載跟驅動相符的原廠包：
   - A4988：Default Firmware（`QQ-S_ProV2.5.rar`）
   - TMC2208／TMC2209：`4TMC2208_E_Acceleration_300.rar`
   - 兩包的 `Robin_mini.bin` 相同，只差在 `robin_mini_config.txt`（馬達和擠出機方向）。**選錯的話，歸零時滑車會往反方向走。**
   - 整包解壓到 SD 卡根目錄（不要多包一層資料夾），開機等它更新完。第一次歸零時手放在電源開關上，滑車往下走就馬上關機。
3. 原廠韌體開好後，確認 Wi-Fi 能連、能上傳。

---

## English quick guide

Custom Marlin firmware for the **FLSUN QQ-S Pro** (HiSpeed V1.0 board): Chinese/English touch UI, the stock MKS Wi-Fi module keeps working, and calibration, mesh and checks are all done on the screen.

**Features**: tuning wizard (endstops, PID, delta calibration and mesh with probe or paper, first layer); manual delta calibration with paper; magnetic-probe tools (probe height, G33, G29, one-tap); manual 49-point paper mesh without a probe; endstop and probe consistency checks (`M48` opens the latter); **drive check** (probe vs paper heights at the same points to find belt/carriage problems per tower); Wi-Fi upload-and-print, network setup and module flashing from the printer; Smooth Linear Advance.

**Hardware**: HiSpeed V1.0 (STM32F103VE; GD32 untested), TMC2208/2209 standalone or A4988 (detected on first boot by a motor direction test), MKS Wi-Fi (ESP8266) module, stock 320×240 touch screen.

**Install**
1. Optionally save `M503` over USB and keep the stock `Robin_mini.bin`.
2. Unzip the [release](https://github.com/Georgeeee6yt/qqsp-marlin/releases) and put `Robin_mini.bin` and the `QQSP_FW` folder in the SD card root. Power on, wait for the home screen, tap "Save as Default" on "EEPROM mismatch", pick the language and follow the motor direction test.
3. **Before printing**: run Settings → Wizard, or set the extruder (default is a BMG at 415 steps/mm; stock extruder: Settings → Machine → Extruder → "Stock 367"), calibrate (the defaults are the developer's machine; the nozzle may hit the bed otherwise) and run PID.
4. Wi-Fi module (optional): files from [qqsp-mks-wifi Releases](https://github.com/Georgeeee6yt/qqsp-mks-wifi/releases) to the SD root; Settings → Wi-Fi → Module; every button needs two taps within 3 s. **Back Up Module first** (`ESPBAK.BIN` holds your Wi-Fi name and password in plain text, do not share it), then Update Module, then Update Web UI.
5. Back to stock (not fully tested yet): while this firmware is still on the board, flash Makerbase's official [`MksWifi.bin`](https://github.com/makerbase-mks/MKS-WIFI/tree/master/firmware_release) (CS1.0.4_200227) with Update Module; then unpack the matching [FLSUN stock package](https://flsun3d.com/pages/qqs-support) to the SD root (Default for A4988, `4TMC2208_E_Acceleration_300` for TMC). Only `robin_mini_config.txt` differs between them; pick the right one and keep a hand on the power switch at the first homing.

---

## 開發者資訊

**編譯**（PlatformIO）

```sh
pio run -e flsun_hispeedv1
# 產出 .pio/build/flsun_hispeedv1/Robin_mini.bin
```

- Flash 上限 491,520 bytes（512 KB 扣掉 bootloader 28 KB 和 EEPROM 4 KB），v3.4.3 用了約 486 KB，幾乎滿了。看 bin 檔大小就好，pio 顯示的百分比不準。
- 中文字型由 `qqs_tools/gen_assets.py` 從原始碼實際用到的字產生，加了新字要重新產生。
- `M2011`：效能量測（步進中斷、planner 的 CPU 用量）。

**程式碼來源**

| 部分 | 來源 |
|---|---|
| Marlin 核心 | [Marlin](https://github.com/MarlinFirmware/Marlin) 2.1.2.1 |
| MKS Wi-Fi、SDIO、FatFs | [Sergey1560/Marlin_FB4S](https://github.com/Sergey1560/Marlin_FB4S) 的 `FB4S_WIFI` 分支（`99d168a`，原說明在 [`README_FB4S.md`](README_FB4S.md)） |
| QQ-S Pro 機器設定 | Marlin 官方 Configurations 的 `delta/FLSUN/QQS-Pro` 範例 |
| Smooth Linear Advance | 上游 Marlin bugfix-2.1.x（dbuezas），經 BIQU B1 版本移植 |
| 中文介面、工具、ESP 燒錄、各種修正 | George＋Claude |

這個 repo 的第一個 commit 是 FB4S 當時的原始碼（沒有帶上游的歷史紀錄），之後的 commit 才是 QQ-S Pro 的修改。

**授權**：GPL-3.0，跟 Marlin 一樣，見 [`LICENSE`](LICENSE)。
