# nRF54LM20A T1 / T2 US — RGB Physical Mapping Specification v1.0

日期：2026-12-10  
目標：Firmware v0.2.5.23 / Test App v0.1.18  
狀態：圖面與現行電氣 Mapping 已交叉核對；待逐點實機驗證，未修改 Firmware。

## 1. 來源與資料優先序

- `nRF54LM20A T1/T2 US wired keyboard PCB Gerber V1.3 (2026-11-13)` 第 3 頁 Assembly Top：全盤座標基準、110 個 BL 及 LED21–54 的位置。
- 同 PDF 第 4 頁 Assembly Bottom：LED1–20 側燈位置；第 2 頁用作 110 個 BL 共用點的 Top/Bottom 配準與側燈位置交叉核對。
- `nRF54LM20A T1 US key matrix schematic V1.2 (2026-09-30)` 第 4 頁：U10/U11 按鍵 BL 與側燈 LED 元件代號；第 5 頁：U16 Media LED Matrix。
- `nRF54LM20A_Keyboard_Test_v0.1.17.py`：RGB_ROWS、layout()、PHYSICAL_MASK；沿用既有 RGB 電氣通道及實體鍵盤 R/S。App 的 GUI tile X/Y 不是機構座標，不使用。
- v0.2.5.21 硬體 Bring-up：U10=0x60、U11=0x63、U16=0x6F，66+64+32=162；維持已確認的 Mapping、BGR channel 順序及兩個 U16 排除點。

## 2. Mapping 數量

| Driver | 鍵盤 BL | Side | Encoder | Media/Control | Logo | Active |
|---|---:|---:|---:|---:|---:|---:|
| U10 | 56 | 10 | 0 | 0 | 0 | 66 |
| U11 | 54 | 10 | 0 | 0 | 0 | 64 |
| U16 | 0 | 0 | 8 | 22 | 2 | 32 |
| Total | 110 | 20 | 8 | 22 | 2 | 162 |

U16 Group 3 SW2（LED34，Logo2/NC）與 SW4（LED36，B: Mic mute / G,R: Logo4）維持排除，僅留單燈/單色診斷。圖面 164 個候選元件座標中，162 個有效。不能由圖面或 Readback 推論兩個排除點已完整接線或可用。

## 3. Global coordinate system

- Top 視角；原點為 PCB 外框 bounding box 左上角；X 正方向往右，Y 正方向往下。
- PDF 第 3 頁 point 座標範圍：(29.9762, 172.5441) 至 (812.4242, 424.3151)。
- 座標來源是 CAD PDF 元件中心標記；不宣稱為製造用 pick-and-place 或毫米座標。
- Bottom to Top：`xt = 842.4000 - xb`, `yt = yb + 1.0417`（PDF point）。使用 110 個共同 BL 中心標記估計；最大配準殘差約 0.000154 pt，僅表示兩頁圖面一致性，非量測精度。
- 全盤同一比例：`scale = 4095 / (812.4242 - 29.9762)`，`x = round((xt - 29.9762) * scale)`, `y = round((yt - 172.5441) * scale)`。X 0–4095，Y 0–1318；兩軸相同單位，保留 PCB 長寬比，適用波浪與距離計算。
- 使用 uint16_t 儲存 x/y；不得按 Driver、group、SW 分區重新正規化。不得使用現有 E9 的 0–31 座標作為正式幾何資料。

## 4. Data schema / canonical source

`nRF54LM20A_RGB_Physical_Map_v1.0.json` 是規格資料主表，CSV 為便於人工檢視的同源 162 筆有效位置。JSON 包含 metadata、positions、excluded；CSV 僅含 positions。

| 欄位 | 定義 |
|---|---|
| id | 0–161；固定採 chip→group→SW 順序，僅為索引，不代表實體位置 |
| chip / driver / i2c_addr | 0=U10/0x60, 1=U11/0x63, 2=U16/0x6F |
| group / sw | 1-based group=1..6，U10/11 SW=1..12，U16 SW=1..6 |
| cs_b / cs_g / cs_r | 3*group−2 / 3*group−1 / 3*group |
| name / refdes / type | App 名稱、PCB 元件代號、KEY/SIDE/ENCODER/CONTROL/LOGO |
| source_page / source_pdf_x_pt / source_pdf_y_pt | 原始 PDF 圖面及座標 |
| top_x_pt / top_y_pt | 統一到第 3 頁 Top 視角 |
| x / y | 全盤座標，uint16_t |
| matrix_r / matrix_s / binding | 實體 R/S 與綁定證據；110 BL 為 APP_PHYSICAL_MATRIX；30 個控制區 LED 的對應按鍵或 Encoder Push 為 PROPOSED_CONTROL_TRIGGER；22 個側燈與 Logo 無直接觸發鍵 |
| status / electrical_source / coordinate_source | 有效或排除，來源註記 |

## 5. Firmware v0.2.5.23 實作要求（建議）

- 由 JSON 產生 `rgb_physical_map.c/.h` 固定查表；索引 chip/group/SW 與原 population mask 一致，不能變更 Driver 或 CS 順序。保留 legacy 診斷與已有安全 interlock。
- 幾何座標與按鍵觸發資料分離：`position_valid` 不依賴 `trigger_valid`。側燈/Logo 即使沒有 R/S 仍必須參加全盤 Wave、Gradient 與 Ripple 的目標像素計算。
- 110 個 BL 由 App 的實體 R/S 鍵觸發；控制區配對採待驗證建議，未核准前不可標記為已驗證。Encoder rotation 的 virtual R/S 不作實體鍵綁定。
- Rainbow Wave：`phase = (elapsed_ms % period_ms) * 1536 / period_ms`；`hue = (x * 1536 / 4095 + 1536 - phase) % 1536`。X 向右，phase 增加時同色等相位向右移動；三 Driver 使用同一個時間基準與同一完整 frame，影像準備完畢後沿用既有 sequential latch。硬體非共同 latch，不宣稱完全同時更新。
- Reactive：Debounced physical press edge → R/S → 相關 LED；獨立衰減，不改變 HID/按鍵動作。
- Ripple：觸發鍵的實體中心作為波源，計算目標與波源在同一等比例 X/Y 的距離。以 squared distance 或適當 fixed-point 距離避免浮點負擔。若有兩個以上同 R/S 的控制區 LED，用其幾何中心作為 ripple origin（控制鍵綁定驗證後啟用）。未綁定的側燈/Logo 可被 Ripple 波及。
- Static、Single、Multi 的資料及操作模式保留。v0.2.5.22 的 FX E6–E9 相容性需保留；E9 手動綁定不能覆蓋出廠全盤幾何表，若需要額外座標修改能力，新增有版本標記的協定。
- GCC 維持 4；一般效果 PWM 上限維持 25% (最大 64/255)，暫不提高亮度。現行速度及安全機制保留，需實測才調整。
- 無需公開原始客戶 PCB PDF/SCH、私有 keymap 或簽署金鑰。若要提交 public GitHub，先確認衍生硬體 mapping 的公開授權。

## 6. Test App v0.1.18 及驗收條件

- 新增 Physical Mapping 檢視：顯示全盤 X/Y、ID、名稱、refdes、chip/group/SW、CS B/G/R、R/S、綁定狀態。
- 點選任一有效位置，先 Off，再用 legacy Single LED 命令驗證紅/綠/藍，確認實機位置和畫面一致。逐一記錄位置 PASS/FAIL，不將 register readback 當 optical PASS。
- 162 筆唯一 (chip, group, SW)，162 筆唯一 refdes，U10/U11/U16 66/64/32；110 筆 KEY 的 R/S 唯一，22 個無直接觸發的位置仍具有有效 X/Y；兩個 U16 排除點不進一般動畫。
- 驗證左→右 Rainbow：左側燈、M6、Esc、F1、F9、PrtSc、數字鍵、右側燈依 X 位移；Encoder/Media/Logo 遵循其實際 X，不能各區重啟 phase。
- 驗證 Reactive 至少 A/Space/F9/Num Enter/Encoder Push，Ripple 從 A/Space/Num Enter 向外連續擴散，不出現左右 Driver 邊界斷裂。
- 後續實測幀率、I2C、HID、Matrix latency、電流與溫升；現行初步目標 30 FPS 和 warm Static <100 ms，未作保證。保留 USB link loss / fault / DFU / timeout 停燈。

## 7. 未完成項目

圖面/現行 App 已覆蓋 162 個有效座標，資料表通過數量、唯一性、座標範圍與 110 BL Top/Bottom 配準檢查；未對 162 個位置逐點重跑 optical position test，亦未驗證 30 個控制燈的建議 trigger binding。未改動 GitHub、未編譯/燒錄 v0.2.5.23。
