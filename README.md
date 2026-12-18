# zmk-pptb

[sekigon-gonnoc/zmk-keyboard-torabo-tsuki-lp](https://github.com/sekigon-gonnoc/zmk-keyboard-torabo-tsuki-lp) をベースに、**任意角度のトラックボール回転 Input Processor (`zmk,input-processor-xy-rotate`)** と **カーソル／スクロール別の角度調整・スクロールレイヤー設定** を組み込んだ ZMK ファームウェアです。

---

## 主な追加・変更点

1. **内蔵の任意角度 2D 回転 Input Processor (`&zip_xy_rotate`, `&zip_scroll_rotate`)**
   - 外部モジュール不要で、ZMK 標準の `&zip_xy_transform` と同じ構文（`<&zip_xy_rotate (角度)>`）で **1° 単位の任意角度（負数・360° 超含む）** を指定可能
   - 0° / 90° / 180° / 270° は軸入替＋符号反転による**完全ゼロ遅延・誤差ゼロ**の高速パス
   - 斜め角度は最も近い 90° 倍数＋微調整角 $[-44^\circ, +45^\circ]$ へ分解し、Q14 固定小数点（FPU/`libm` 不使用）＋**最近接整数丸め＆端数繰越アキュムレータ**により、ゆっくり転がしてもデッドゾーンや累積角度ズレが発生しない設計
   - `input_device_index` ごとの独立スロット（ダブルボール構成でも左右独立）＋角度切替時・静止タイムアウト時 (`idle-reset-ms = <200>`) の自動アキュムレータリセット
2. **カーソル用・スクロール用の個別角度設定 (`config/trackball_angle.dtsi`)**
   - `config/keymap.keymap` とは別ファイルに分離されているため、Keymap Editor 等でキーマップを編集しても角度・スクロール設定が壊れません
   - 片手ボール（左 Central / 右 Central）・両手ボール（ダブルボール）の全ビルドターゲットに対応
3. **細部のクリーンアップ**
   - `Kconfig.defconfig` に `CONFIG_ZMK_POINTING` を明示追加
   - `src/board.c` の入力コールバック登録を明示的な `NULL`（全入力デバイス購読）へ整理

---

## 角度・スクロールの調整方法

[`config/trackball_angle.dtsi`](config/trackball_angle.dtsi) のマクロ定数を書き換えてビルドするだけです。

```dts
/* センサー物理実装角度（torabo-tsuki LP 標準 = 180） */
#define TB_SENSOR_BASE_ANGLE_DEG        180

/* カーソル移動の追加角度（時計回り = 正, 反時計回り = 負） */
#define TB_CURSOR_ANGLE_OFFSET_DEG      0

/* スクロール専用の追加角度（カーソルとは独立して設定可能） */
#define TB_SCROLL_ANGLE_OFFSET_DEG      0

/* スクロールモード発動レイヤー・感度・反転 */
#define TB_SCROLL_LAYER                 2
#define TB_SCROLL_SCALER_MUL            1
#define TB_SCROLL_SCALER_DIV            16
#define TB_SCROLL_TRANSFORM_FLAGS       (INPUT_TRANSFORM_Y_INVERT)
```

### 角度調整の目安（画面座標系: +X 右, +Y 下）
- ボールを右に転がしたのにカーソルが **右上** へズレる → 角度を **増やす**（`+10`, `+15` など、時計回り方向）
- ボールを右に転がしたのにカーソルが **右下** へズレる → 角度を **減らす**（`-10`, `-15` など、反時計回り方向）
- スクロール時に縦スクロールが斜めにズレる → `TB_SCROLL_ANGLE_OFFSET_DEG` だけを独立して調整

---

## ファイル構成（追加・変更ファイル）

| ファイル | 役割 |
|---|---|
| `src/xy_rotate_core.h` | Q14 固定小数点 2D 回転・90° 分解・端数繰越の純粋 C ロジック |
| `src/input_processor_xy_rotate.c` | ZMK `v0.3` 互換の `zmk,input-processor-xy-rotate` ドライバ |
| `dts/bindings/input_processors/zmk,input-processor-xy-rotate.yaml` | Devicetree バインディング定義 |
| `dts/input/processors/xy_rotate.dtsi` | `&zip_xy_rotate` / `&zip_scroll_rotate` ノード定義 |
| `Kconfig`, `CMakeLists.txt`, `zephyr/module.yml` | Zephyr モジュール組み込み定義 |
| `config/trackball_angle.dtsi` | ユーザー向け角度・スクロール一括設定ファイル |
| `boards/shields/torabo_tsuki_lp/*` | `&zip_xy_rotate` の既定組み込みと `trackball_angle.dtsi` 読み込み |
| `snippets/input-split-listener/*` | ダブルボール構成での回転・スクロール適用対応 |

---

## 自分の GitHub リポジトリへ Push してビルドする手順

本リポジトリは元の `sekigon-gonnoc/zmk-keyboard-torabo-tsuki-lp` を `upstream` リモートとして保持しています。

1. GitHub 上で空のリポジトリを作成（または本家をフォーク）
2. ローカルから自分のリポジトリを `origin` として追加して push：
   ```bash
   git remote add origin https://github.com/<あなたのユーザー名>/<リポジトリ名>.git
   git push -u origin master
   ```
3. GitHub Actions（`.github/workflows/build.yml`）が自動実行され、全 7 種類の `.uf2` が Artifacts として生成されます。

## 書き込み方法（本家と同様）

- `_central` が付いている `.uf2` をトラックボールが付いている側に、`_peripheral` を反対側に書き込んでください。
- キーマップは Keymap Editor および ZMK Studio で編集できます。
