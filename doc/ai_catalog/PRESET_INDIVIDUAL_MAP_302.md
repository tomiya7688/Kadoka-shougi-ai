# Preset と個体の対応表（#302 と #505 の照合）

- 目的: 技術 Preset（[PRESET_CONTRACT_V1](../ai/PRESET_CONTRACT_V1.md)）と、Issue カタログ（[ISSUES_356-302](ISSUES_356-302.md)）の公式 AI（個体）との対応を一覧にし、食い違いの直す先を示します。
- 状態: 作成中
- 最終確認日: 2026-12-28
- 関連: 親 [#302 全AI手法を再利用可能なPreset / Templateとして公開する](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/302)、台帳 [#505 全AI設計再監査](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/505)

> 要約: 技術 Preset 19 行と個体の参照を照合しました。個体の多くは、汎用 Preset との分離を「未チェック」のまま持ちます。食い違いは 22 件あり、#302 側が 20 件（カタログの #302 の状態記述、契約の技術一覧の欠け、個体が参照する汎用 Preset の未登録）、#505 側が 2 件（#331 の分離行の欠け、「まだない世界」の項目の欠け）です。この文書は対応と食い違いの記録だけで、コードと契約は変えません。

## 見方

- 「契約の状態」は PRESET_CONTRACT_V1 の記述（2026-12-20）とコードに基づきます。「未登録」は、内蔵カタログ（`tools/preset_catalog/cli/preset_cli.cpp`）に無い手法です。
- 「個体」は、ISSUES_356-302 の節で Preset または汎用 Preset を参照する公式 AI の番号です。
- 「直す対象」は、食い違いを直す Issue の番号です。#302 は Preset の契約とカタログの記述、#505 は個体の設計の記述を直します。

## 対応表

| No. | 技術 Preset | 契約の状態 | 対応する個体 | 分離行 | 食い違い | 直す対象 |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | Alpha-Beta | 登録済み（learning: none） | #305、#313（候補） | #305 に分離行あり（未チェック） | なし | — |
| 2 | MCTS / PUCT | 登録済み（trainable。学習の接続は #210 で未接続） | #312（PUCT 比較）、#313（候補） | なし（比較と候補の参照のみ） | なし | — |
| 3 | MuZero / World Model | 未登録（#221） | #331（潜在 World Model） | なし | あり（F1） | #505 |
| 4 | CFR / Deep CFR | 未登録（#229、#230） | #309 | #309 に分離行あり（未チェック） | なし | — |
| 5 | TD / Policy-Value（学習 family 共通 Trainer） | 未登録（#211） | 参照なし | — | なし | — |
| 6 | NNUE | 未登録（#244） | #305 | #305 に分離行あり（未チェック） | なし | — |
| 7 | Transformer / Game Sequence Model | 未登録（#245） | #315 | #315 に分離行あり（未チェック） | なし | — |
| 8 | Distillation | 未登録（#241） | #313（中核ループ） | なし（参照のみ） | なし | — |
| 9 | Quality-Diversity | 技術一覧にある。Issue 番号なし | 参照なし | — | あり（S6） | #302 |
| 10 | confidence routing | 技術一覧にある。Issue 番号なし | 参照なし | — | あり（S6） | #302 |
| 11 | Gumbel AlphaZero / Gumbel MuZero | 未登録（#232）。技術一覧に名前なし | #312 | #312 に分離行あり（未チェック） | あり（S7） | #302 |
| 12 | Expert Iteration | 契約に項目なし | #313 | 汎用 Expert Iteration Preset との分離行あり（未チェック） | あり（S8） | #302 |
| 13 | Privileged Teacher | 契約に項目なし | #316 | 汎用 Privileged Teacher Preset との分離行あり（未チェック） | あり（S8） | #302 |
| 14 | Retrieval / Episodic Memory | 契約に項目なし | #314 | 汎用 Retrieval / Episodic Memory Preset との分離行あり（未チェック） | あり（S8） | #302 |
| 15 | Failure-driven / Adversarial Learning | 契約に項目なし | #310 | 汎用 Failure-driven Preset との分離行あり（未チェック） | あり（S8） | #302 |
| 16 | Distributional / Risk-aware | 契約に項目なし | #308 | 汎用 Distributional/Risk Preset との分離行あり（未チェック） | あり（S8） | #302 |
| 17 | Opponent Modeling | 契約に項目なし | #307 | 汎用 Opponent Modeling preset との分離行あり（未チェック） | あり（S8） | #302 |
| 18 | Student of Games | 契約に項目なし | #304 | 「Preset との分離」の行あり（未チェック） | あり（S8） | #302 |
| 19 | まだない世界（Named Official AI） | 契約で公式 AI の例として挙げる | 項目なし（356〜302 の範囲に無い） | — | あり（F2） | #505 |

## 食い違い一覧

### #302 側（20 件）

- S1 〜 S6（#302 のカタログ節 `doc/ai_catalog/ISSUES_356-302.md` の記述）
  - S1: 完了条件の「Technique ID と Official AI ID の分離」「untrained からの training」「GUI/CLI/config」「lightweight / heavy」「custom AI の AI Pool 登録」「公式 AI の参考 Preset の export」が「未実装」と書かれています。契約（2026-12-20）とコードには実装があります（`tools/preset_catalog/`、`tools/preset_training/`、`ui/preset_select/`、`tools/preset_catalog/cli/preset_cli.cpp`）。この 6 件は、実装場所とテストを付けて状態を直します。（6 件）
  - S2: 実装場所の `tools/ai_package/` は誤りです。実際は `ai_package/include/kadoka/ai_package/preset_manifest.hpp` です。
  - S3: 「compatible games の項目は確認できず」と書かれていますが、`preset_manifest.hpp` には `compatible_games` と `required_capabilities` があります。
  - S4: 「reset は確認できず」と書きつつ、完了条件は [x] です。`PresetCheckpointStore::reset()`（`tools/preset_checkpoint/include/kadoka/preset_checkpoint/preset_checkpoint_store.hpp:136`）があるため、記述を揃えます。
  - S5: 状態は「作成中」、最終確認日は 2026-12-17 で、契約（2026-12-20）より古いままです。
- S6: 契約の技術一覧（二層構造）にある Quality-Diversity と confidence routing に、対応する Issue 番号がありません。（2 件）
- S7: Gumbel が二層構造の技術一覧にありません。未実装の一覧には #232 があります。
- S8: 個体（#304、#307、#308、#310、#313、#314、#316）が参照する汎用 Preset のうち、契約に項目が無いものがあります。Expert Iteration、Privileged Teacher、Retrieval / Episodic Memory、Failure-driven、Distributional / Risk-aware、Opponent Modeling、Student of Games の 7 件です。契約に加えるか、既存の技術へ対応づける必要があります。（7 件）

### #505 側（2 件）

- F1: #331 は潜在 World Model を使いますが、汎用 World Model Preset との分離行がありません。契約は「World Model は誰でも使える」としています。（1 件）
- F2: 「まだない世界」は契約で公式 AI の例として挙げられていますが、ISSUES_356-302 の範囲には項目がありません。#205 の台帳で扱うかを決めます。（1 件）

## 未解決点

- 分離行の「未チェック」（表の 1、4、6、7、11 〜 18 の行）は、個体の設計レビューを #505 で行うまで未実装のままです。
- 内蔵カタログの登録は alpha-beta と mcts-puct の 2 件だけです。残りの手法の登録は、#221、#229、#230、#232、#241、#244、#245 で扱います。
- 学習器との接続（#210）と学習テンプレートの登録（#66）は未実装です。
- 賢者メリースライムは、ISSUES_356-302 の範囲外のため、この表には含めません。
