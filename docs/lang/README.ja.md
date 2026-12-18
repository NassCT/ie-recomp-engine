# IE Recomp engine：イナズマイレブン2・イナズマイレブン

[English](../../README.md) · [Français](../../README.fr.md) · [Italiano](README.it.md) · **日本語** · [Español](README.es.md) · [Deutsch](README.de.md)

> [!NOTE]
> 英語の [README](../../README.md) の翻訳です（内容は英語版が正です）。日本語訳（このページとポーズメニュー）は
> ネイティブスピーカーによる確認を待っています。修正を歓迎します（`docs/lang/README.ja.md`、
> `runtime/ui/lang/ja.tsv`）。

ニンテンドーDS の **イナズマイレブン2** と **イナズマイレブン** を、**静的リコンパイル** によって PC と Android
にネイティブ移植するプロジェクトです。ゲームの ARM コードを C++ に変換してネイティブ向けにコンパイルし、ゲームが使っていた
DS のハードウェア（2D・3D グラフィックス、サウンド、タッチスクリーン、カートリッジ、ARM7）をその周りに再実装しています。
エミュレーターではありません。

<p align="center">
  <img src="../media/compare-field-ds.png" width="200" alt="DS の愛媛・西通り、DS の解像度で">
  <img src="../media/compare-field-recomp.webp" width="533" alt="移植版の同じ瞬間：16:9 のウィンドウにくっきりした 3D">
  <br><sub><b>左：</b>DS（×1）。<b>右：</b>移植版の同じフレーム：3D ×4、SMAA、HD テキスト、ワイドスクリーン 16:9。</sub>
</p>

**遊ぶには、ランチャー [IE Recomp](https://github.com/NassCT/ie-recomp/releases/latest) をダウンロードしてください。**

> [!IMPORTANT]
> **ゲーム本体は含まれていません。** リポジトリにもキットにも、ゲームのデータやコードは一切入っていません。ランチャーが
> プレイヤー **自身の** カートリッジのダンプから、プレイヤーの PC 上でゲームを準備・コンパイルします。非営利の
> ファンプロジェクトであり、レベルファイブおよび任天堂とは一切関係ありません。

## 遊び方

ゲームのインストールと起動は、[ie-recomp](https://github.com/NassCT/ie-recomp) リポジトリのランチャー
**IE Recomp** で行います。キットをダウンロードし、プレイヤーのダンプを確認して、PC 上でゲームをコンパイルします。

### 対応ダンプ（確認済み 13 カートリッジ）

| ゲーム | 地域・言語 | コード | 進み具合 | `.nds` の SHA-1 |
|---|---|---|---|---|
| Inazuma Eleven 2 - Tempête de Feu | FRA · FR | `BEEF` | 100 %（ストーリー＋クリア後） | `233487cc3526194a40cc0f83e6b69b771c48eb31` |
| Inazuma Eleven 2 - Tempête de Glace | FRA · FR | `BEBF` | 100 %（ストーリー＋クリア後） | `8d14f2c396c52502f3c1b2386fb9b94648f1bd22` |
| Inazuma Eleven 2: Firestorm | EUR · EN | `BEEP` | 約 10 % テスト済み | `e4fc850fb5e574d5cce7b33ea333a4851eaea061` |
| Inazuma Eleven 2: Blizzard | EUR · EN | `BEBP` | 約 10 % テスト済み | `18f2efd017f9e17779dbbb2c6834fd5e46b7459c` |
| Inazuma Eleven 2: Tempesta di Fuoco | ITA · IT | `BEEI` | テスト済み | `c2c7469648bca819ba73a56f341d14806baf0bc5` |
| Inazuma Eleven 2: Bufera di Neve | ITA · IT | `BEBI` | テスト済み | `2a5a4673e45f674a2d69881c27f0e4507be774ac` |
| Inazuma Eleven 2: Tormenta de Fuego | ESP · ES | `BEES` | テスト済み | `d5332d94137e5378a548f7bb3a7b8431f353743a` |
| Inazuma Eleven 2: Ventisca Eterna | ESP · ES | `BEBS` | テスト済み | `2d261051432e60f74fb7fa0da747ff4f70816c88` |
| Inazuma Eleven | FRA · FR | `YEEF` | 100 %（ストーリー＋クリア後） | `7fd6dfbd3821b17e0f8dbbf0bcea151c659d2b52` |
| Inazuma Eleven | EUR · EN | `YEEP` | 約 5 % テスト済み | `d55169c0b93d26b4037379d3b81a61b5404945e5` |
| Inazuma Eleven | ITA · IT | `YEEI` | 約 5 % テスト済み | `c9208e3548a690bf74a481c4eaad61277fe862e5` |
| Inazuma Eleven | ESP · ES | `YEES` | テスト済み | `bd19705d83b1ccaf512ee873ff6ff574d8e211de` |
| イナズマイレブン | JPN · JA | `YEEJ` | **プレビュー**（起動・第1章・セーブ確認済み） | `e74f1ccb2e948dea1f094a89df6247ce4fd631da` |

対応しているのは、改変されていないこれら 13 種類のダンプだけです。イナズマイレブン2 の各地域版はファイア系とブリザード系で実行ファイルを共有します。2008 年の日本版カートリッジ **イナズマイレブン（`YEEJ`）** は NitroSDK 4.2（68 オーバーレイ、DS Protect なし）の別ビルドとして実装されており、通しプレイ完了までは **プレビュー** 扱いとなります（詳細は [`OVERLAYS-IE1.md`](../OVERLAYS-IE1.md)）。

## 移植版で追加される機能

- **マルチコア 3D と GPU ポストプロセス：** DS の ×1〜×10 倍の 3D 解像度（または「自動」、既定は ×2）、16 行ストリップのマルチコアラスタライザー（×4 で ×2.60 高速化、ビット完全一致）、内蔵ベンチマーク（`--benchmark` またはポーズメニュー）、テクスチャ補間、アンチエイリアシング（FXAA、SMAA）、AMD FSR 1（Vulkan SPIR-V・Direct3D 12 DXIL・macOS ネイティブ Metal MSL 2.3 シェーダー内蔵）。フレーム生成ツール向けの **30 fps** 表示上限（ゲーム速度は 60 Hz のまま）にも対応。
- **画面配置とワイドスクリーン：** 4 種類の画面レイアウト（上下、左右、1 画面、ハイブリッド）、下画面を別の **独立ウィンドウ** で開くオプション、「**ワイドスクリーン**」設定（自動が既定、16:10、16:9、21:9、オフ）による 3D・GX `BOX_TEST`・3D キャラクターカリングの拡張。
- **快適機能：** クイックセーブ 6 枠、巻き戻し、早送り、A連打。
- **操作と 6 言語 UI：** キーボード、タッチスクリーン上のマウス、コントローラー（右スティックのタッチペン操作に対応）。ポーズメニューの「操作」ページにある **対話型ニンテンドーDS 図** からワンクリックで割り当て変更でき、ポーズメニューは **6 言語**（英語［既定］・フランス語・イタリア語・日本語・スペイン語・ドイツ語）に対応。
- **実績・Discord・Android v1：** 6 言語のセーブ別実績と RecompLauncher 連携 **Recomp Achievements**（`RL_SESSION`）、Discord ステータス表示（常時有効、IE1・IE2 とも場所と試合スコアに対応）、BPS パッチ形式の MOD、そして 6 言語対応の単一 **Android v1** ホストアプリ（`io.github.nassct.ierecomp`、`.iemod` モジュール読み込み、SAF による `.zip` バックアップ対応、[`ANDROID.md`](../development/ANDROID.md)）。

> [!NOTE]
> **制限。** 3D はプロセッサーが 16 行単位の水平ストリップで描きます（自動で 1〜4 スレッド、`NTR_3D_THREADS` で最大 16）。負荷は倍率の 2 乗で増えるため、×6 以上は高性能な CPU が必要です。SMAA、FXAA、FSR 1 には `SDL_GPU`（Vulkan、Direct3D 12、または MSL 2.3 による Metal）が必要です。ワイドスクリーンは全カートリッジでエンジン A の 3D、GX `BOX_TEST`、`Sprite3D_IsOnScreen` を広げますが、2D は 4:3 のままで、それ以外の ARM 側カリング対象は左右に表示されないことがあります。詳しくは（英語）[`GRAPHICS.md`](../graphics/GRAPHICS.md)。

## 操作

ポーズメニュー：Esc。早送り：Tab（長押し）または F2。クイックセーブ：F5 で保存、F9 で読み込み。巻き戻し：R（長押し）。
フルスクリーン：F11。すべての操作は英語の [README](../../README.md#controls) とポーズメニューの「操作」ページ（対話型 DS 図付き）にあります。
