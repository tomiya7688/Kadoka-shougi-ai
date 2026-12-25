# かたいやつ Full Engine 統合 v1

- 目的: 公式AI「かたいやつ」の Full Engine の統合点（設定値・着手選択・manifest 生成）を定め、依存せずに作れる部分を実装の範囲として明記します。
- 状態: 一部実装（統合点・設定検査・manifest 生成・テスト済み、CMake に登録済み）。同じ kadoka_shogi_katai 内に、1局対局の核（`katai_game`）と Risk Search の変換（`katai_risk`）も入りました（[KATAI_ENGINE_V1](KATAI_ENGINE_V1.md)）。ただし Full Engine への組込みは未実装です。risk・fusion の組込みは #199 の仕様（未決）待ち、探索・USI・league 登録は依存先待ちです（各節の「依存」を参照）。
- 最終確認日: 2026-12-25
- 親ページ: [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)
- 関連Issue: #200（本体）、#15（評価I/F）、#199（Katai 用 Score Fusion）、#498（接続仕様レビュー）

> **この文書は日本語正本（canonical document）です。**

## 要約

かたいやつは、最善手を当てるAIではなく、危険な手を除外するAIです。Full Engine は次の順で1手を選びます。

```text
Position
  → legal move generation（呼び出し側）
  → BadMoveEvaluator（評価器。v1 の参照は RuleBasedBadMoveEvaluator）
  → optional Risk Search（未接続）
  → Katai Score Fusion（未接続）
  → unsafe filtering（閾値未満の有効な手）
  → safest / least-bad selection
  → optional normal-value tie break（未接続）
  → move
```

今回実装したのは、評価器から手を選ぶ統合点 `select_katai_move`、設定値 `FullEngineConfig` とその検査、そして Full 層 manifest を作る `build_full_engine_manifest` です。全候補が危険でも投了せず、least-bad の手を返します。

## 実装の範囲（kadoka_shogi_katai）

| 対象 | 実装 | 場所 |
| --- | --- | --- |
| 設定値 `FullEngineConfig` と検査 | 実装済み | `tools/katai/include/kadoka/katai/full_engine.hpp` |
| 設定の文字列 map（hash の入力） | 実装済み | `to_config_map` |
| 着手選択 `select_katai_move` | 実装済み（評価器 1 つ・risk と fusion は無し） | 同上 |
| 着手理由 `SelectionReason` | 実装済み（4種） | 同上 |
| Full 層 manifest `build_full_engine_manifest` | 実装済み（orchestrator と evaluation の構成要素） | 同上 |
| テスト | 実装済み（`katai_full_engine_test`） | `tests/katai_full_engine_test.cpp` |

### 設定値

`FullEngineConfig` は次の3項目を持ちます。

| フィールド | 既定値 | 制約 |
| --- | --- | --- |
| `profile` | `deterministic` | v1 は `deterministic` のみ（randomizer は未実装） |
| `evaluator_name` | `rule_based_material_loss` | 空でないこと。渡された評価器の `name()` と一致しなければ拒否 |
| `safety.unsafe_threshold` | 0.5 | [0, 1] の有限値（既存の `SafetySelectionConfig` の既定に合わせる） |
| `safety.min_confidence` | 0.0 | [0, 1] の有限値（既存の既定に合わせる） |

新しく決めた数値はありません。既定値はすべて既存の `SafetySelectionConfig` と参照評価器（`RuleBasedBadMoveEvaluator`）の既定です。

### 着手選択の規則

1. 設定を検査し、評価器名が一致することを確かめる。違えば `invalid_argument`。
2. 合法手が無ければ着手を作らず `no_legal_move` を返す。投了の判断は呼び出し側に任せる。
3. 評価器で合法手ごとの評価を得て、契約（件数・順序・値域）を検査する。
4. 安全手選択（`select_safe_move`）で、`confidence >= min_confidence` の有効な手の中から、`badness < unsafe_threshold` の最小の手を選ぶ。無ければ有効な手の中で badness 最小（least-bad）。同点は入力順。
5. 有効な評価が1つも無ければ、信頼度の下限を外して least-bad を選ぶ（`low_confidence_fallback`）。

| `SelectionReason` | 意味 |
| --- | --- |
| `safe_candidate` | 閾値未満の有効な手を選んだ |
| `least_bad_fallback` | 全候補が閾値以上のため、least-bad を選んだ |
| `low_confidence_fallback` | 信頼度の下限を満たす評価が無く、下限を外して選んだ |
| `no_legal_move` | 合法手が無い。着手は無い |

手5の扱いは、「投了しない」原則と既存の `select_safe_move` の `nullopt` 戻りを両立させるための本設計の判断です。下限を外すと有効な評価が必ず1つ残るため、合法手がある局面では必ず手を返します。

### manifest

`build_full_engine_manifest` は Full 層（`layer = full`）の manifest を作ります。

- 構成要素: `orchestrator`（識別子 `katai_full_engine`）と `evaluation`（識別子は評価器名）。版は `1.0.0`。
- `config` は `to_config_map` の結果（`profile`・`evaluator`・`unsafe_threshold`・`min_confidence`）。`config_hash` は既存の `refresh_config_hash` で計算する。
- 閾値や評価器を変えると `config_hash` が変わるため、評価器・risk・fusion 設定の再現性を hash で確かめられます。
- `package_version` が空なら検査で拒否します。

## 未実装（依存つき）

次の項目は、依存先が無いため今回は実装していません。設計の位置づけだけを記録します。

| 項目 | 状態 | 依存 |
| --- | --- | --- |
| RiskSearchStrategy の接続 | 未実装（依存: Core の応手探索と、応手ごとの評価を作る処理） | `doc/training/RISK_SEARCH_STRATEGY_V1.md`、Core の探索 |
| Katai 用 Score Fusion（badness・risk・collapse の統合） | 未実装（依存: risk の接続、#199 の仕様） | #199、`doc/training/SCORE_FUSION_V1.md` |
| 勝機検証・normal value の tie-break | 未実装（依存: Core の評価値、#379 の辞書順目的関数） | Core の評価、#379 |
| 学習 Evaluator（#198） | 未実装（依存: 学習パイプライン） | #198、`doc/training/BAD_MOVE_LABEL_GENERATOR_V1.md` |
| 玉周辺の守備変化の特徴 | 未実装（`BAD_MOVE_EVALUATOR_V1.md` の後続Issue） | 後続Issue |
| randomizer と seed の保存 | 未実装（v1 は deterministic のみ） | `NearBestRandomizer` の接続、seed の保存先（#498 で未確定） |
| USI 統合（`go` で本エンジンを返す） | 未実装（依存: Core の探索、#498 の接続仕様の承認） | `doc/specifications/KADOKA_USI_ENGINE.md` |
| 時間制御・キャンセル | 未実装（依存: USI 統合） | `doc/specifications/USI_MATCH_RUNNER.md` |
| AI Package の生成（artifact 化） | 未実装（依存: AI Package の生成手順。manifest 生成は済み） | `doc/specifications/AI_PACKAGE_*` |
| league participant 登録 | 未実装（依存: #498 の承認、#201 の Profile） | `tools/kadoka_best/include/kadoka/best/participant_registry.hpp` |
| 1局の対局 smoke | 核は実装済み（`katai_game`、固定 sfen・固定 seed。[KATAI_ENGINE_V1](KATAI_ENGINE_V1.md)）。Full Engine 経由の smoke は未実装（依存: Full Engine への組込み、USI 統合） | 上記すべて |

今回の deterministic smoke は、参照評価器を `startpos` に当てた決定性（同じ入力で同じ手）と、全候補危険時・信頼度不足時の fallback の検査までです。Full Engine 経由で1局を指す smoke ではありません。

### 仕様不足（#200）

- Katai 用 Score Fusion（#199）: 欠損 head（risk・collapse）を「安全」と誤認しない具体規則、同点の扱い、catastrophe gate の閾値が Issue と設計書に無いため、未実装です。`tools/score_fusion/` の汎用加重平均は既存のまま、Katai 用の組み方は決めていません。
- USI 統合・時間制御・league 登録: #498 の接続仕様の承認待ちのため、未実装です。
- AI Package の artifact 生成: 生成手順が設計書に無いため、未実装です（manifest 生成は済み）。
- 勝機検証（強制勝ち・証明勝ちと推定攻撃の区別）: Issue の「勝機検証」が、Core の評価値と #379 の辞書順目的関数に依存するため、未実装です。

## 検証

`katai_full_engine_test` は次を検査します。

- 既定設定が有効で、config map の値が `0.5` と `0` になること。
- 不正なプロファイル・空の評価器名・NaN や範囲外の閾値を拒否すること。
- 閾値未満の唯一の手を `safe_candidate` で選ぶこと。全手危険なら `least_bad_fallback` で最小の手を選ぶこと。同点は入力順であること。
- 信頼度不足で `low_confidence_fallback` になり、手を返すこと。
- 合法手が無ければ `no_legal_move` で手を作らないこと。評価器名の不一致を拒否すること。
- 参照評価器で `startpos` を2回評価し、同じ手と理由になること。
- manifest が検査を通り、直列化・復元後も `config_hash` が一致すること。閾値を変えると hash が変わること。
- `package_version` が空なら拒否すること。
