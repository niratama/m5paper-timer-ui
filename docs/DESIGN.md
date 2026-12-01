# M5Paper 初代 低消費電力Alexaタイマー 設計・実装ドキュメント

最終更新: 2026-12-01（実機実装・最適化・動作確認完了）

## 1. プロジェクト概要

初代 M5Paper の電子ペーパー画面の「常時表示（電源 OFF 時も描画維持）」特性を活かし、縦持ち画面（540×960）上に 6 種類のタイマープリセット（`0:30` / `0:45` / `1:00` / `1:30` / `3:00` / `5:00`）を常時表示。最小限の操作アクションで Home Assistant 経由の Alexa タイマー設定を実現する超低消費電力デバイスの設計・実装仕様ドキュメント。

### 対象ハードウェア仕様

- **メインMCU**: ESP32-D0WDQ6-V3（内蔵 SRAM 320KB のみ使用、PSRAM 初期化は無効化）
- **電子ペーパーコントローラ**: IT8951（SPI3: `MOSI=12`, `MISO=13`, `SCLK=14`, `CS=15`, `RST/PWR=23`, `BUSY=27`）
- **タッチコントローラ**: GT911（I2C `SDA=21`, `SCL=22` / アドレス `0x5D`・`0x14` 両対応 / 割り込みピン `GPIO 36`）
- **ジョグダイヤル**: UP=`GPIO 37`, PUSH=`GPIO 38`, DOWN=`GPIO 39`
- **バッテリー電圧計測**: ADC `GPIO 35`（分圧比 1/2、スケール 2.0）
- **内蔵バッテリー**: 1150mAh
- **主要制御GPIO**:
  - 主電源保持（Main Power Hold）: `GPIO 2`
  - 電子ペーパー電源/リセット（EPD Power/RST）: `GPIO 23`
  - 外部電源/Grove電源（External Power）: `GPIO 5`
  - SD カード CS（SPI 共有バス干渉防止で HIGH 維持）: `GPIO 4`

---

## 2. 採用アーキテクチャと電源設計方針

初代 M5Paper のハードウェア構造上、完全シャットダウン（主電源断）状態ではタッチパネル（GT911）および Grove ポートへの給電も遮断されるため、タッチ直接復帰は物理的に不可能である。消費電力削減と実用的な操作性の両立から **「案1：完全シャットダウン＋物理ボタン起動」** を採用・実装した。

### 電源設計の比較検討

| 評価項目 | 案1：完全シャットダウン＋物理ボタン起動（採用） | 案2：Deep Sleep＋タッチ割り込み復帰（不採用） |
| --- | --- | --- |
| **待機消費電流** | **約 1.5 〜 2.5 µA** | **数 mA 〜 十数 mA**（主電源回路の ON 維持が必要なため） |
| **バッテリー稼働目安** | **数ヶ月単位**（1150mAh 使用時） | **数日 〜 1週間程度**（1150mAh 使用時） |
| **操作ステップ** | ① サイドボタン短押し（約0.4秒） → ② 画面タップ | 画面直接タップ（誤作動・起動遅延リスクあり） |
| **誤動作耐性** | **極めて高い**（誤タッチによる誤作動を防止） | 低い（持ち運びや画面清掃時に容易に誤作動） |

### 実機実装の動作フロー（デュアルコア並列処理）

```text
[待機状態] 電源完全遮断 (画面に 0:30〜5:00 のタイマーUI常時表示 / 待機電流 ~2µA)
    │
    ▼ サイドボタン(ジョグダイヤル押し込み)を約0.4秒押下
[超早期起動] ブートローダー (~0.4秒) -> constructor(101)で1ms目に GPIO 2 ラッチ
    │
    ├─(Core 1)─> バッテリー電圧チェック(GPIO 35) -> Wi-Fi非同期接続(固定IP/ch/BSSID)
    │            -> GT911(I2C)初期化 (起動から約0.55秒でタッチ受付開始)
    │
    └─(Core 0)─> FastEpdPanel(IT8951)を画面クリアなしで並列起動
                 -> 上部ヘッダー帯(y: 0..96)のみ黒反転「● タッチ受付中」に部分更新
    │
    ▼ 画面のプリセットボタンをタップ
[並列送信] Core 1: 生WiFiClientでHTTP POST送信 (~95msでHTTP 200) -> Echo Showが音声応答
           Core 0: 上部ヘッダー帯を「45秒 送信中...」へ高速DU更新
    │
    ▼ 送信完了 (または無操作12秒タイムアウト)
[完全終了] 上部ヘッダー帯を白背景「ALEXA TIMER」へ復帰 -> Wi-Fi停止 -> GPIO 2 LOW で主電源完全遮断
```

---

## 3. 起動時間・消費電力の極限短縮設計と実測結果

実機計測を通じてブートローダー段階のボトルネック（PSRAM メモリテスト・巨大日本語フォント・未使用 TLS ライブラリ）まで特定・除去し、大幅な高速化を達成した。

### 3.1 実施した主要最適化

1. **PSRAM 初期化の完全無効化**（約 350〜450 ms 短縮）
   - `Panel_IT8951` は電子ペーパーコントローラ内蔵 SDRAM へ直接描画し、アプリ全体の RAM 使用量も **45.8 KB**（内蔵 SRAM 320 KB 内）で完結するため PSRAM は不要。
   - `platformio.ini` に `build_unflags = -DBOARD_HAS_PSRAM -mfix-esp32-psram-cache-issue` を設定し、毎回の `psramInit()` を排除。
2. **超早期 `GPIO 2` 電源ラッチ**
   - `src/power_manager.cpp` に `__attribute__((constructor(101)))` を配置し、`initArduino()` や `setup()` より前のアプリ開始 1 ms 時点で `GPIO 2 = HIGH` をラッチ。
3. **定型文言・数字の 1bit モノクロビットマップ化**（約 1.54 MB 削減）
   - `M5GFX` のフル JIS 日本語フォント 4 サイズだけで **1.56 MB** を占有し、ESP32 ブートローダーの SHA-256 検証に約 500 ms かかっていた。
   - `scripts/generate_ui_labels.py` で必要文言・数字（`0:30`〜`5:00`・ヘッダー・警告文）を 2 倍スーパーサンプリング 1bit ビットマップ化し、`include/ui_labels.h`（合計 **23.7 KB**）として組み込み。
4. **`WiFiClient` 直接 HTTP/1.1 POST 化**（約 250〜300 KB 削減）
   - `HTTPClient` が巻き込む未使用の `WiFiClientSecure` / `mbedtls` / 証明書バンドルを完全除外し、ローカル LAN 専用の軽量 TCP HTTP POST に置換。
5. **`FastEpdPanel` 一本化と Core 0 並列ヘッダー更新**
   - `M5GFX` の多機種自動検出を除外し、IT8951 専用（タッチドライバ非接続）の `FastEpdPanel` に統一。GT911（I2C `Wire`）とのバス競合を防ぎつつ、起動中・送信中を上部ヘッダー帯（`y: 0..96`）のみ部分更新で可視化。
   - コールドブート直後の IT8951 内部バッファは全黒（`0x00`）のため、初回黒バナー描画に `epd_quality`（GC16）を用いて内部バッファを同期し、続く「送信中」切り替えを高速な `epd_fast`（DU）で描画、終了時に `epd_quality` で残像なく白の `ALEXA TIMER` へ戻す設計とした。
6. **ビルド最適化**
   - PlatformIO `espressif32@6.10.0` / `board = m5stack-fire` / `framework = arduino` / `QIO` / `80MHz`
   - リリース環境（`m5paper_release`）では `-DCORE_DEBUG_LEVEL=0`・`-DAPP_DEBUG_SERIAL=0` によりシリアル処理を完全除去。
   - デバッグ環境（`m5paper_debug`）では `115200 bps` ログと、初回接続時の `WIFI_CHANNEL` / `WIFI_BSSID` コピペ出力機能を提供。

### 3.2 実機計測ベンチマーク（最適化前後比較）

| 計測項目 | 最適化前（初期版） | PSRAM 無効化のみ | **最終版（現行 `m5paper_release`）** |
| --- | --- | --- | --- |
| **ファームウェアサイズ** | 2,484 KB | 2,531 KB（debug） | **839 KB（-66%）** |
| **RAM 使用量** | 47.2 KB | 47.6 KB | **45.8 KB（内蔵 SRAM のみ）** |
| **起動 → `GPIO 2` ラッチ実時間** | 約 1,300 ms | 約 830 ms | **約 400 ms（3倍以上高速化）** |
| **起動 → タッチ受付開始** | 約 1,420 ms | 971 ms | **約 546 ms** |
| **タッチ → Webhook `HTTP 200` 完了** | — | — | **約 95 ms**（並列 Wi-Fi 接続済み） |

---

## 4. UI 仕様およびリポジトリ構成

### 4.1 画面レイアウト（縦持ち `540 × 960`）

- **ヘッダー帯 (`y: 0..96`)**:
  - 待機中（電源 OFF）：白背景・黒文字 `ALEXA TIMER`
  - 起動中（受付中）：黒反転・白文字 `● タッチ受付中`
  - 送信中：黒反転・白文字 `45秒 送信中...`（選択したプリセット名）
- **プリセットボタン（2列 × 3行、`236 × 240 px`）**:
  - `0:30`（30秒） / `0:45`（45秒） / `1:00`（1分） / `1:30`（1分30秒） / `3:00`（3分） / `5:00`（5分）
  - 各カード中央に統一サイズ（`188 × 71 px`）のミニマルな「分:秒」表記を配置。
- **フッター (`y: 896..960`)**: `サイドボタン押下 → 画面タップで開始`
- **UI 再描画トリガー**:
  - 初回書き込み時、または `include/config.h` の `UI_LAYOUT_VERSION`（現在 `4`）更新時に NVS 照合で自動再描画。
  - 手動再描画はジョグダイヤルを **上または下に倒しながら** 起動。

### 4.2 プロジェクト構成 (`m5paper-timer-ui`)

- `platformio.ini` — `m5paper_release` / `m5paper_debug` ビルド設定
- `include/config.h` — ピン定義、安全閾値、6 プリセット座標テーブル（描画・タッチ判定で共通利用）
- `include/secrets.h.example` — Wi-Fi / Home Assistant 設定テンプレート（実ファイル `include/secrets.h` は `.gitignore` 除外）
- `include/ui_labels.h` / `scripts/generate_ui_labels.py` — 1bit モノクロ UI ビットマップと生成スクリプト
- `src/main.cpp` — 起動フロー、NVS 状態管理、タッチ判定、並列送信制御
- `src/power_manager.cpp` — 超早期 `GPIO 2` ラッチ、ADC バッテリー電圧計測、即時電源遮断
- `src/touch_gt911.cpp` — 軽量 GT911 I2C ドライバ（`0x5D` / `0x14` 自動検出、M5GFX `rotation=0` と 1:1 座標一致）
- `src/wifi_webhook.cpp` — 固定 IP / チャネル / BSSID 高速非同期接続（自動フォールバック付き）、生 `WiFiClient` HTTP POST
- `src/ui_renderer.cpp` — `FastEpdPanel` による全画面 UI 描画、低電圧警告描画、Core 0 並列ヘッダー更新ワーカー
- `home_assistant/alexa_timer_automation.yaml` — Home Assistant Webhook → Alexa Media Player オートメーション

---

## 5. Home Assistant / Alexa 連携仕様

### Webhook リクエスト仕様

- **通信方式**: HTTP/1.1 POST（ローカル LAN 直接通信）
- **エンドポイント**: `http://<HA_HOST>:<HA_PORT>/api/webhook/m5paper_timer`（環境に応じて `HA_PORT` は `80` または `8123`）
- **Content-Type**: `application/json`
- **ペイロードフォーマット**（秒単位・日本語表記の両方に対応）:

```json
{
  "seconds": 90,
  "duration_text": "1分30秒"
}
```

### Home Assistant オートメーション設定 (YAML)

HACS の **Alexa Media Player** を利用し、`duration_text` / `seconds` / `minutes` のいずれの形式でも Alexa カスタムコマンドを発行する。

```yaml
alias: "M5Paper Alexa Timer Automation"
description: "Receive timer duration from M5Paper via local Webhook and start an Alexa timer."
mode: queued
max: 5

trigger:
  - platform: webhook
    webhook_id: m5paper_timer
    allowed_methods:
      - POST
    local_only: true

action:
  - service: media_player.play_media
    target:
      entity_id: media_player.kitchen_echo
    data:
      media_content_type: custom
      media_content_id: >-
        {%- if trigger.json.duration_text is defined and trigger.json.duration_text -%}
          {{ trigger.json.duration_text }}のタイマーをセットして
        {%- elif trigger.json.seconds is defined -%}
          {%- set total = trigger.json.seconds | int -%}
          {%- set mins = total // 60 -%}
          {%- set secs = total % 60 -%}
          {%- if mins > 0 and secs > 0 -%}
            {{ mins }}分{{ secs }}秒のタイマーをセットして
          {%- elif mins > 0 -%}
            {{ mins }}分のタイマーをセットして
          {%- else -%}
            {{ secs }}秒のタイマーをセットして
          {%- endif -%}
        {%- elif trigger.json.minutes is defined -%}
          {{ trigger.json.minutes }}分のタイマーをセットして
        {%- endif -%}
```

---

## 6. ハードウェア制約と実装・運用上の知見

1. **USB 電源接続時の電源遮断挙動**: USB Type-C 給電中は `GPIO 2 = LOW` でも電源が切れない。USB 接続時はデバッグログを出力して安全に停止ループへ遷移させ、実運用・省電力テストは必ず **USB ケーブルを抜いたバッテリー駆動状態** で行う。
2. **メモリ状態の非保持性**: 完全電源断時は `RTC_DATA_ATTR` も消えるため、`ui_ver`（UI バージョン）や `low_warn`（低電圧警告表示済みフラグ）は NVS（`Preferences`）に保存。
3. **低電圧時のブートループ保護**: 起動直後に `GPIO 35` ADC で計測し、`3.4V` 未満では Wi-Fi を起動せず充電警告を 1 回のみ描画して即時シャットダウン（`3.25V` 未満は EPD も起動せず即遮断、`3.6V` 以上に回復すると自動再描画）。
4. **GT911 の I2C アドレス揺れ**: 初代 M5Paper は起動タイミングにより GT911 が `0x5D` または `0x14` で応答するため、両アドレスのプローブに対応済み。
5. **IT8951 のコールドブート時 DU 差分挙動**: 電源遮断直後の IT8951 内部フレームバッファは全黒（`0x00`）のため、初回黒反転バナーを DU モードで描くと変化なしと判定される。初回のみ GC16（`epd_quality`）で同期することで確実に描画する。
6. **LovyanGFX `drawBitmap` の色型**: `TFT_WHITE`（RGB565 `0xFFFF`）を `uint32_t` で渡すと RGB888 シアン（電子ペーパー上で灰色）と誤認されるため、必ず `uint16_t` の透過 `drawBitmap` を使用する。
7. **Windows 書き込み環境**: M5Paper 初代の USB-UART は CP2104（`VID:10C4`, `PID:EA60`）。未認識時は Silicon Labs の CP210x Universal Windows Driver を導入する。また `espressif32@9.x`（ESP-IDF 6 系）では `M5GFX@0.2.36` に非互換があるため、`espressif32@6.10.0` に固定している。

---

## 7. 実装タスク完了状況

- ✅ **Task 1: プロジェクト基盤構成** — PlatformIO (`espressif32@6.10.0`, `arduino`, `QIO/80MHz`, PSRAM 無効化) と release/debug 2 環境を構築・ビルド検証完了
- ✅ **Task 2: 高速起動・メインロジックの実装** — 超早期 `GPIO 2` ラッチ、GT911 軽量 I2C ドライバ、並列高速 Wi-Fi 接続、生 `WiFiClient` Webhook POST、12 秒タイムアウト・即時電源断を実装・実機検証完了
- ✅ **Task 3: 画面描画（UI）モード・並列状態表示の実装** — 縦持ちミニマル 6 プリセット（`0:30`〜`5:00`）の 1bit ビットマップ描画、NVS 自動/ジョグ手動再描画、Core 0 並列ヘッダー更新（受付中・送信中・復帰）を実装・実機検証完了
- ✅ **Task 4: 安全装置の実装** — `GPIO 35` ADC バッテリー計測による低電圧保護（3.4V 警告 / 3.25V 即時遮断 / 3.6V 自動復帰）を実装完了
- ✅ **Task 5: Home Assistant オートメーション構築** — `home_assistant/alexa_timer_automation.yaml` を作成し、Echo Show でのタイマー起動を実機確認完了

---

## 8. 今後の拡張アイデア（任意）

- **外付けハードによる起動（無改造）**: M5Paper は USB-C に 5V が入った瞬間に自動起動するため、押しやすい外部スイッチや超低消費電力センサーから USB-C VBUS へ 0.5 秒程度のワンショット 5V パルスを供給すれば、待機 ~2 µA を維持したまま外付けトリガー起動が可能。
- **常時給電 / Deep Sleep 運用**: 設置場所で USB 電源が取れる場合は画面直接タップ化、バッテリー駆動で Grove センサー（PIR / Button Unit）起動にしたい場合は Deep Sleep 方式へ切り替え可能（電池持ち目安：数日〜1 週間）。
