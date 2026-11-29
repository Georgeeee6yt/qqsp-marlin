# QQ-S Pro Smooth LA — v3.2.22.g 研究版交接報告

**日期：2026-11-28｜審查者：ChatGPT（GPT-6.2）｜狀態：核心編譯與主機測試完成；整機編譯及實機驗證未完成。**

## 0. 摘要與交付範圍

以使用者提供的 `qqsp-marlin-main.zip` 為唯一基準，不使用先前網頁上看到的 commit 代替本次原始碼。ZIP 註解所載 commit 為 `cd6b0ca5f7d5c814a50209d548aec71824c23242`，內部版本字串為 `v3.2.22`（VERSIONS.md 最近正式條目仍指向 d19c29e）。原 ZIP SHA256：`9f1c59988b2b48acc69a04baa2ab7653dbb12c6bc5cb53299caddb852cac95b6`。

本版改名 `v3.2.22.g`，保留原機型設定、K/J/B/U/R/A/V 調校範圍、Position Tracking、S-Curve、UI、Wi-Fi、熱保護及硬體定義。只改 Smooth LA 的雙前瞻、運算邊界、E 排程及停止／同步路徑。無 GitHub 寫入、無實機操作。完整專案內另有可套用的 `qqs_tools/sla/g_review/firmware_changes.patch` 和測試腳本、原始記錄。

**結論：建議 Claude 以本版為 review candidate，而不是直接發布或刷機。** 100,000 組固定 Planner 快照的前瞻輸出逐項一致；Planner 查詢數減少 35.67%；正常模擬的 8 組 E 速率序列以及一組帶負 E 的回抽／回補序列雜湊相同；原版可重現的乘法溢位在 .g 指定測例消失；原版零速仍保留已排程 E 脈衝，.g 已取消。M400/M84/M410 的完整整機呼叫鏈尚未動態驗證。

## 1. 編譯與測試環境

| 環境 | 原版 | .g | 含義 |
|---|---|---|---|
| `python -m platformio run -e flsun_hispeedv1` | 阻塞 | 阻塞 | Python 無 platformio；無 ARM GCC 套件及 PlatformIO framework，registry DNS 無法解析 |
| 原專案 Python 模擬器（未修改） | 45 組執行 | 同一份模擬器原樣保留 | 重新執行結果與原本保存的 run_qqs_output.txt 完全相同，不是新韌體的整機測試 |
| GCC 14.2 C++17、-O2、UBSan | 編譯成功 | 編譯成功 | 從實際 stepper.cpp 擷取函式，用 mock Planner/HAL 和 portable Bézier 進行動態比較 |
| Clang 17 Cortex-M3 `-mthumb -Os` | 物件檔編譯成功 | 物件檔編譯成功 | 同一批核心函式含原 ARM Bézier asm；stub 介面、未 link、不可刷機 |

Python 3.13.5；固定隨機種子 613。不是 MCU cycle-accurate 模擬。無 SD、Wi-Fi、TFT、真實 Delta IK、G-code parser、ISR 競爭或真實馬達模型。

原專案 README 的正確目標是 `flsun_hispeedv1`（platformio.ini 預設 env 仍為原版的 mks_robin_nano_v1v2，未擅自修改）。此次無法得到 `Robin_mini.bin`、完整 `firmware.elf`、MAP、整機 Flash/RAM 數據；沒有交付任何假造 BIN。

### 1.1 ARM 物件檔的尺寸比較（Bytes）

| 指標 | 原版 | .g | 差異 |
|---|---:|---:|---:|
| 核心抽取物件 `.text` | 1,618 | 2,036 | +418 |
| `.ARM.exidx` | 56 | 64 | +8 |
| 新增狀態 `sla_settling` | 0 | 1 | +1 B（靜態物件符號大小） |

這些是 Clang 編譯隔離核心函式的實測結果，不是 STM32 最終韌體大小增量；GCC、LTO、實際 HAL、對齊、其他呼叫點、linker GC 和 stack 可能改變實際 Flash/RAM。原版與 .g 物件均引用 `__aeabi_uldivmod`，未發現因本次修改而新增的未解析 helper 名稱。不要用物件大小推算 ISR 執行時間。GCC 主機含 sanitizer 的完整 harness 尺寸另附紀錄，但不具 MCU 容量比較意義。

## 2. 修改清單

### G01 — 合併 B/U 雙 Lookahead（效能，不改正常輸出）

檔案：`Marlin/src/module/stepper.cpp`, `stepper.h`。

原本每次 1 kHz Smooth LA 更新最多兩次 `smooth_lin_adv_lookahead()`，各自從 Planner tail 掃描。改成單一掃描，將 B/U 時間排序，以 `sla_rate_in_block()` 保留原先三個運動相位的計算。兩個 horizon 都越過一個 Block 時只算一次區段總時間；B=U 時只算一個速率。仍取兩者較小值；任何需走訪且正在 recalculate 的 Block 仍回傳 false，保留上一個 raw target。sync block 仍略過；越過 queue tail 仍視為零。總時間使用 64-bit 防止時間相加 wrap。

不增加新的 Planner buffer；不改 B/U、S-Curve、K/J 的數學語義。減少 Block lookup 並不直接等於減少同百分比 CPU time，仍須 M2011 / DWT 實測。

### G02 — 防止 Q8 壓力微分乘法 overflow

檔案：`stepper.cpp`，Position Tracking 分支。

原版 `((p_q8 - sla_last_target) * 1000 + 128) >> 8` 的中間值為 int32，超過約 8388 whole E steps/tick 會出現 signed overflow。修改為在相減前提升到 int64，再乘及右移。位置差 Q8、correction 及總速率加法使用 64-bit；窄化前將速率限制在原有 ±40000 steps/s，再執行原有 A/V 限制。此提前全域限速在前一 rate 已位於 ±40000 內、A 為正時與原先最後限速等效。保留原來的有符號捨入方式。濾波器差值先 widening 再做原 Q30 乘法。

**範圍**：修正上述已重現的微分／位置差／總速率路徑，不代表所有極端參數已免溢位。raw pressure ×256、J drop×alpha、extra/cap、float-to-int 常數換算、兩個累積位置計數器本身的 int32 overflow 仍應審核。尤其 K 極小且 J 大時 `int32_t((rk/kf-1)*256)` 在 clamp 前有潛在 float-to-int 越界。建議另作 bounded-input 測試，不在此次最小控制模型修改中順帶改限制。

### G03 — E 零速取消排程及更新計時

檔案：`stepper.cpp`，`set_la_interval()`、`Stepper::isr()`。

當 E rate=0 同時設 `la_interval` 及 `nextAdvanceISR` 為 `LA_ADV_NEVER`。1 kHz 更新後、選擇下一 timer deadline 之前，套用縮短的 interval，避免等待不必要的下一次 scheduler iteration。保留原本更慢的非零 rate 不強制延長現有 deadline 的行為。方向反轉及 pulse phase 相同時刻的 ordering 仍待硬體邏輯分析儀驗證；已發出的脈衝不能回收。

### G04 — Normal drain（M400/M84/M900 等同步）

檔案：`stepper.cpp`, `stepper.h`, `planner.cpp`。

新增 ISR 發布的 `volatile bool sla_settling`（只在 Position Tracking 模式）。`discard_current_block()` 在最後 Block 釋放前先設 true，避免主迴圈短暫看見空 Planner 而提前返回。每次 LA update 在 current_block、任一 filter stage 仍變動或實際命令 E rate 非零時維持 true。所有條件停止後清除。`Planner::busy()` 加入此狀態；`finish_and_disable()` 改用 `synchronize()`。

**刻意不要求 `sla_extra_q8==0` 或 pressure==0**：J 的額外釋壓可在 idle/travel 持續保留，否則 M400 可能永久等待。死區內的亞步誤差允許存在，不能聲稱「任何情況零步誤差」。本版沒有額外設置 drain timeout；若整機被 freeze/suspend、低速 timer 不前進、馬達停用或發生持續 hunting，需確認 `synchronize()` 不會卡死。也要驗證 M900 在模型調校塔中增加正常等待的影響。

### G05 — Quick Stop 清除殘留 LA

檔案：`stepper.cpp`, `planner.cpp`。

在 Smooth LA 下，timer ISR 開始時若 abort flag 已設，先消費 abort，再執行 shaping / E pulse。abort 分支呼叫原本已有 `smooth_lin_adv_reset()`，清濾波、計數器、raw target、額外釋壓及排程，避免把中止誤當正常 Block 結束。`Planner::quick_stop()` 先發布 abort 再 wake ISR。此分支在 endstop 事件也可能走到，QQS 探針／歸零需回歸測試。這是 ISR 入口的候選修正；沒有聲稱可取消已在同一 ISR 中發出的 pulse、完全消除 interrupt race 或保證急停的時間上限。

### G06 — 版本標記

`Marlin/Configuration.h` 版本 `v3.2.22.g`；README 明記 research only。無新中文字型需求（版本後綴為 ASCII）。原版 VERSIONS.md 的正式發行紀錄未改。

## 3. 動態測試結果

### 3.1 100,000 組固定 Planner 快照：原版 vs .g

每個快照 0–31 Blocks，隨機 phase duration、rate、E ratio、use_advance_lead、sync、recalculate；四分之一 B=U，其餘兩 horizon 隨機。比較實際抽取的函式，每組保存有效速率或 invalid sentinel，合計 400,000 bytes，逐位元組比對一致，不只比對雜湊。

| 指標 | 原版 | .g |
|---|---:|---:|
| 有效結果 | 70,043 | 70,043 |
| 持有上一目標（false） | 29,957 | 29,957 |
| 結果完全相符 | — | 100,000 / 100,000 |
| get_future_block() 呼叫 | 1,345,178 | 865,322 |
| 查詢減少 | — | 479,856（35.67%） |

結果 SHA256 `0b235d02152b4f788514d38afdeba8210a0073077dbda19ecfb8e1656c0cf007`。不代表能覆蓋所有同步競爭；測試中的快照不在 ISR 運行中異動。

### 3.2 8 組 1 kHz 控制迴路測試

直接呼叫抽取的 `smooth_lin_adv_isr()`，以 mock nominal 與 emitted pulse accumulator 注入 E 位置，不是實際 timer/Bresenham。K=.6、B=.01、U=.06、E415、J={0,1.2}、A={1000,5000}、V={0,25}，1 秒合成固定擠出後停止，再跑 3 秒。此為合成突停場景，並非正常列印直線的 decel 軌跡；tail 數據不應套用到真實燈罩。

| J | A | V | 最終 tracking error（原版＝.g，step） | tail（原版＝.g，step） | .g drain flag 清除（ms） |
|---:|---:|---:|---:|---:|---:|
| 0 | 1000 | 0 | -1.000 | -1202 | 224 |
| 0 | 1000 | 25 | +1.000 | -1199 | 224 |
| 0 | 5000 | 0 | -1.000 | -1201 | 224 |
| 0 | 5000 | 25 | +1.000 | -1199 | 224 |
| 1.2 | 1000 | 0 | +1.000 | -2391 | 385 |
| 1.2 | 1000 | 25 | +1.000 | -2390 | 343 |
| 1.2 | 5000 | 0 | -1.000 | -2392 | 234 |
| 1.2 | 5000 | 25 | +1.000 | -2390 | 338 |

8 組每組 4000 個 rate 的雜湊皆一致，最終 rate=0，.g drain flag 全部清除。tracking error 定義為 emitted−nominal−最後 smoothed pressure；J 留下的正常釋壓偏移不計入誤差。原版沒有 drain flag，不能宣稱它實際 M400 提前多少 ms。

額外一組 signed E 回抽／空走／prime／再次擠出測試：K=.6、J=1.2、A1000、V25，原版與 .g 的 rate hash 均為 `1a0eef4bf80a809d`；nominal 2000、emitted 1213、壓力目標 −787.938 steps、相對目標誤差 +0.9375 step、最後 rate 0。證明該合成測例未改變原演算法；不是說實際列印一定應退 787 steps。

### 3.3 邊界與排程

| 測例 | 原版 | .g |
|---|---|---|
| B=U=0、raw target=10000 steps、K1、A20000、J0 | UBSan: `2560000 * 1000` signed overflow，exit 1 | exit 0，rate=8300 steps/s（受 A 限制） |
| 已排程 `nextAdvanceISR=5`、命令 E rate=0 | 仍為 5 | 4294967295（LA_ADV_NEVER） |
| `smooth_lin_adv_reset()` | 清排程、rate、位置計數器 | 同樣通過，另清 drain flag |
| 31 Blocks×1 ms、B10 ms、U60 ms | 前瞻結果 0 | 同為 0，刻意未改策略 |

## 4. 有限 Planner 是下一輪真正的研究重點（尚未修改）

原 Python 模擬器一次把所有 blocks 放入 queue，因此不能把模擬器中長前瞻的結果直接用於 MCU。實機 32 slots，最大通常 31 usable；大量 0.1mm/100mm/s 小段，近似只提供 31ms horizon。U60ms 已超出，B/U min 可能因此跌到 0。上面 31×1ms 的 C++ fixture 直接確認原版與 .g 同樣回傳 0。

這是**有明確成因的限制**，但無法只看 queue tail 就區分真實文件結束、規劃器刻意停下來、正常短 Block 連續生產、或 CPU 飢餓。不能盲目把零替換成上一個 rate，否則真正的停車、travel 或回抽可能被延後釋壓。此次 .g 不更改該語義，避免干擾已成熟的 LA 控制模型。

下一輪建議：先記錄 near/far horizon 所見時間、queue visits、recalc hold、tail miss；增加受控的 dynamic producer 模型（真實 block ring、recalc、Delta 分段和 G-code 餵入）；比較 (a) 原始 tail=0；(b) 飢餓時 hold；(c) adaptive horizon 或受限 extrapolation。保證終點/停車/回抽與 starvation 可分辨後，再考慮上機。用 M2011 量測 `SLA ISR`、planner/IK、低水位、耗盡次數；inclusive time 不得當成 exclusive time 相加。

## 5. Claude 接手時的驗收順序

1. 以原始 ZIP 和 .g 的相同工具鏈、相同 EEPROM 設定及 target 分別乾淨編譯。記錄 compiler/framework 版本、BIN bytes、ELF section size、MAP、RAM（data+bss）及 stack watermark。README 指定的 Flash 限額 491,520 bytes。先確認修改沒有使其他配置的條件編譯失效；本次只針對 QQS 的 S-Curve + Position Tracking + Release Gain。
2. 逐段 review `G04/G05`。確認 `Planner::busy()` 新條件不造成 `idle()`、UI、pause、heater 或 `set_position` 重入／無限等待。尤其 freeze/suspend/driver disable、G92 E0 sync block、M900、M400、M84、M410、endstop、G28/G29/G33。確認 abort flag 跨 ISR / main 可見性和 pending scheduling 順序；若有問題優先撤回 G04/G05，而非改寫 LA 模型。
3. 先在安全台架（無加熱負載、可立即斷電、動作區無障礙）比較 E STEP/DIR 訊號與 position/abort，檢查零速、正負速度切換、跨 block、急停及 idle。再驗證實機探針／歸零及原有熱保護。不要直接拿 7 小時任務做第一次測試。
4. 使用原有 `qqs_tools/sla/make_la_tests.py` 產生校正資料，在相同材料、E steps、溫度與參數下做短線、90° corner、密集曲線、回抽測試。比較 LA 關／開及原版／.g；記錄 M2011，特別是 1 kHz SLA ISR 的 max time，而不是只用平均值。若 CPU 時間增加，先分析 wide math 與 `sla_rate_in_block()` 是否被 inline。之後才進長時間列印。
5. 不要把 Input Shaping、Wi-Fi、GD32、SPI Flash 變更混進此次驗收。Input Shaping 應等 E sync 和三塔排程獨立設計完成再併入。

## 6. 重現方式與交付檔案

從本研究版根目錄：

```sh
# 原專案 Python 回歸（未修改）
cd qqs_tools/sla
python run_qqs.py > /tmp/sla_45.txt
diff -u run_qqs_output.txt /tmp/sla_45.txt
cd ../..

# 實際 source extraction + host C++/UBSan
python qqs_tools/sla/g_review/run_host.py /path/to/qqsp-marlin-main.zip

# ARM 核心物件比較（需要 clang++ / size / readelf / nm）
python qqs_tools/sla/g_review/run_arm.py /path/to/qqsp-marlin-main.zip

# 正式 build：本環境缺依賴，請在現有 Claude 編譯環境執行
pio run -e flsun_hispeedv1 -t clean
pio run -e flsun_hispeedv1
```

原版也執行相同正式 build，分開保存兩份 `.pio/build/flsun_hispeedv1/`，用 `arm-none-eabi-size -A firmware.elf` 和實際 `Robin_mini.bin` bytes 做比較。

- `qqs_tools/sla/g_review/host.cpp`：可重現 mock harness。
- `run_host.py`：從指定原 ZIP 及當前 source 擷取、編譯、測試；原版 overflow 測試預期 failure，其他須成功，並自動 assert vectors / hashes 相同。
- `run_arm.py`：隔離核心的 Cortex-M3 物件編譯，含原 ARM Bézier asm，無法連結成韌體。
- `results/`：兩版 compile logs、測試輸出、section / symbol / unresolved helper 資料、逐項比對結果、正式 build 阻塞紀錄。
- `firmware_changes.patch`：原始 ZIP 到 .g 的 source 差異（不包含新增測試檔），可在乾淨原版根目錄 `git apply --check` 後使用。

**最後提醒：這是候選研究版，不是正式穩定版。** 本次能直接重現的核心數值問題已修正指定測例；單次掃描保持本次所有測例行為。整機 timer 排程、硬體安全、完整編譯與實際效能仍待驗證。原有 Smooth LA 的數學模型與熟成參數不應因這份報告而全部推翻。
