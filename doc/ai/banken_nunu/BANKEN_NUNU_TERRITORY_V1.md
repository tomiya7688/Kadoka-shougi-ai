# 番犬ヌーヌー Opening Territory v1

- 目的: 番犬ヌーヌーの縄張り（Opening Territory）の意味・状態遷移・境界・学習データの出所・比較方法を、実装前に確定します。
- 状態: v1 仕様（一部は仮の値で、実測後に定義します）
- 最終確認日: 2026-12-24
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

接続の口は、CMake の実行ファイル `kadoka_banken_nunu_bridge`（`tools/banken_nunu/bridge/`）です。Python は `tools/banken_nunu/registry_bridge.py` からこれを呼びます。行はタブ区切りで、標準入力と引数で渡します。

| 動作                           | 入力                                 | 出力                                    | C++ の呼び出し先                                                   |
| ---------------------------- | ---------------------------------- | ------------------------------------- | ------------------------------------------------------------ |
| `opening <book.tsv>`         | 標準入力: 局面の識別子の行                     | 候補の行 `usi TAB 信頼度 TAB 重み`、終端は `END`   | `InMemoryOpeningProvider::add`・`OpeningProvider::candidates` |
| `dataset-add <registry_dir>` | 標準入力: 13 項目の行（`DATASET_FIELDS` の順） | `added` / `exists`                    | `DatasetRegistry::add`                                       |
| `model-add <registry_dir>`   | 標準入力: 13 項目の行（`MODEL_FIELDS` の順）   | `added` / `exists`（同じ ID と版で内容が違えば失敗） | `LocalModelRegistry::add`・`get`                              |

- 定跡の行は `局面の識別子 TAB SFEN TAB USI TAB 信頼度 TAB 重み` です。USI は SFEN の局面で合法手か確かめ、違えば失敗します。
- 失敗は標準エラーと終了コード 1 です。項目数の誤り・範囲外の値・不明な用途は失敗にします。
- 登録の対応は次のとおりです。Recipe の `source_type` は外部データを含めば `external`、無ければ `self_play`（リーグは自己生成として扱う）。`dataset_id` は設定 hash の先頭 16 桁（表示用の長さ。仮の値: #202）。生成元・対戦相手は空です。Package の `model_id` は機械 ID、`source_kind` は `user_trained`、`artifact_sha256` はパッケージ JSON のハッシュです。

## 状態名と用語の決定（#202 の矛盾）

Issue のコメント（2026-12-16）は CORE / FRINGE / OUTSIDE と TerritoryConfidence を使い、本文は ROUTE / IN / NEAR / OUT と familiarity を使います。精度が高くなる方を選びます。

- 状態: ROUTE / IN_TERRITORY / NEAR_TERRITORY / OUT_OF_TERRITORY を採ります。ROUTE（正規経路上）は 3 ゾーンに無い情報で、経路の不変条件の検査に使うためです。退けた案は CORE / FRINGE / OUTSIDE の 3 ゾーンです（ROUTE を表せず、既存の実装とテストに合わないため）。ゾーンが必要な評価は、IN を CORE、NEAR を FRINGE、OUT を OUTSIDE に対応させて使えます（仮の対応: #202）。
- 用語: familiarity を採ります。既に距離と visit の 2 入力で決定的に実装・検査済みだからです。退けた案は TerritoryConfidence で、入力（anchor 到達・逸脱距離・特徴量距離・分岐の深さ）の一部が未実装のため、精度を確かめられません。特徴量距離などは実装後に familiarity の入力へ追加します（#202）。

## 後続 Issue への分割（#202）と実装状況

| 分割  | 内容                                            | 実装                                                                                                                                                                                                                                                                                                         |
| --- | --------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 1   | OpeningTerritory / TerritoryTracker の I/F     | `banken_nunu_territory.py`                                                                                                                                                                                                                                                                                 |
| 2   | anchor / route の取り込みと OpeningProvider adapter | `shogi_adapter.py`（SFEN・USI の変換と `OpeningProviderSource`）。C++ の `OpeningProvider` の呼び出しは `registry_bridge.py` の `OpeningBridge` → `kadoka_banken_nunu_bridge opening`（`bridge.cpp` の `build_opening_provider`・`answer_opening_queries`）。接続済み                                                               |
| 3   | anchor-start / deviation self-play 生成計画       | `anchor_selfplay.py`（ジョブの計画と seed・設定 hash。`openings_for_runner` で開始局面の列にする）→ `tools/usi_match/usi_match.py` の `run_match(openings=...)` と `run_pair(fixed_opening=...)`。接続済み（学習時の分岐の揺らぎは runner に無く未接続）                                                                                                    |
| 4   | Territory Dataset Recipe / provenance         | `territory_recipe.py`（採用判定・同一棋譜の上限・逸脱 bucket・マニフェスト）→ `registry_bridge.py` の `register_recipe` → `kadoka_banken_nunu_bridge dataset-add` → C++ `DatasetRegistry::add`。接続済み                                                                                                                                 |
| 5   | SpecialistModel の学習                           | `specialist.py`（v1 は局面ごとの着手の出現回数による軽量モデル。NN は後続で差し替え）                                                                                                                                                                                                                                                      |
| 6   | familiarity / OOD 境界                          | `banken_nunu_territory.py`（決定的な scorer と段階）、`specialist.coverage_from_samples`                                                                                                                                                                                                                             |
| 7   | Full Engine / fallback 統合                     | `engine.py`（`BankenNunuEngine`。fallback 使用率を記録）                                                                                                                                                                                                                                                            |
| 8   | BankenNunu Package                            | `package.py`（機械 ID `kadoka.shogi.banken_nunu`、検査、JSON 保存）→ `registry_bridge.py` の `register_package` → `kadoka_banken_nunu_bridge model-add` → C++ `LocalModelRegistry::add`。接続済み                                                                                                                          |
| 9   | 専用 benchmark / Champion gate                  | 実装済み: `tools/banken_nunu/benchmark.py`（`BenchmarkRecord`・`count_wins`・`summarize_benchmark`・`gate_decision`・`tune_gate_threshold`・`elo_delta`・`supremacy_decision`。`records_from_league`・`benchmark_report`・CLI `main`。試験: `tests/banken_nunu/benchmark_test.py`）。実行計画（baseline ごとの usi_match 設定と 1 組ずつの実行。`benchmark_plan.py`、#516）は実装済み。区分と fallback の数の作成と、実対局の実行・結果は未実施（#516 の残件） |

本 v1 の制約:

- 分割 3 の学習時の分岐の揺らぎ（top-k・root randomization・branch depth）は、既存の対局 runner に無いため未接続です。runner へは開始局面（anchor への経路）だけを渡します。
- 分割 5 の NN 学習は未接続です（v1 は軽量モデル）。
- anchor への経路が実際に anchor へ到達するかは、局面の走査をしないため検査していません。caller が保証します（#202）。
- 閾値・件数・割合（信頼度、距離、visit、anchor 起点の割合、同一棋譜の上限、CORE の margin、学習時の top-k など）は、すべて仮の値（#202）です。

## 分割 9 の比較判定（#516）

- 責務: 専門モデル（番犬側）の記録を、通常学習 baseline（`normal_learning`）と OpeningProvider-only baseline（`opening_provider_only`）それぞれについて、領域（CORE・FRINGE・OUTSIDE、記録の bucket）ごとに Elo 差で比べ、Specialist Supremacy gate の合否を決めます。
- Elo 差: `elo_delta` は、勝ち 1 点・引き分け 0.5 点・負け 0 点の得点から、(得点 + 0.5) / (対局数 + 1) で平滑化した勝率 s を求め、400 × log10(s / (1 − s)) とします。全勝や全敗でも無限大にしないための平滑化で、方式は仮の値です（#202。実測後に見直します）。
- 判定: `supremacy_decision` は、組ごとに対局数が `GateThresholds.min_games` 未満なら落とします（その組の Elo 差は None）。CORE は Elo 差が `CORE_MARGIN_ELO` 以上を要します。FRINGE と OUTSIDE は Elo 差が 0 より大きいことを要します（`SpecialistEloDelta(zone) > 0`、#202 のコメント 2026-12-16）。すべての組を満たした時だけ合格とし、落ちた理由はすべて書きます。
- baseline の組: `BASELINES` の 2 つと完全に一致しなければ失敗します（片方だけの比較は合格にできません）。
- 仮の値（#202）: `CORE_MARGIN_ELO` は 20.0 とします。根拠は、20 Elo が勝率で約 0.53 に当たり、CORE の差を見る最小の目安として置くことです。実測の対局数で誤差幅を見て、実測後に定義し直します。
- 領域の対応（#516）: `zone_for_state` は、縄張りの段階を領域にします（IN を CORE、NEAR を FRINGE、OUT を OUTSIDE。仮の対応 #202）。ROUTE は領域に無いため ValueError にします（仕様不足）。
- 受け口（#516）: `records_from_league` は、games.jsonl の対局番号ごとに区分の行（`game`・`banken_is_a`・`arm`・`bucket`・`fallback_moves`・`moves`）を結び付けます。対局番号の重複・区分の欠けや余り・項目の型や範囲の違反は ValueError にします。
- 集計の CLI（#516）: `python3 tools/banken_nunu/benchmark.py --normal-learning-games G1 --normal-learning-annotations A1 --opening-provider-only-games G2 --opening-provider-only-annotations A2 [--min-games N] [--core-margin M] [--out O]` は、2 組の結果から `benchmark_report`（合否・Elo 差・baseline ごとの集計）を JSON で出します。終了コードは合格 0、不合格 1、入力の誤り 2 です。`min-games` の既定は仮の値（#202）です。
- 接続の仮定（#516）: 区分の行は、専門モデルを USI エンジンとして `tools/usi_match` で baseline と対局させた後の走らせ方で作ります。前提は #202 の分割 7（専門モデルの USI 化、main に未実装）と、#512 の NN 学習の成果物（main に無い）です。依存先が無い間は、区分の行を手で作る入力で試験します。
- 実行計画（#516）: `tools/banken_nunu/benchmark_plan.py` は、番犬側（a）と各 baseline（b）の 1 組ごとに `tools/usi_match` の設定 JSON（`<baseline>.config.json`）を作り、`usi_match` の検証を通します。既定では設定の書き出しだけを行います。`--run` を付けた時だけ、`normal_learning`、`opening_provider_only` の順に 1 組ずつ `python3 -I tools/usi_match/usi_match.py` を実行し、失敗したら残りを止めます。結果は `<出力先>/<baseline>/games.jsonl` に出ます。
- 実行計画の既定値（対局数 100、seed 1、nodes 20000、並列 1）は仮の値（#516）です。番犬側のエンジンの command は caller が指定します（専門モデルの USI 化は #202 の分割 7 で、main に未実装のため）。
- 局面集合（#516）: `tools/banken_nunu/benchmark_positions.py` は、benchmark の開始局面を領域（CORE・FRINGE・OUTSIDE）ごとに同じ件数（既定 8 件）で、seed（既定 1）で決まる順に選びます。既定の件数と seed は仮の値（#516）です。候補の番号は一意で、領域の件数が足りない時は補わず ValueError にします（仕様不足。#516）。同じ集合を 2 組の baseline の両方に使い、比較の条件を揃えます。縄張りの段階は `zone_for_state` で領域にし、ROUTE の局面は集合に入れません（#516）。集合の指紋（SHA-256）は結果の記録に付けて、同じ集合かどうかを確かめるために使います。
- 局面集合の接続（#516 の残件）: `tools/usi_match` は開始局面を MultiPV から乱数で作るため、この集合を開始局面として渡す入口は未実装です。実対局の runner の着手（#202 の分割 7）と合わせて決めます。学習の成果物（#512）は main に無いため、局面集合の実データも未作成です。
- 未実装（依存: #202 の分割 7、#512。#516 の残件）: 対局ごとの fallback の数と区分（arm・bucket）を集める処理。番犬側の USI エンジンが fallback を報告する仕様（info の形式など）が未定のため、仕様不足として飛ばしています。games.jsonl から benchmark の入力（区分の行）を作るまでが残ります。実対局の結果（領域別の勝率・fallback の使用率）の記録も未実施です。CORE_MARGIN_ELO と閾値の実測後の定義も残ります。

## 未確定の点

- 昇格条件のうち、baseline との比較の判定（`supremacy_decision`）は #516 で決めました。CORE_MARGIN_ELO の実測後の定義と、実対局の結果は未実施です（#516・#202）。
- 閾値（信頼度・anchor 起点の割合）は仮の値で、Issue #202 の実測後に定義します。
- 状態名と用語は「状態名と用語の決定」の節で決めました。ユーザー指示の番号の記録は、同じ番号を他の作業が使っているため未記録です。
