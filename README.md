# M5Paper 初代 超低消費電力 Alexa タイマー

初代 M5Paper の電子ペーパー（IT8951）の常時表示特性を活かし、**待機電流約 1.5〜2.5 µA**・**完全電源断から約 0.4 秒で電源ラッチ／約 0.55 秒でタッチ受付**・**タッチから約 95 ms で Home Assistant 送信完了** を実現した超低消費電力 Alexa タイマーです。

## 主な特徴

- **完全シャットダウン＋物理ボタン起動**: 待機時は主電源（`GPIO 2`）を完全遮断し、バッテリー駆動で数ヶ月単位の待機が可能。
- **縦持ち（540×960）ミニマル 6 プリセット UI**: `0:30` / `0:45` / `1:00` / `1:30` / `3:00` / `5:00` をカード中央に配置。
- **並列ヘッダー状態表示（受付中／送信中）**:
  - Core 1 で GT911 タッチ（I2C）と Wi-Fi 接続を即開始しつつ、Core 0 で IT8951 専用ドライバ（`FastEpdPanel`）を並列起動。
  - 下段の 6 ボタンは一切書き換えず、上部ヘッダー帯（`y: 0..96`）のみ **`● タッチ受付中` → `45秒 送信中...` → 待機中 `ALEXA TIMER`** へと部分更新して終了。
- **極限の軽量化・高速起動（実測値）**:
  - **PSRAM 初期化無効化**（`build_unflags = -DBOARD_HAS_PSRAM`）：内蔵 SRAM のみ（45.8 KB）で完結し ~350 ms 短縮。
  - **超早期 `GPIO 2` ラッチ**（`__attribute__((constructor(101)))`）：`setup()` 前のアプリ開始 1 ms で電源保持。
  - **定型文言・数字の 1bit ビットマップ化**（[scripts/generate_ui_labels.py](scripts/generate_ui_labels.py) → `include/ui_labels.h`）：1.56 MB のフル JIS フォントを約 23.7 KB へ圧縮。
  - **`WiFiClient` 直接 HTTP/1.1 POST**：`HTTPClient` / `WiFiClientSecure` / `mbedtls` / 証明書バンドルを完全除外。
  - **`FastEpdPanel` 一本化**：`M5GFX` の多機種自動検出を除外し、バイナリサイズを **2.54 MB → 839 KB（-67%）** へ削減。
- **低電圧ブートループ保護**: 起動直後に `GPIO 35` ADC でバッテリー電圧を計測し、`3.4V` 未満では Wi-Fi 起動をスキップして充電警告を 1 回表示後に即時シャットダウン（`3.25V` 未満は EPD も起動せず即遮断）。

---

## 実測パフォーマンス（M5Paper 初代実機）

| フェーズ | 最適化前（初期版） | **最終版（現行）** |
| --- | --- | --- |
| **ファームウェアサイズ (`m5paper_release`)** | 2,484 KB | **839 KB (-66%)** |
| **電源投入 → `GPIO 2` ラッチ完了（ボタン押し込み時間）** | 約 1,300 ms | **約 400 ms** |
| **電源投入 → タッチ受付開始** | 約 1,420 ms | **約 546 ms** |
| **タッチ検出 → Webhook `HTTP 200` 完了** | — | **約 95 ms**（並列 Wi-Fi 接続済み） |

---

## セットアップ手順

### 1. 接続設定ファイルの作成

`include/secrets.h.example` を `include/secrets.h` にコピーし、Wi-Fi（**2.4GHz 帯**）と Home Assistant の設定を記入してください（`include/secrets.h` は `.gitignore` 対象です）。

```cpp
constexpr const char* WIFI_SSID     = "YOUR_WIFI_SSID";
constexpr const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";

// 最速接続用（初回は 0 / オール 0 のまま m5paper_debug で接続すると
// シリアルモニタにコピペ用の WIFI_CHANNEL / WIFI_BSSID が出力されます）
constexpr uint8_t WIFI_CHANNEL = 6;
constexpr uint8_t WIFI_BSSID[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};

constexpr bool WIFI_USE_STATIC_IP = true;
#define WIFI_LOCAL_IP  IPAddress(192, 168, 1, 200)
#define WIFI_GATEWAY   IPAddress(192, 168, 1, 1)
#define WIFI_SUBNET    IPAddress(255, 255, 255, 0)
#define WIFI_DNS       IPAddress(192, 168, 1, 1)

constexpr const char* HA_HOST       = "192.168.1.100";
constexpr uint16_t    HA_PORT       = 80;  // 通常は 8123、ポート80運用時は 80
constexpr const char* HA_WEBHOOK_ID = "m5paper_timer";
```

### 2. Home Assistant オートメーション設定

1. HACS の **Alexa Media Player** を導入します。
2. Home Assistant の **設定 → オートメーションとシーン → ＋ オートメーションを作成 → 右上 `⋮` → YAML で編集** を開き、`home_assistant/alexa_timer_automation.yaml` の内容を貼り付けます。
3. `entity_id: media_player.kitchen_echo` をご自身の Echo デバイスに変更して保存します。
4. PC（PowerShell）から単体テストできます：
   ```powershell
   $body = @{ seconds = 90; duration_text = "1分30秒" } | ConvertTo-Json -Compress
   Invoke-RestMethod -Method Post `
     -Uri "http://homeassistant.local/api/webhook/m5paper_timer" `
     -ContentType "application/json; charset=utf-8" `
     -Body ([System.Text.Encoding]::UTF8.GetBytes($body))
   ```

### 3. ビルド・書き込み（PlatformIO）

※ Windows で COM ポートが認識されない場合は、Silicon Labs の **CP210x Universal Windows Driver** をインストールしてください。

- **デバッグ版（115200bps シリアルログ・AP 情報取得用）**:
  ```powershell
  pio run -e m5paper_debug -t upload -t monitor
  ```
- **リリース版（本番・最速起動・シリアル無効）**:
  ```powershell
  pio run -e m5paper_release -t upload
  ```

---

## 操作方法・カスタマイズ

- **通常タイマー起動**: サイドボタン（ジョグダイヤル押し込み）を約 0.4 秒押す → 上部ヘッダーが **`● タッチ受付中`** に反転 → プリセットをタップ → **`◯◯ 送信中...`** → Echo が応答 → ヘッダーが **`ALEXA TIMER`** に戻って自動電源断（無操作 12 秒で自動終了）。
- **UI 手動再描画**: ジョグダイヤルを **上または下に倒しながら** 起動します（初回書き込み時および `UI_LAYOUT_VERSION` 更新時は自動再描画されます）。
- **プリセット・ラベルの変更**:
  1. `include/config.h` の `TIMER_PRESETS[]` を編集し、`UI_LAYOUT_VERSION` をインクリメントします。
  2. `scripts/generate_ui_labels.py` の `LABELS` を更新して `python scripts\generate_ui_labels.py` を実行し、`include/ui_labels.h` を再生成します。
- **バッテリー駆動テスト時の注意**: USB Type-C 接続中は `GPIO 2 = LOW` でも電源が切れないハードウェア仕様のため、自動電源断の確認は必ず **USB ケーブルを抜いた状態** で行ってください。
