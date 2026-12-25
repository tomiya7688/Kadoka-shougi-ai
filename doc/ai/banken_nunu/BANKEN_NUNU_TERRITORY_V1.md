# 番犬ヌーヌー Opening Territory v1

- 目的: 番犬ヌーヌーの縄張り（Opening Territory）の意味・状態遷移・境界・学習データの出所・比較方法を、実装前に確定します。
- 状態: v1 仕様（一部は仮の値で、実測後に定義します）
- 最終確認日: 2026-12-23
- 関連: [番犬ヌーヌー（Issue #202）](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/202)、[OpeningProvider（#74）](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/74)、[設計書の目次](../../README.md)

## 要約

番犬ヌーヌーは、定跡の形を「縄張り」として決め、その内部と境界を深く学習する専門 AI です。縄張りは `OpeningTerritory`（正規経路・anchor・許される変化・手数の上限）で表します。対局中の局面は `TerritoryState`（ROUTE / IN_TERRITORY / NEAR_TERRITORY / OUT_OF_TERRITORY）に分類します。相手が定跡から外れても、familiarity（信頼度）の段階で専門モデルの継続・比較・fallback を決めます。定跡へ盤面を戻す判定はしません。学習データには provenance（出所）タグを付けます。コードは `tools/banken_nunu/banken_nunu_territory.py` にあり、ゲーム非依存（局面と着手は文字列）です。

## 基本思想

縄張りは「目標局面」ではなく「専門知識が有効な領域」です。専門モデルの目的は anchor への回帰ではなく、通常の勝敗や評価の改善です。定跡ブックは学習空間を狭めるための入口で、暗記を目的にしません。

## OpeningTerritory

| フィールド                 | 意味                     |
| --------------------- | ---------------------- |
| `territory_id`        | 縄張りの識別子                |
| `game_id` / `ruleset` | ゲームとルールの識別子            |
| `canonical_routes`    | 正規の定跡経路（着手の列）。1 本以上    |
| `anchor_positions`    | 専門学習の起点となる局面の識別子。1 つ以上 |
| `allowed_variations`  | 正規として扱う変化の経路           |
| `max_opening_ply`     | 定跡として扱う最大手数（0 以上）      |

手数だけでは縄張りを判定しません。経路が正規の接頭辞か、局面が anchor に一致するかで判定します。一致の種類は次の 4 つを区別します。

- `EXACT_ROUTE`: 経路が正規経路（または許される変化）の接頭辞
- `EXACT_POSITION`: 局面が anchor と一致
- `TRANSPOSITION`: 別経路から同型へ合流し、anchor と同型
- `NEAR`: 縄張りの近傍（anchor からの距離と学習データの visit で判定）

## 信頼度（familiarity）

信頼度は、anchor からの手数の距離と、学習データで同じ局面が visit された回数から決定的に求めます（learned OOD detector は使いません）。

```text
距離の分   = max(0, 1 - distance / max_distance)
coverage の分 = min(1, visits / min_coverage)
score      = 距離の分 × coverage の分（小数 6 桁）
```

段階は `score >= high_threshold` で HIGH、`score >= low_threshold` で MEDIUM、それ未満で LOW です。既定値（high 0.8、low 0.4、max_distance 4、min_coverage 10）は仮の値で、#202 の実測後に定義します。

## 状態遷移

判定は観測ごとに行い、定跡へ戻す遷移を作りません。

| 条件                          | 状態                            | 一致                             |
| --------------------------- | ----------------------------- | ------------------------------ |
| 正規経路の上（手数が上限以内）で anchor 未到達 | ROUTE                         | EXACT_ROUTE                    |
| 正規経路の上で anchor に到達          | IN_TERRITORY                  | EXACT_POSITION / TRANSPOSITION |
| 逸脱後、信頼度 HIGH、anchor に合流     | IN_TERRITORY                  | EXACT_POSITION / TRANSPOSITION |
| 逸脱後、信頼度 HIGH、anchor 未到達     | NEAR_TERRITORY                | NEAR                           |
| 逸脱後、信頼度 MEDIUM              | NEAR_TERRITORY（fallback 比較あり） | NEAR                           |
| 逸脱後、信頼度 LOW                 | OUT_OF_TERRITORY              | NONE                           |

- ROUTE は、経路が一度でも逸脱した後には再び現れません。`TerritoryTracker` は、この不変条件を履歴で確かめます（違反は `RuntimeError`）。
- 手数が上限を超えた正規経路は ROUTE になりません。

## 相手が定跡を外した場合の境界

```text
canonical route
  ↓ 相手の逸脱
信頼度の判定
  ├ HIGH   → IN / NEAR として専門モデルを続ける
  ├ MEDIUM → NEAR として専門モデルを使い、fallback の候補を比較して記録する
  └ LOW    → OUT として fallback を使う
```

既定の選択は次のとおりです。

- ROUTE: 定跡ポリシー（OpeningPolicy）。候補が無ければ専門モデル。
- IN / NEAR: 専門モデル。合法手にない時は fallback。
- OUT: fallback。fallback が無い時は失敗にし、既定の着手で代用しません。
- MEDIUM の比較: 両方の候補を記録します。既定では専門モデルの候補を選びます（比較の選び方は #202 の分割 7 で決めます）。

fallback は固定の AI に依存させず、`MoveSource`（`select_move(position_id, legal_moves)`）の I/F で差し替えます。fallback を使った割合は benchmark で必ず記録します。

## anchor-start 学習

- anchor の局面のスナップショットから self-play を大量に生成します（第一級の方式）。
- 実対局には経路の走査があるため、一定割合は初期局面から通しで生成します。配分は `split_generation_counts` で決めます（anchor 起点の既定は 70%、仮の値（#202））。
- 分岐は学習時だけ探索に揺らぎを入れます（root randomization、top-k、opponent diversity、seed、branch depth）。評価時は決定的な profile を使います。
- 分岐の seed は `derive_branch_seed`（基準 seed・縄張り・anchor・分岐番号の sha256）で決めます。

## 逸脱の mining と bucket

相手が定跡から外れた局面を、専用の Dataset として集めます。`classify_deviation` で次の 3 つに分けます（定義は暫定で #202）。

- `canonical`: 許される変化の中にある逸脱
- `counter`: 許される変化の外で、専門側が咎めた逸脱
- `weird`: 許される変化の外で、咎められなかった逸脱

対象は、逸脱した局面、咎められた・咎められなかった局面、縄張りの境界付近、fallback へ移った局面です。

## provenance（出所タグ）

学習データには次のタグを付けます（`PROVENANCE_KEYS`）。

`territory_id`、`anchor_id`、`route_id`、`generation`、`opponent`、`source`（self / league / external）、`deviation_ply`（逸脱しなければ -1）、`territory_state_at_start`、`familiarity`、`seed`、`config_hash`（生成設定を正規化した JSON の sha256）。

- 辞書は `parse_provenance` で必須キーと形式を検査します。
- 専門 Dataset への採用は `is_admissible_for_specialist` で決めます。自己対局とリーグのデータは採用します。外部データは承認があった時だけ採用します。
- 共有 Dataset Pool（#197）を使っても、番犬の Recipe は独立させます。

## #74 OpeningProvider との境界

- OpeningProvider（`tools/opening_provider`）は、現局面で定跡候補を返す汎用部品です。
- 番犬ヌーヌーは、どの定跡領域を専門とするかを定義し、その領域から集めたデータで専門モデルを学習し、領域の内外を認識して着手を決めます。
- OpeningProvider だけで番犬ヌーヌーを実現したことにはしません。OpeningProvider は、OpeningPolicy（ROUTE 用）の候補源として再利用できます。
- OpeningProvider との接続（anchor と route の取り込み adapter）は、#202 の分割 2 で作ります。

## 比較方法

次の 4 つを比べ、「定跡ブックのおかげか、専門学習が効いたか」を分けます。

1. 全局面を通常学習した同じ基礎 architecture
1. OpeningProvider だけを追加したもの
1. 番犬ヌーヌー
1. 縄張りの異なる番犬ヌーヌー同士

評価指標は `EVALUATION_METRICS` に定義します（in / near / out の勝率、canonical 経路の完走率、逸脱への応答、fallback 使用率、coverage、branch diversity、未見の分岐・相手への性能、一般の勝率、推論時間とメモリ）。閾値は実測後に定義します。

## ゲーム非依存の境界

コアは局面と着手を不透明な文字列として扱います。将棋の定跡名・合法手生成・SFEN には依存しません。将棋の adapter は後続 Issue で作ります。オセロ等の初動固定が強いゲームへの転用は、同じコアで anchor と経路を与えることで行います。

## C++ への接続（#202 の未接続部分）

接続の口は CMake の実行ファイル `kadoka_banken_nunu_bridge` です。行はタブ区切りで、標準入力と引数で渡します。2026-12-22 時点の実装状況は次のとおりです。

- Python 側（定跡の動作）: `tools/banken_nunu/opening_bridge.py` が実装済みです（分割 2）。
- C++ 側: `tools/banken_nunu/bridge/`（実行ファイル `kadoka_banken_nunu_bridge`、試験 `tests/banken_nunu/banken_nunu_bridge_test.cpp`）を実装済みです（分割 2）。
- 登録の Python 側: `tools/banken_nunu/registry_bridge.py` は実装済みです（分割 4 で dataset-add、分割 8 で model-add）。

| 動作                           | 入力                                 | 出力                                       | C++ の呼び出し先                                                   |
| ---------------------------- | ---------------------------------- | ---------------------------------------- | ------------------------------------------------------------ |
| `opening <book.tsv>`         | 標準入力: 局面の識別子の行                     | 局面ごとに候補の行 `usi TAB 信頼度 TAB 重み` の列と `END` | `InMemoryOpeningProvider::add`・`OpeningProvider::candidates` |
| `dataset-add <registry_dir>` | 標準入力: 13 項目の行（`DATASET_FIELDS` の順） | `added` / `exists`                       | `DatasetRegistry::add`                                       |
| `model-add <registry_dir>`   | 標準入力: 13 項目の行（`MODEL_FIELDS` の順）   | `added` / `exists`（同じ ID と版で内容が違えば失敗）    | `LocalModelRegistry::add`・`get`                              |

- `opening` の定跡の行は `局面の識別子 TAB SFEN TAB USI TAB 信頼度 TAB 重み` です。USI は SFEN の局面で合法か確かめ、違えば失敗します。
- 失敗は標準エラーと終了コード 1 です。項目数の誤り・範囲外の値・不明な用途は失敗にします。
- 登録の対応は次のとおりです。Recipe の `source_type` は外部データを含めば `external`、無ければ `self_play`（リーグは自己生成として扱う）。`dataset_id` は設定 hash の先頭 16 桁（表示用の長さ。仮の値: #202）。生成元・対戦相手は空です。Package の `model_id` は機械 ID、`source_kind` は `user_trained`、`artifact_sha256` はパッケージ JSON のハッシュです。

## 状態名と用語の決定（#202 の矛盾）

Issue のコメント（2026-12-16）は CORE / FRINGE / OUTSIDE と TerritoryConfidence を使い、本文は ROUTE / IN / NEAR / OUT と familiarity を使います。精度が高くなる方を選びます。

- 状態: ROUTE / IN_TERRITORY / NEAR_TERRITORY / OUT_OF_TERRITORY を採ります。ROUTE（正規経路上）は 3 ゾーンに無い情報で、経路の不変条件の検査に使うためです。退けた案は CORE / FRINGE / OUTSIDE の 3 ゾーンです（ROUTE を表せず、既存の実装とテストに合わないため）。ゾーンが必要な評価は、IN を CORE、NEAR を FRINGE、OUT を OUTSIDE に対応させて使えます（仮の対応: #202）。
- 用語: familiarity を採ります。既に距離と visit の 2 入力で決定的に実装・検査済みだからです。退けた案は TerritoryConfidence で、入力（anchor 到達・逸脱距離・特徴量距離・分岐の深さ）の一部が未実装のため、精度を確かめられません。特徴量距離などは実装後に familiarity の入力へ追加します（#202）。

## 後続 Issue への分割（#202）と実装状況

実装状況は 2026-12-22 に、リポジトリ内のファイルを確かめて書きました。「実装済み」は、ファイルと試験の両方がある時だけに使います。

| 分割  | 内容                                            | 実装                                                                                                                                                                                                                                                                                                                                                                                          |
| --- | --------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 1   | OpeningTerritory / TerritoryTracker の I/F     | 実装済み: `tools/banken_nunu/banken_nunu_territory.py`（試験: `tests/banken_nunu/banken_nunu_territory_test.py`）                                                                                                                                                                                                                                                                                   |
| 2   | anchor / route の取り込みと OpeningProvider adapter | 一部実装: Python 側 `tools/banken_nunu/opening_bridge.py`（`OpeningBookEntry`・`book_to_tsv`・`tune_entries`・`OpeningBridge`。試験: `tests/banken_nunu/opening_bridge_test.py`）。C++ bridge（`tools/banken_nunu/bridge/`、`opening` 動作・USI の合法性検査・試験あり）も実装済み。ROUTE 用の `OpeningPolicySource`（候補から合法手の最良の 1 手を選ぶ MoveSource）も実装済み（分割 2 の追補）。route の SFEN 展開は未実装（「分割 2 の未完了」）                                |
| 3   | anchor-start / deviation self-play 生成計画       | 一部実装: 生成計画の純粋な部分（`split_generation_counts`・`derive_branch_seed`・`BranchProfile`・`build_generation_plan`・`tune_anchor_ratio`）は `tools/banken_nunu/anchor_selfplay.py`（試験: `tests/banken_nunu/anchor_selfplay_test.py`）。runner への接続は未実装（`tools/usi_match/usi_match.py` の `run_match` は開始局面を受けない）                                                                                              |
| 4   | Territory Dataset Recipe / provenance         | 実装済み: `tools/banken_nunu/territory_dataset.py`（provenance の検査・採用可否・逸脱の分類・Recipe。試験: `tests/banken_nunu/territory_dataset_test.py`）、`tools/banken_nunu/registry_bridge.py`（登録の行と呼び出し）、C++ の `dataset-add`（`tools/banken_nunu/bridge/src/registry_bridge.cpp`、試験: `tests/banken_nunu/registry_bridge_test.py`）。以前の「実装済み」の記述（`banken_nunu_territory.py` に provenance があるという記述）は誤りで、分割 4 で作り直した |
| 5   | SpecialistModel 学習                            | 実装済み: `tools/banken_nunu/specialist.py`（学習データの重み・学習器を注入する `train_specialist`・成果物の sha256・重みの自動調整の入口 `tune_bucket_weights`。試験: `tests/banken_nunu/specialist_test.py`）。学習器の実体は既存の学習の仕組みを呼ぶ口で、ここでは作らない                                                                                                                                                                                        |
| 6   | familiarity / OOD 境界                          | 実装済み: 決定的な scorer と段階（`banken_nunu_territory.py` の `familiarity_score`・`level_of`）、coverage の集計（`tools/banken_nunu/coverage.py` の `count_visits`・`coverage_summary`・`make_observation`）、信頼度しきい値の調整の入口（`tune_familiarity_threshold`）。試験: `tests/banken_nunu/coverage_test.py`                                                                                                                |
| 7   | Full Engine / fallback 統合                     | 実装済み: `tools/banken_nunu/engine.py`（`choose_move`・`MoveChoice`・`select_with_profile`・`ProfiledSpecialist`・`MoveStats`・`BankenNunuEngine`・`start_moves_for_job`。試験: `tests/banken_nunu/engine_test.py`）。runner への接続は `tools/usi_match/usi_match.py` の `run_match`・`run_pair` の `start_moves`（任意の引数）。                                                                                         |
| 8   | BankenNunu Package                            | 実装済み: `tools/banken_nunu/package.py`（`BankenNunuPackage`・`package_json`・`package_sha256`・`model_values`。試験: `tests/banken_nunu/package_test.py`）、`registry_bridge.register_model`（model-add の呼び出し）、C++ の `model-add`（`add_model_row`・`run_model_add`。試験: `tests/banken_nunu/registry_bridge_test.py` の `ModelAddBridgeTest`）                                                                |
| 9   | 専用 benchmark / Champion gate                  | 実装済み: `tools/banken_nunu/benchmark.py`（`BenchmarkRecord`・`record_from_game`・`count_wins`・`summarize_benchmark`・`gate_decision`・`GateThresholds`・`tune_gate_threshold`。試験: `tests/banken_nunu/benchmark_test.py`）。リーグの games.jsonl と区分・fallback の数を結び付ける caller は未実装（後続）                                                                                                                     |

本 v1 の制約（2026-12-22 時点）:

- `OpeningBridge` は実行ファイル（`kadoka_banken_nunu_bridge`）を与えた時に動きます。Python の試験は試験用の bridge で行い、C++ 側は `banken_nunu_bridge_test` で検査します。
- 分割 3 の学習時の分岐の揺らぎ（top-k・root randomization）は、`engine.select_with_profile` と `ProfiledSpecialist` で専門モデルの選択に反映します。既存の対局 runner（USI）には探索の top-k を指定する口が無いため、runner へは開始局面（anchor への経路）だけを渡します（`start_moves`）。branch depth は未使用です（#202）。
- anchor への経路が実際に anchor へ到達するかは、局面の走査をしないため検査していません。caller が保証します（#202）。
- 閾値・件数・割合（信頼度、距離、visit、anchor 起点の割合、同一棋譜の上限、学習時の top-k など）は、すべて仮の値（#202）です。

## 分割 4 の仕様（#202、決定）

- 承認: 主担当 / 承認日: 2026-12-22
- 責務: 学習データの出所（provenance）を検査し、専門 Dataset の Recipe を作り、`dataset-add` で登録する。対局の生成はしない。
- provenance: キーは `PROVENANCE_KEYS`（11 項目）で、`parse_provenance` が検査する。source は self / league / external のいずれか。通しの件だけ anchor_id を空文字にできる。config_hash は小文字の sha256 の 16 進 64 桁。
- 採用: `is_admissible_for_specialist` は self と league を採用し、external は承認があった時だけ採用する。`build_recipe` は採用できない出所が混じれば失敗する（黙って捨てない）。採用が 0 件でも失敗する。
- 逸脱の分類: `classify_deviation` は、経路が許される変化（allowed_variations）の接頭辞なら canonical、それ以外で専門側が咎めたら counter、咎めなければ weird とする。咎めの判定は caller が `punished` で渡す（判定方法は分割 7 で接続する）。
- Recipe: dataset_id は生成設定 hash の先頭 16 桁（仮の値: #202）。search_config_hash は生成設定 hash、training_config_hash は学習設定 hash（学習設定が無い時は空の辞書の hash）。source_type は external を含めば external、無ければ self_play（リーグは自己生成として扱う）。generation は 0、role は training とする。
- 登録: `registry_bridge.run_registry_add` が `kadoka_banken_nunu_bridge dataset-add <registry_dir>` を呼び、標準入力に 13 項目の 1 行を渡す。C++ 側は同じ dataset_id で内容が同じなら `exists`、違えば失敗する。新規は `added`。
- 数値: 生成設定の数値は生成設定の辞書に入れ、hash で固定する。リーグ結果からの調整は分割 3 の `tune_anchor_ratio` と分割 9 の gate 集計で行う。

## 分割 5 の仕様（#202、決定）

- 承認: 主担当 / 承認日: 2026-12-22
- 責務: 専門 Dataset の対局から、区分ごとに重みをつけた学習データを作り、学習器を呼んで SpecialistModel の成果物と hash を記録する。学習器の実体（GPU の学習）は既存の学習の仕組みを使い、この部品は口だけを持つ。
- 区分: route（逸脱していない対局）、canonical・counter・weird（逸脱の分類）。対局の区分は caller が `GameTrace` で渡す。
- 学習設定: `SpecialistConfig`（学習率・反復数・バッチ・区分ごとの重み）。数値は仮の値（#202）で、すべて設定の辞書に入れて `config_hash` で固定する。
- 学習器: `train_specialist` は学習器（samples・config・成果物の場所を受け取り成果物を書く関数）を注入する。学習データが空、または成果物が無い・空なら失敗する。成果物の sha256 を記録する。
- モデルの ID: `banken_nunu_specialist_<dataset_id>`、版は 1（仮の値: #202）。
- 自動調整: `tune_bucket_weights` は、リーグ対局の区分ごとの（勝ち数, 対局数）から、勝率が 0.5 以上の区分の重みを step（既定 0.1）だけ増やし、未満なら減らす。範囲は 0.1 から 4.0（仮の値: #202）。入力の設定は変えず、新しい設定を返す。

## 分割 6 の仕様（#202、決定）

- 承認: 主担当 / 承認日: 2026-12-22
- 責務: 学習データの対局から局面ごとの visit 回数（coverage）を集計し、縄張りの判定に渡す観測を作る。信頼度のしきい値の自動調整の入口を持つ。
- visit: 同じ対局で同じ局面は 1 回と数える（`count_visits`）。空の局面の識別子は拒否する。
- 観測: `make_observation` は visit 回数を counts から引く（無い局面は 0）。anchor からの距離は caller が渡す（負は拒否）。
- 要約: `coverage_summary` は、visit が `min_coverage` 以上の局面の数と割合（小数 6 桁）を返す。局面が 0 件なら割合は 0。
- 調整: `tune_familiarity_threshold` は、リーグ対局の HIGH と MEDIUM の（勝ち数, 対局数）から、HIGH の勝率が MEDIUM より高ければ high_threshold を step（既定 0.05）だけ下げ、低ければ上げる。範囲は 0.5 から 0.95（仮の値: #202）で、low_threshold 未満にはしない。どちらかの対局数が 0 なら変えない。
- 未実装: 特徴量距離と分岐の深さを familiarity の入力へ加えること（#202）。`max_distance`・`min_coverage` の調整は未実装（分割 9 の gate の結果を見て決める）。

## 分割 7 の仕様（#202、決定）

- 承認: 主担当 / 承認日: 2026-12-22
- 所在: 着手選択は `tools/banken_nunu/engine.py` に置きます。以前の記述（`banken_nunu_territory.py` に `choose_move` がある）は誤りでした。`banken_nunu_territory.py` は判定だけを持ち、着手は選びません。
- 部品: `MoveSource`（`select_move(position_id, legal_moves)` が手か None を返す）。専門モデル・fallback・定跡（ROUTE 用）はすべてこの I/F で差し替えます。
- 選択の順序（`choose_move`。合法手が空なら拒否）:
  - ROUTE: 定跡 → 専門モデル → fallback の順に、合法な手を使う。どれも無ければ失敗する。
  - IN / NEAR（比較なし）: 専門モデル。非合法・無しなら fallback。どちらも無ければ失敗する。
  - MEDIUM（fallback 比較あり）: 専門モデルと fallback の両方の候補を求め、`MoveChoice.comparison` に (専門, fallback) を記録する。選ぶ側は `medium_prefers`（既定は specialist）。その側が無ければ反対側を使う。
  - OUT: fallback だけを使う。fallback が無い・非合法なら失敗し、既定の着手で代用しない。
- 戻り値 `MoveChoice`: 手・出所（opening / specialist / fallback）・判定・fallback を使ったか・比較の候補。
- 逸脱後の ROUTE 禁止は `TerritoryTracker.observe` が守る（違反は RuntimeError）。1 局ごとに `BankenNunuEngine.new_game` で追跡を作り直す。
- 探索の揺らぎ: `select_with_profile(scores, position_id, profile)` は得点の上位 top_k 手（同点は手の文字列の昇順）に絞り、profile の root_randomization の確率で 2 位以下から選ぶ。乱数は `seed:局面` から作るため同じ入力は同じ手になる。評価時は `evaluation_profile`（揺らぎ 0・top_k 1）で最上位を選ぶ。専門モデルへは `ProfiledSpecialist`（得点関数と profile を束ねる MoveSource）で接続する。
- 開始局面: `start_moves_for_job` は anchor 起点の件に anchor への経路（空なら拒否）を返し、通しの件は None（runner の既定の開始）を返す。経路が anchor に実際に到達するかは検査しない（caller が保証する）。
- runner: `usi_match.run_match` と `run_pair` に任意の引数 `start_moves`（ペアごとの開始手列）を足した。指定が無ければ従来どおり乱数の開始局面を作る。件数がペア数と違えば ValueError にする。USI 側は top-k を指定できないため、揺らぎは専門モデルの選択側だけで反映する。
- 集計: `MoveStats` は手の出所の件数と `fallback_rate`（小数 6 桁）を数える。benchmark（分割 9）の入力にする。
- 数値（medium_prefers の既定・fallback の割合）は設定で与え、リーグ結果による調整は分割 9 の gate の集計で行う（この分割では自動調整の口を作らない）。

## 分割 3 の仕様（#202、決定）

- 承認: 主担当 / 承認日: 2026-12-22
- 責務: anchor 起点と初期局面からの通しの self-play の件数の配分、分岐ごとの seed、学習時と評価時の探索の揺らぎ（profile）を決める。対局の実行はしない。
- 件数の配分: `split_generation_counts(total, anchor_ratio)`。anchor 起点の件数は 総件数 × 割合 を四捨五入（0.5 は切り上げ）する。既定の割合は 0.7（仮の値: #202）。
- seed: `derive_branch_seed(base_seed, territory_id, anchor_id, branch_index)` は、JSON の配列の sha256 の先頭 8 バイトを 63 ビットに切り詰める。通しの件は anchor_id を空文字にする。
- 割り当て: anchor 起点の件は anchor の列へ循環して割り当てる。通しの件は anchor を持たない。
- 揺らぎ: 学習時は `BranchProfile`（root_randomization・top_k・branch_depth・opponent_diversity・seed）を使う。既定値は仮の値（#202）。評価時は `evaluation_profile(seed)` で決定的な profile（揺らぎ 0・top_k 1）を使う。
- 自動調整の入口: `tune_anchor_ratio` は、リーグ対局の anchor 起点と通しの（勝ち数, 対局数）から、勝率の高い側へ割合を step（既定 0.05）だけ動かし、bounds（既定 0.3 から 0.9）に収める。どちらかの対局数が 0 なら変えない。リーグ結果の集計は分割 9 以降で接続する（未実装）。
- 未接続: runner へ開始局面を渡す処理と、分岐の揺らぎ（top-k・root randomization）の探索への反映は未実装。

## 分割 2 の仕様（#202、決定）

- 承認: 主担当 / 承認日: 2026-12-22
- 責務: 定跡の行を C++ bridge に渡し、局面の識別子ごとの定跡候補を受け取る。OpeningProvider（`tools/opening_provider`）と同じ `name` / `candidates` の形で返す。
- 行（`OpeningBookEntry`）: `position_id`・`sfen`・`usi`・`confidence`・`weight`。空の項目、タブと改行を含む項目、0 から 1 の外の信頼度、負の重みは拒否する。
- TSV: 並びは（`position_id`, `usi`）の昇順。数値は小数 6 桁。同じ（`position_id`, `usi`）の組が 2 回あれば拒否する（C++ の置き換えに任せず、データの誤りとする）。
- bridge の呼び出し: `<command> opening <book.tsv>`。標準入力に局面の識別子を 1 行ずつ渡す。出力は局面ごとに、候補の行 `usi TAB 信頼度 TAB 重み` の列と `END` の 1 行。`END` の数が識別子の数と違えば失敗する。終了コードが 0 以外なら `OpeningBridgeError`。
- 合法手の検査: C++ 側の仕事。Python 側は SFEN から合法手を作らない。
- 待ち時間の上限: 30 秒（仮の値: #202。実測後に定義）。
- 信頼度と重みの更新（数値の自動調整の入口）: リーグ対局で得た（勝ち数, 対局数）から、`tune_entries` で次の式により求め直す。
  - 信頼度 = (勝ち数 + prior_wins) / (対局数 + prior_games)
  - 重み = 対局数 + prior_games（一度も指されていない行も 0 にしない）
  - 事前分布の既定は prior_wins = 1、prior_games = 2（仮の値: #202。リーグ対局で調整する）
  - リーグの結果を（勝ち数, 対局数）へ集計する部分は分割 9 以降で接続する（未実装）。
- 入力の行は変えない。更新は新しい行の列を返す。

## 分割 8 の仕様（#202、決定）

- 承認: 主担当 / 承認日: 2026-12-22
- 責務: 専門モデル・定跡・しきい値・fallback の参照を 1 つの Package にまとめ、その sha256 を model-add の `artifact_sha256` にする。登録の行の作成と呼び出しまでを担当し、学習・推論は担当しない。
- Package の内容（`BankenNunuPackage`）: 縄張りの識別子、専門モデル（`SpecialistModel` の ID・版・成果物の sha256）、定跡 TSV の sha256、fallback のモデル ID（無い時は空文字）、信頼度のしきい値、MEDIUM の比較で選ぶ側、利用条件、必要メモリ（MB）、必要スレッド数。
- 固定順 JSON: `package_json` はキーを並べ替え、区切りを詰めた JSON にする。`package_sha256` はその UTF-8 の sha256（小文字 64 桁）。同じ内容は同じ hash になる。
- 登録の値（`model_values`）: `model_id` は `banken_nunu_<縄張り>`、`model_type` は `banken_nunu_package`、`artifact_format` は `banken_nunu_json`（版 1）、`api_version` は 1、`source_kind` は `user_trained`、`source_reference` は専門モデルの `ID@版`、`runtime_id` は `kadoka_banken_nunu_cpu`、`artifact_sha256` は Package の sha256。版は caller が渡す（既定の値は作らない）。
- 検査: 識別子は英数字で始まり `. _ -` を含み、`..` を含まず 128 字以下（C++ の `valid_key` と同じ規則）。hash は小文字 64 桁。`min_threads` は 1 以上、`min_memory_mb` は 0 以上。`license` は空でなく、タブと改行を含まない。
- 登録: `registry_bridge.register_model` が 13 項目の行（`MODEL_FIELDS` の順）を作り、`kadoka_banken_nunu_bridge model-add` を呼ぶ。結果は `added` か `exists`。同じ ID と版で内容が違えば失敗する（C++ 側）。
- 未決定の値: `PACKAGE_RUNTIME_ID`・必要メモリ・必要スレッド数は仮の値（#202）。実測後に定義する。

## 分割 9 の仕様（#202、決定）

- 承認: 主担当 / 承認日: 2026-12-22
- 責務: リーグ対局の結果を番犬側の（勝ち数, 対局数）に集計し、区分（arm・縄張りの段階）ごとの集計と fallback の使用率を出し、Champion gate の合否を決める。gate の閾値はリーグ結果で更新できる入口を持つ。
- 入力: `BenchmarkRecord`（arm・bucket・番犬側の結果 win / loss / draw・fallback の手数・全手数）。games.jsonl の結果記号（a_win・b_win・draw）は `record_from_game` で番犬側の結果にする（番犬が a 側かを caller が渡す）。
- 集計: `count_wins` は勝ち数に win だけを数え、対局数には引き分けを含めて数える（usi_match の summarize の 0.5 点とは別）。`summarize_benchmark` は全体・arm ごと・区分ごとの（勝ち数, 対局数）と fallback の使用率（小数 6 桁、手数 0 なら 0.0）を返す。
- gate: `gate_decision` は、対局数が `min_games` 以上、勝率（小数 6 桁）が `min_win_rate` 以上、fallback の使用率が `max_fallback_rate` 以下の時に合格とする。落ちた理由はすべて書く。
- 既定値: `min_games` 16、`min_win_rate` 0.55、`max_fallback_rate` 0.3（いずれも仮の値: #202。実測後に定義する）。
- 自動調整の入口: `tune_gate_threshold` は、観測の（勝ち数, 対局数）の勝率が `min_win_rate` より高ければ step（既定 0.02）だけ上げ、低ければ下げる。範囲は 0.5 から 0.7（仮の値: #202）。対局数が 0 なら変えない。gate の基準を観測に追従させ、常に通る・常に落ちる状態を避けるための方式です（方式の是非は #202 の実測で見直す）。
- 未接続: `max_fallback_rate` と `min_games` の調整は未実装です。games.jsonl・区分・fallback の数を結び付ける処理（runner の出力の拡張か caller の結合）と、`tune_anchor_ratio`・`tune_familiarity_threshold`・`tune_bucket_weights`・`tune_entries` の呼び出しは後続です。
- 引き分けの扱い: 対局数に数えます。勝率の分母に含めるため、引き分けが多い時は勝率が下がります（gate の基準は実測後に見直します）。

## 分割 2 の追補（ROUTE 用の OpeningPolicySource、#202）

- 承認: 主担当 / 承認日: 2026-12-23
- 責務: 定跡の候補を `choose_move` の `opening`（ROUTE 用の MoveSource）へ接続する adapter。候補の供給源（`OpeningBridge` など）を包み、`select_move(position_id, legal_moves)` の形で返す。
- 選び方: 合法手に含まれる候補だけを残し、重み（`weight`）の大きい順、同点は信頼度の大きい順、なお同点は USI の昇順で 1 手選ぶ。候補が無い・合法な候補が無い時は None を返し、`choose_move` が専門モデルへ回す。
- 数値: 重みと信頼度は `tune_entries` でリーグ結果から更新される（分割 2 の仕様どおり）。選び方の順序は仮の値ではなく決定です。
- 未接続: 呼び出しごとに bridge の子プロセスを 1 回起動する。キャッシュは未実装で、対局の速さを実測してから決めます（#202）。

## 分割 2 の未完了（C++ bridge と route 展開）

今回は次を実装しません。理由と後続は次のとおりです。

- `kadoka_banken_nunu_bridge` の `opening` 動作（`tools/banken_nunu/bridge/`、C++）: 2026-12-22 に実装済み。定跡 TSV を読み、`InMemoryOpeningProvider::add` で登録し、`OpeningProvider::candidates` で候補を返す。USI は `Position::from_sfen` の局面で `move_from_usi` により合法手と照合し、合法でなければ終了コード 1 にする。同じ（局面の識別子, USI）の重複、同じ識別子で SFEN が違う行、範囲外の値は拒否する。
- anchor と route から局面の SFEN・USI の行を作る処理: 未実装。route を進めるには合法手生成が要るため、C++ 側に置く（caller が作った行を渡す形で、Python 側は受け取るだけ）。
- ROUTE 用の OpeningPolicy への接続: 分割 7 で `choose_move` の `opening` 引数（MoveSource）として受けます。`OpeningProvider` を MoveSource へ変換する `OpeningPolicySource` は分割 2 の追補で実装済みです。
- 登録（`dataset-add`・`model-add`）: 分割 4・8 の仕事で、ここでは扱わない。

## 仕様不足（#202）

Issue #202 の完了条件のうち、依存先が未実装のものは実装していません。次の項目は、Issue 本文だけでは仕様を確定できないため、推測で数値を入れていません。

- 履歴付きの局面・合法手・終局判定（実装着手仕様 v2）: 依存先の #217 が open で未実装です。このため、履歴を使う route の展開と、履歴を使う familiarity の入力（特徴量距離・分岐の深さ）は未実装です（#217、#202）。
- anchor と route から SFEN・USI の行を作る処理: 合法手の生成が必要で、C++ 側に置く予定ですが未実装です（#202 分割 2）。
- 縄張りの境界の評価（anchor から距離を離した局面集合で専門モデルの優位が消える点を測る Territory frontier benchmark）: 局面集合と閾値が Issue 本文に無く、未実装です（#202）。
- 公式リーグへの接続（世代ごとの territory provenance、Rating の内訳表示）: #323 と #428 が open で、未実装です（#323、#428）。
- 後続実装 Issue への分割: 分割候補 9 項目に Issue 番号が無く、子 Issue は未作成です（#202）。
- 昇格条件（SpecialistEloDelta など）と評価指標の採用閾値: Issue 本文は「実測後に定義する」と書き、確定仕様ではないと明記しています（#202、#428）。

## 未確定の点

- 昇格条件（SpecialistEloDelta など）は未定です。
- 閾値（信頼度・anchor 起点の割合）は仮の値で、Issue #202 の実測後に定義します。
- 状態名と用語は「状態名と用語の決定」の節で決めました。ユーザー指示の番号の記録は、同じ番号を他の作業が使っているため未記録です。
