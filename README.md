# FLSUN QQ-S Pro 自製 Marlin 韌體

給 **FLSUN QQ-S Pro**（Delta，HiSpeed 主板，STM32F103VE）用的 Marlin 2.1.2.1 韌體，觸控介面有中文和英文，原廠的 MKS Wi-Fi 模組也可以照常使用。

目前版本 **v3.2.36**。各版本跟 commit 的對照請看 [`VERSIONS.md`](VERSIONS.md)。

> ⚠️ 這是個人改機用的韌體，只在一台機器上用過。預設是 **BMG 擠出機**（E 反向、415 步/mm），原廠擠出機請刷完到「設定 → 機器參數 → 擠出機」改成原廠 367、方向調整後存檔。刷之前先用 `M503` 把原本的設定記下來。

## 支援的硬體

**只支援下面這種組合**，其他版本請不要刷：

| 項目 | 支援 |
|---|---|
| 主板 | FLSUN **HiSpeed V1.0**（STM32F103VE，MKS Robin mini 系） |
| 馬達驅動 | **插拔式 TMC220x 模組**（TMC2208 或 TMC2209），standalone 模式（韌體設定為 `TMC2208_STANDALONE`，2208／2209 在 standalone 下方向和時序相同） |
| Wi-Fi | 主板上的 **MKS Wi-Fi 模組**（ESP8266）。測試機有裝；沒裝模組的情況沒有測過 |
| 螢幕 | 原廠 320×240 觸控螢幕 |

- **A4988 驅動的版本不能用**：A4988 跟 TMC 的馬達方向相反，刷了這個韌體按歸零時滑車會往下衝、撞到熱床。之後可能另外出 A4988 版。
- 不確定是哪一種的話，打開底蓋看主板上的驅動模組：要是四個可以拔下來的 TMC220x（2208／2209）模組才是這個版本。

**Supported hardware (English)**: FLSUN QQ-S Pro with the **HiSpeed V1.0** board, **socketed TMC220x drivers** (TMC2208 or TMC2209, standalone) and the **MKS Wi-Fi (ESP8266) module**. Do **not** flash boards with A4988 drivers: their motor directions are reversed and homing would drive the carriages into the bed. Default extruder is a BMG (415 steps/mm, reversed); stock extruder users set 367 steps/mm and the direction under Settings → Machine → Extruder. The UI language can be switched to English (asked on first boot, or Settings → Features).

## 功能

- **中文／英文觸控介面**（`Marlin/src/lcd/tft/qqs/`）：主畫面、檔案瀏覽（新的檔案排在前面）、列印畫面，還有動畫（圖是自己畫的）。第一次開機會問語言，之後在「功能開關」切換
- **擠出機設定頁**：每 mm 步數（原廠 367／BMG 415 一鍵帶入）、方向、擠出 10／100 mm 測試
- **校準工具**：手動 Delta 校準、Z 偏移、限位開關一致性測試、PID 調校（結束時在畫面中間問要不要存）、Bowden 管長校正
- **磁吸探頭工具**：探頭高度、重複性、G33 Delta 自動校準、G29 網格、一鍵完成全部
  - 裝上探頭後先做「探頭閘門」：在中心量 5 次。範圍 ≤ 0.02 mm 直接繼續，0.02～0.04 mm 先問要不要繼續，超過 0.04 mm 就歸零並提示重新安裝
  - 噴嘴降到 50 °C 以下才能用，用的時候不准加熱噴嘴
- **歸零跟原廠一樣**：三塔一起快速上升，三塔一起退開，再慢速碰一次，最後往下 2 mm 放開開關
- **Wi-Fi**（MKS ESP8266 模組）：
  - 切片軟體上傳後直接開印
  - 在印表機上掃描網路、輸入密碼、開熱點
  - 從印表機備份或刷寫 ESP8266 的韌體（不需要 USB 轉序列）
  - 搭配 [qqsp-mks-wifi](https://github.com/Georgeeee6yt/qqsp-mks-wifi) 的網頁，可以看列印狀態、從網頁選 SD 卡的檔案來印（中文長檔名也行），列印中可以暫停、繼續、停止
- **Smooth Linear Advance**（從上游 Marlin 移植，加上 S 曲線支援），預設 K = 0
- `M2011` 效能量測（步進中斷、planner 的 CPU 用量）
- Marlin 原本的選單已經整個拿掉，換成這套介面

## 刷韌體

下載：[Releases](https://github.com/Georgeeee6yt/qqsp-marlin/releases)（目前都是測試版 Pre-release，歡迎回報）。

| 版本 | 介面 | 適合 |
|---|---|---|
| **v3.2.33** | 中文／English | 建議用這版。有擠出機設定頁，原廠擠出機可以在機器上改（v3.2.30 的擠出機頁問題已修） |
| v3.2.28 | 只有中文 | 英文化之前的版本。**擠出機方向寫死成 BMG**，原廠擠出機會倒著擠，不建議 |

### 刷機順序

**0. 刷之前**
- 確認硬體符合上面「支援的硬體」（HiSpeed V1.0＋插拔式 TMC220x＋MKS Wi-Fi 模組）。
- 想留原廠設定的話，用 USB 連電腦（Pronterface 等）送 `M503`，把輸出存起來。
- 準備一張 SD 卡（FAT32）。原廠韌體的 `Robin_mini.bin` 也留一份，要刷回去時用。

**1. 主板韌體**
1. 把 Release 裡的 `Robin_mini.bin` 放到 SD 卡根目錄（檔名不能改）。
2. 關機插卡，開機。開機程式會自動更新，等它進到主畫面。
3. 出現「EEPROM 資料不符」→ 按「存成預設」。
4. 選語言（中文／English）。

**2. 刷完一定要做（列印之前）**
1. **擠出機**：設定 → 機器參數 → 擠出機。預設是 BMG（415 步、方向相反）；原廠擠出機按「原廠 367」，再退料、取下 PTFE 管，按「擠出 10 mm」確認料往外走，反了就按「相反」，最後存檔。
2. **手動校準**：設定 → 手動校準，用影印紙做一次。**預設的高度和塔柱偏移是開發者那台機器的值**，不校準直接印，噴嘴可能壓到熱床。
3. PID：設定 → PID 調整，噴頭、熱床各跑一次並存檔。
4. 第一次列印用小東西，盯著第一層。

**3. Wi-Fi 模組（選用）**

模組韌體和網頁在 [qqsp-mks-wifi 的 Releases](https://github.com/Georgeeee6yt/qqsp-mks-wifi/releases)。主板刷好後，可以直接在印表機上刷模組，不用拆、不用 USB 轉序列：
1. 把 `MksWifi.bin`、`MksWifi_WebView.bin` 放到 SD 卡根目錄。
2. 印表機：設定 → 機器資訊 → Wi-Fi 分頁 → 模組韌體。每個按鈕都要 **3 秒內按兩次**。
3. **先按「備份模組」**：整顆模組存成 SD 卡上的 `ESPBAK.BIN`，刷壞了可以用「寫回備份」救回來。
   ⚠️ 這個備份檔裡有你的 **Wi-Fi 名稱和明文密碼**，不要分享、不要上傳。
4. 「更新韌體」→ 完成後「更新網頁」。過程中不要關機。
5. 在印表機的 Wi-Fi 分頁設定網路，或用瀏覽器打開印表機的 IP（網頁右上角可以切英文）。

**刷回原廠**（⚠️ 步驟是照原始碼和原廠檔案比對整理的，還沒有完整實機驗證，歡迎回報）

1. **Wi-Fi 模組先換回原廠韌體**（只有刷過 qqsp-mks-wifi 的人需要；趁主板還是這個韌體時做）：
   - 下載 Makerbase 官方的 [`MksWifi_CS1.0.4_200227.zip`](https://github.com/makerbase-mks/MKS-WIFI/tree/master/firmware_release)，解出 `MksWifi.bin`（347,664 bytes，SHA-256 開頭 `29b097c7735e8e05`）放到 SD 卡根目錄。
   - Wi-Fi 分頁 → 模組韌體 →「更新韌體」。這個功能是從 ESP8266 晶片內建的燒錄模式寫入，**不需要 `ESPBAK.BIN`，模組韌體壞掉或空白也能刷**；Wi-Fi 設定會保留。
   - 有自己的 `ESPBAK.BIN` 的話，也可以用「寫回備份」還原成你那顆模組原本的樣子。
2. **主板換回原廠**：從 [FLSUN 官方支援頁](https://flsun3d.com/pages/qqs-support) 下載跟驅動相符的原廠包：
   - A4988 驅動：Default Firmware（`QQ-S_ProV2.5.rar`）
   - TMC2208／TMC2209：`4TMC2208_E_Acceleration_300.rar`
   - 兩包的 `Robin_mini.bin` 完全相同，差別只在 `robin_mini_config.txt`（XYZ 馬達方向、擠出機方向、擠出機加速度）。**選錯設定檔，歸零時滑車會往反方向走。**
   - 整包解壓到 SD 卡根目錄（`Robin_mini.bin`、`robin_mini_config.txt`、`mks_font/`、`mks_pic/`，不要多包一層資料夾），開機等它更新完。
   - 第一次歸零時手放在電源開關上，滑車往下走就馬上關機。
3. 原廠韌體開好後，確認 Wi-Fi 能連、能上傳。
- GD32 主控的板子：上面的原廠包是給 STM32 的，GD32 能不能用沒有確認，請先回報。

### Flashing (English)

Download from [Releases](https://github.com/Georgeeee6yt/qqsp-marlin/releases) (pre-releases; reports welcome). Use **v3.2.33** (English UI, extruder page; fixes v3.2.30's extruder test). v3.2.28 is Chinese only and has the BMG extruder direction built in.

1. Check the hardware (HiSpeed V1.0, socketed TMC220x, MKS Wi-Fi module). Optionally save `M503` over USB, and keep the stock `Robin_mini.bin`.
2. Put `Robin_mini.bin` in the SD card root (keep the name), power on and wait for the home screen. On "EEPROM mismatch" tap "Save as Default", then pick the language.
3. **Before printing**: Settings → Machine → Extruder (stock extruder: "Stock 367", test 10 mm with the filament unloaded and the PTFE tube off, flip the direction if needed, Save); **Settings → Manual Cal with a sheet of paper** (the default height and tower offsets are the developer's machine, the nozzle may hit the bed otherwise); PID for hotend and bed.
4. Wi-Fi module (optional): files from [qqsp-mks-wifi Releases](https://github.com/Georgeeee6yt/qqsp-mks-wifi/releases) to the SD root; Settings → Info → Wi-Fi → Module; every button needs two taps within 3 s. **Back Up Module first** (`ESPBAK.BIN`; it holds your Wi-Fi name and password in plain text, do not share it), then Update FW, then Update Web UI.
5. Back to stock (from source and file comparison, not fully tested on hardware yet): first, while this firmware is still on the board, put Makerbase's official [`MksWifi.bin`](https://github.com/makerbase-mks/MKS-WIFI/tree/master/firmware_release) (CS1.0.4_200227, SHA-256 `29b097c7735e8e05…`) on the SD card and use Wi-Fi → Module → Update FW (works through the ESP8266 ROM loader, no backup needed). Then unpack the matching [FLSUN stock package](https://flsun3d.com/pages/qqs-support) to the SD root: Default for A4988, `4TMC2208_E_Acceleration_300` for TMC2208/2209. Both have the same `Robin_mini.bin`; only `robin_mini_config.txt` differs (motor and extruder directions), so pick the right one and keep a hand on the power switch at the first homing.

## 編譯

用 PlatformIO：

```sh
pio run -e flsun_hispeedv1
# 產出 .pio/build/flsun_hispeedv1/Robin_mini.bin
```

- Flash 上限是 491,520 bytes（512 KB 扣掉 bootloader 的 28 KB），v3.2.30 用了約 446 KB。看 bin 檔的大小就好，pio 顯示的百分比不準。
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
