# QQ-S Pro Marlin 韌體 — 版本對照

各版對應的 commit 列在這裡（有些版本有建 Release 標籤，大部分沒有）。

| 版本 | commit | 說明 |
|---|---|---|
| v3.4.8（測試） | [`b35aafe`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/b35aafea6c9c9b40f974f9e870eb1cf7c8522ba3) | 切片軟體「上傳後列印」會自動跳到列印畫面（之前停在移動、進退料等頁面）；網頁可以從移動、進退料、設定頁開印 |
| v3.4.7 | [`77b38b7`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/77b38b7a4b9746a96539795c2486ce052de34320) | 瘦身約 18 KB；刪除 G-code 檔（印表機、網頁）；上傳前檢查 SD 卡空間、滿了會說明；上傳中斷電不再吃掉大塊 SD 空間；校準等人操作時不再自動鬆馬達；修正暫停停靠後噴頭還會凌空跑完最多 16 行動作、繼續後那幾行沒印到（v3.1 起就有）；GPT 審查 R4～R6 修正。網頁功能需模組 QQS1.12_261223e（Release） |
| v3.4.6（測試） | [`41b8b3e`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/41b8b3ee76c420c8572382d26b8e9d095a38a7fb) | Wi-Fi 上傳：主板確認存好才算成功、忙碌時拒收、斷線不留半成品（需模組 QQS1.12_261223c）；GPT 審查 R1～R3 修正：暫停續印、停靠高度、精靈存檔確認、傳動診斷、進退料長度 |
| v3.4.5 | [`2bedabd`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/2bedabd003715ea72c9cc8ddd4d42b6e8e67c6bc) | 預熱後 Wi-Fi 傳檔誤報 THERMAL RUNAWAY 修正；4 Mbps 傳檔（需模組 QQS1.12）；暫停換料；檔案清單新的在前；系統頁 RAM／重開原因（Release） |
| v3.4.4 | [`a1acbec`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/a1acbece32099493b5099eeea7b1632253920cee) | 歸零或移動中按「列印」會重新掛載 SD 卡導致重啟：改成顯示忙碌（Release） |
| v3.4.3 | [`5759ae7`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/5759ae7649f1b706de47dbe1bbbbe33d24900403) | 手動網格前清掉傳動診斷旗標（之前可能只量 25 點）（Release） |
| v3.4.2 | [`d9e66bd`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/d9e66bd65155d815291078e6bd5c8722b334ef89) | 精靈 A 路線：裝探頭提示與等待恢復 |
| v3.4.1 | [`3ffaad2`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/3ffaad2a6e5ded3cafe79c3df1ee08e987cc3a0f) | 精靈：噴嘴燙時探頭高度頁直接開並降溫 |
| v3.4.0 | [`eca1749`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/eca1749623369a5a8443496c525e92e74251d0e2) | 傳動診斷；M48 改接探頭一致性 |
| v3.3.3 | [`c46d111`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/c46d111a68c40caee5d7bf3dab18f0c4ae7c8432) | 校準模式關軟限位（Z0 以下不再先回 Z0）；精靈 PID 直接開始 |
| v3.3.2 | [`c61364d`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/c61364d8bc9093f573aafee3893a54d88c57878c) | 嗶聲修正（HAS_BUZZER → HAS_SOUND），500 ms；到溫提示音 |
| v3.3.1 | [`a496e5e`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/a496e5ec3e2476a650886e3ec5d010b4f0dc5f44) | GPT 審查修正：G29 結果判斷、NaN 檢查、粗抓 Z0 絕對座標 |
| v3.3.0 | [`0fbb87e`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/0fbb87e337335dd163e26c81b6ba1f103a44f943) | 調校精靈 |
| v3.2.47 | [`41e6a43`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/41e6a4320a6c8403cf1b8a1af169edcebe2580cc) | Delta 自動校準頁說明重寫；模組韌體按鈕統一叫「模組」；調校精靈魔法杖圖示（Release） |
| v3.2.46 | [`dbc5a89`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/dbc5a894e655328c404815111d1efc0a39733271) | 設定頁重新分組（校準／檢測／韌體／Wi-Fi）；G-code 頁狀態過濾；探頭高度、管長校正說明重寫 |
| v3.2.45 | [`f9d6973`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/f9d6973ad9b4610c2f2a5e3103c2900b5a0c567b) | 探頭工作取消後讀回存檔值；網格頁忙碌時鎖住、存檔回饋；提示改為排查傳動與定位機構 |
| v3.2.44 | [`b6ad2af`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/b6ad2afbd73f5b02df7237d9a3ff00d7aac3ac0f) | 手動網格：紙片量 49 點做網格 |
| v3.2.43 | [`49a0b90`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/49a0b90588689835d0349fe08b6c11bc62e6c6dd) | G29 外圈外推點每次重算（issue #1） |
| v3.2.42 | [`072d957`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/072d957eec3cd2ed4adff98dee26b5bb83c116b4) | 「網格沒開」提醒改在 G28 結束時檢查 |
| v3.2.41 | [`7097649`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/70976497813fd47ff91617d4c53e36e33fbb0a55) | 探頭量測放慢、抬升降低；探頭工作文字畫面不再閃 |
| v3.2.40 | [`28aa012`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/28aa012906411ed8dec495ec52a02d83a01a11d8) | 探頭工具修正（探頭高度從觸發高度往下找、先加熱熱床） |
| v3.2.39 | [`6239396`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/6239396d43f15dda201ad2220a9066a05a94f7d0) | TMC／A4988 雙 bin，開機馬達方向測試自動換版 |
| v3.2.38 | [`7d504a0`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/7d504a07698f3fe80f44b9fcbb15cf4d28c4920d) | G-code 頁 ABC 鍵；網格沒開提醒 |
| v3.2.37 | [`97f0bf9`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/97f0bf9d9c5fa4f9b98238b453e4fa8e6ee3d8f5) | v3.2.37: manual calibration Z buttons follow every tap (latest height sent when the UI slot is free); MarlinUI::update keeps a redraw request that came while drawing was throttled (the calibration page froze after every 0.02 mm move) |
| v3.2.36 | [`e63bc7a`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/e63bc7a3eb4b3d136b75124bff16576c790b4d71) | v3.2.36: no diagnostic lines on the serial port by default (QQS_SERIAL_LOG 0): the 'QQS touch x,y' line on every screen press and 'QQS clip' would flood a host such as Pronterface; v3.2.35 (Z adjust through the planner) unchanged otherwise |
| v3.2.35 | [`df90484`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/df90484f570d393ef533f4ccdc1503cccea68756) | v3.2.35: print-time Z adjust goes through the planner (QQS_ZADJ) instead of Delta babysteps in the temperature ISR, which shut a TMC2208 (standalone, stealthChop) down mid-print; Homing Failed line prints the mask as a number |
| v3.2.34 | [`78a9b29`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/78a9b29a3375fc08bb23dbb27f98b5c8963d3faa) | v3.2.34: homing no longer trusts one read of a switch: pressed = 8 reads over 8 ms; a tower pressed before homing goes 3 mm down off its switch first (still pressed = stuck switch), so every tower takes part in the long climb; Homing Failed names the tower and the reason, and the halt screen shows it with which switches read pressed when homing began; Z offset page fix (M2003 keeps the homed state) |
| v3.2.33 | [`29e11a0`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/29e11a0f115c2e23701737eecf2652df44030781) | v3.2.33: English clips George found on v3.2.32: touch-calibration text box full width ("Tap the cross center (bottom right)" was 270 px in 240), Wi-Fi join/hotspot lines shortened; hotspot note ends with a period now that its second line is gone |
| v3.2.32 | [`2c840ca`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/2c840ca347ad863e0c84a7f8760472107cf6f61f) | v3.2.32: extruder test clean-up runs from sys_poll (any screen), Back during the test stops it and leaves |
| v3.2.31 | [`dfb7684`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/dfb7684f7577577c0b9e343adf3aec0769b90c56) | v3.2.31: GPT review of v3.2.30: extruder test is one E segment buffered directly (100 % flow, no E-mode change, cold extrusion only while buffering, planner E restored, Stop button), all extruder controls wait for it; E DIR pins follow e_flip after M501/M502/load; Save waits for M500's real result; machine-page labels get the row width; language pick after Save as Default is saved; fit2.py uses the exact glyph advances |
| v3.2.30 | [`8b2f519`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/8b2f51999ebc39fea0fe3aa68b873665cb3eb8e7) | v3.2.30: extruder page (Machine → Extruder): steps/mm with stock 367 / BMG 415 and ±10…±0.1, E direction switch kept in EEPROM (qqs_settings.e_flip, NORM/REV_E_DIR read it), dry 10 / 100 mm test with cold extrusion allowed for that move |
| v3.2.29 | [`eb76c12`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/eb76c127e9636434e3e972d59cb426ff1da157db) | release.sh: several commits since the last tag go to the mirror as one |
| v3.2.28 | [`ed51bc0`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/ed51bc0c935edce2bc01a92b9cb3ad989e0eefef) | v3.2.28: calibration saves once the values settle; leftover above 0.05 mm becomes a bilinear mesh (thin-plate spline through the points); leveling off during the paper test, on/off kept across power cycles; result map shows high/low |
| v3.2.27 | [`85b1020`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/85b102084da791b040d1fe12b5678bd65ce6f613) | v3.2.27: manual delta calibration also solves the X/Y tower angles (M665 XYZ), 13 or 19 points incl. r120, result page with a point map; calibration simulator in qqs_tools/calsim |
| v3.2.26 | [`1efa2f9`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/1efa2f90a7097fc6e9552e448efd24e823bba871) | v3.2.26: screen DMA watchdog only aborts a transfer that makes no progress, and only while the module flasher runs (v3.2.25 broke the home screen) |
| v3.2.25 | [`44b1184`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/44b118408811f759c7db7694ce01bb8f4323ed9e) | v3.2.25: homing touches each switch three times and uses the median; flasher screen draws only on an empty TFT queue and a stuck screen DMA is aborted; ESP stub built in; status bar shows the IP again after a module flash |
| v3.2.24 | [`a9f6a02`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/a9f6a02a1e768df972d4afc7169b8185b2181fe0) | v3.2.24: Wi-Fi module flasher records where a write spends its time (59% stall hunt); FAT file times from the module's NTP clock (M2016) |
| v3.2.23 | [`eefa933`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/eefa9335f5254e2f0919d3b40458ca7ebcf150f1) | v3.2.23: Smooth LA fixes from GPT's review (G01-G03, quick_stop order); M2011 lookahead-tail counter |
| v3.2.22 | [`d19c29e`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/d19c29ec508125129657d62d4442ee0558700ff0) | v3.2.22: pause / resume / stop from the Wi-Fi module's web page (M2015) |
| v3.2.21 | [`c99d5d4`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/c99d5d4b45a458c34d8828650fb7730e96f8fa4a) | v3.2.21: wait for the SD card to finish writing before FatFs sync returns and before the card is reset |
| v3.2.20 | [`344defb`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/344defbaa90cc99ca47a6f9cc22e921758b42478) | v3.2.20: Wi-Fi upload gives the heaters back on every exit; kill screen shows the temperatures |
| v3.2.19 | [`7747c1b`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/7747c1b2b7d999e89481943f263d307c64079887) | v3.2.19: ESP flashing sends a block again when it arrived damaged |
| v3.2.18 | [`f5f477c`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/f5f477cc431d72daf0720f48134b9a01779931f2) | v3.2.18: probe gate before every probe job |
| v3.2.17 | [`d18e74a`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/d18e74acd0c6fb2e29bfcee359ebf01bd47d546e) | v3.2.17: probe tools only on a cold nozzle; shorter probe overrun |
| v3.2.16 | [`4ac2c84`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/4ac2c840c098e6f1086db7a536c0a47c850a7ba7) | v3.2.16: homing counts a tower done by its endstop hit flag too |
| v3.2.15 | [`c565dc0`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/c565dc0dfead862a2dcff9f61277160d43fca74e) | v3.2.15: PID asks "save?" in the middle; no flickering back button |
| v3.2.14 | [`6626558`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/66265587d2a907094552d16d8cb5b668337c80fd) | qqs_tools/lfn_test: host test of the UTF-8 long-name reader |
| v3.2.13 | [`914094c`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/914094caec7bedab77d832cab5e45f3e5d66ad35) | v3.2.13: M2012 status lines for the Wi-Fi module's web page |
| v3.2.12 | [`b6c6169`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/b6c6169cc99e351ade83453bd1459f0b5c4f0eda) | v3.2.12: ESP backup resumes after a lost packet; PID forearm |
| v3.2.11 | [`1a67578`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/1a67578926389613cfd8238d4a0cdaf9f20850f4) | v3.2.11: animated probe and PID screens from George's drawings |
| v3.2.10 | [`2b36ed8`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/2b36ed856770d0af387eb0428169a12473b91dd2) | v3.2.10: one go for the magnetic probe (M2007 A): tap the probe, countdown, G33 + G29 with the probe held on |
| v3.2.9 | [`c93ed71`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/c93ed71c939382e03d2d322ea84026ace96ffadc) | v3.2.9: short test G-code names (8.3 friendly on the SD browser) |
| v3.2.8 | [`81b873b`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/81b873bfedee29a86bc71256a04669e42907c2b9) | v3.2.8: wait screen also leaves Marlin's touch calibration alone when opened from settings / long press |
| v3.2.7 | [`64af4ae`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/64af4ae979a8eed12b8f3e42d4516bfd4ae1643a) | v3.2.7: make room: Marlin's own menus and status-screen icons are no longer built (-93.5 KB) |
| v3.2.6 | [`a9a80ba`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/a9a80ba98f6504bbaf29cac7c4fb736f8e0b1ff0) | v3.2.6: back up / restore / flash the MKS Wi-Fi ESP8266 from the printer (no USB-serial adapter) |
| v3.2.5 | [`7c091e3`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/7c091e3b63b3fca4f0a7cdeeb6fb662ea0c35537) | v3.2.5: Wi-Fi setup on the printer: scan + password keyboard, hotspot (AP) mode; parser keeps 0xA5 inside binary packets |
| v3.2.4 | [`a1e564a`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/a1e564aab227c66c204e2a8084986ca80a63d73a) | v3.2.4: Wi-Fi upload: turn the DMA1 clock on; save buttons confirm on the button |
| v3.2.3 | [`5f9f617`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/5f9f61733ae7cec3853c79fb1d1ff3607f952ec9) | v3.2.3: Wi-Fi diagnostics tab (no USB log needed) |
| v3.2.2 | [`3bf4ea4`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/3bf4ea4f792eac051a19ac87fa1a42a24d7ccbcd) | v3.2.2: manual calibration puts the heaters back when it ends |
| v3.2.1 | [`6d54b79`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/6d54b79bddd217eacb49469005b92e6da5011fda) | v3.2.1: G-code terminal, PID autotune page, machine parameters, feature switches |
| v3.2.0 | [`2e9ad9a`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/2e9ad9ae42c174d33ad2847b35b9f2215d839dd9) | v3.2.0: manual delta calibration, Z offset page, end-of-print babystep prompt, sensor page + endstop repeatability |
| v3.1.9 | [`4ceaabf`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/4ceaabf2dc074c093ea1f8108b49f7d69d6c3e94) | v3.1.9: animation ticks redraw only the moving parts |
| v3.1.8 | [`5e4e239`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/5e4e239acf7ea3079ef3f545e5934a72a7d8a57f) | v3.1.8: own file browser + confirm screen, clear on home/printing flip, heat-up pose |
| v3.1.7 | [`00ecce7`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/00ecce7b4ef4116619c1af32c1b51dcc73442e5a) | v3.1.7: printing animation (she paints a flower along a toolpath), new printing layout, M2010 timing |
| v3.1.6 | [`3f2d741`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/3f2d741e2a6cc005abfca62d0230a7f21e3bd2ba) | v3.1.6: Bowden calibration limit 900 -> 1500 mm, EXTRUDE_MAXLENGTH 1600 |
| v3.1.5 | [`d513615`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/d513615069d73c2b9e66503ab08a6748ae55a685) | v3.1.5: Bowden feed as one long move per speed (M410 to cut), touch pressure threshold 40, touch log |
| v3.1.4 | [`418b3e2`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/418b3e2222ef514341b78388d456d259b58ea23d) | v3.1.4: self-review fixes |
| v3.1.3 | [`87d25e2`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/87d25e2ec89372e05cb38afb1092f9fd2a3471c9) | v3.1.3: touch debounce for QQS buttons, Bowden stop can't be doubled into an exit |
| v3.1.2 | [`0bc567c`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/0bc567c76f771fee6b78d3c4883d17b0578d7be8) | v3.1.2: Bowden calibration two-speed feed (30 / 5 mm/s), stop escape hatch |
| v3.1.1 | [`3701ba3`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/3701ba35ba4bf3c4d90e916872f608bad80beefa) | v3.1.1: live screens keep their handler running (temps, position, Bowden feed did not update) |
| v3.1 | [`e4721ae`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/e4721aeaa7556169db6710dadc8cbfa2efccf691) | v3.1: move, filament (+Bowden calibration), QQS pause/park, 12-tile settings page |
| v3.0 | [`20d8df2`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/20d8df27365bbf816adf4d7297933c7b0c37aad2) | v3.0: QQS Traditional Chinese touch UI (home, printing, editors, stop confirm), own boot screen |
| fb4s_base | [`926a986`](https://github.com/Georgeeee6yt/qqsp-marlin/commit/926a98666a5b7b8f54fc5301d2b291679ac9a102) | Base: Sergey1560/Marlin_FB4S, branch FB4S_WIFI @ 99d168acb5e2bb90accc232115b6ee61a7868fc1 |

## 在本機補上標籤

```sh
git tag fb4s_base 926a98666a5b7b8f54fc5301d2b291679ac9a102
git tag v3.0 20d8df27365bbf816adf4d7297933c7b0c37aad2
git tag v3.1 e4721aeaa7556169db6710dadc8cbfa2efccf691
git tag v3.1.1 3701ba35ba4bf3c4d90e916872f608bad80beefa
git tag v3.1.2 0bc567c76f771fee6b78d3c4883d17b0578d7be8
git tag v3.1.3 87d25e2ec89372e05cb38afb1092f9fd2a3471c9
git tag v3.1.4 418b3e2222ef514341b78388d456d259b58ea23d
git tag v3.1.5 d513615069d73c2b9e66503ab08a6748ae55a685
git tag v3.1.6 3f2d741e2a6cc005abfca62d0230a7f21e3bd2ba
git tag v3.1.7 00ecce7b4ef4116619c1af32c1b51dcc73442e5a
git tag v3.1.8 5e4e239acf7ea3079ef3f545e5934a72a7d8a57f
git tag v3.1.9 4ceaabf2dc074c093ea1f8108b49f7d69d6c3e94
git tag v3.2.0 2e9ad9ae42c174d33ad2847b35b9f2215d839dd9
git tag v3.2.1 6d54b79bddd217eacb49469005b92e6da5011fda
git tag v3.2.2 3bf4ea4f792eac051a19ac87fa1a42a24d7ccbcd
git tag v3.2.3 5f9f61733ae7cec3853c79fb1d1ff3607f952ec9
git tag v3.2.4 a1e564aab227c66c204e2a8084986ca80a63d73a
git tag v3.2.5 7c091e3b63b3fca4f0a7cdeeb6fb662ea0c35537
git tag v3.2.6 a9a80ba98f6504bbaf29cac7c4fb736f8e0b1ff0
git tag v3.2.7 64af4ae979a8eed12b8f3e42d4516bfd4ae1643a
git tag v3.2.8 81b873bfedee29a86bc71256a04669e42907c2b9
git tag v3.2.9 c93ed71c939382e03d2d322ea84026ace96ffadc
git tag v3.2.10 2b36ed856770d0af387eb0428169a12473b91dd2
git tag v3.2.11 1a67578926389613cfd8238d4a0cdaf9f20850f4
git tag v3.2.12 b6c6169cc99e351ade83453bd1459f0b5c4f0eda
git tag v3.2.13 914094caec7bedab77d832cab5e45f3e5d66ad35
git tag v3.2.14 66265587d2a907094552d16d8cb5b668337c80fd
git tag v3.2.15 c565dc0dfead862a2dcff9f61277160d43fca74e
git tag v3.2.16 4ac2c840c098e6f1086db7a536c0a47c850a7ba7
git tag v3.2.17 d18e74acd0c6fb2e29bfcee359ebf01bd47d546e
git tag v3.2.18 f5f477cc431d72daf0720f48134b9a01779931f2
git tag v3.2.19 7747c1b2b7d999e89481943f263d307c64079887
git tag v3.2.20 344defbaa90cc99ca47a6f9cc22e921758b42478
git tag v3.2.21 c99d5d4b45a458c34d8828650fb7730e96f8fa4a
git tag v3.2.22 d19c29ec508125129657d62d4442ee0558700ff0
git tag v3.2.23 eefa9335f5254e2f0919d3b40458ca7ebcf150f1
git push origin --tags
```
