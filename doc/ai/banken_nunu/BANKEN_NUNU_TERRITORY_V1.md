# 番犬ヌーヌー Opening Territory v1

- 目的: 番犬ヌーヌーの縄張り（Opening Territory）の意味・状態遷移・境界・学習データの出所・比較方法を、実装前に確定します。
- 状態: v1 仕様（一部は仮の値で、実測後に定義します）
- 最終確認日: 2026-12-25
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
2. OpeningProvider だけを追加したもの
3. 番犬ヌーヌー
4. 縄張りの異なる番犬ヌーヌー同士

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
- 登録の対応は次のとおりです。Recipe の `source_type` は外部データを含めば `external`、無ければ `self_play`（リーグは自己生成として扱う）。`dataset_id` は設定 hash の先頭 16 桁（表示長は #511 で確定。理由は「決定事項と退けた案」）。生成元・対戦相手は空です。Package の `model_id` は機械 ID、`source_kind` は `user_trained`、`artifact_sha256` はパッケージ JSON のハッシュです。

## 状態名と用語の決定（#202 の矛盾）

Issue のコメント（2026-12-16）は CORE / FRINGE / OUTSIDE と TerritoryConfidence を使い、本文は ROUTE / IN / NEAR / OUT と familiarity を使います。精度が高くなる方を選びます。

- 状態: ROUTE / IN_TERRITORY / NEAR_TERRITORY / OUT_OF_TERRITORY を採ります。ROUTE（正規経路上）は 3 ゾーンに無い情報で、経路の不変条件の検査に使うためです。退けた案は CORE / FRINGE / OUTSIDE の 3 ゾーンです（ROUTE を表せず、既存の実装とテストに合わないため）。ゾーンが必要な評価は、IN を CORE、NEAR を FRINGE、OUT を OUTSIDE に対応させて使えます（仮の対応: #202）。
- 用語: familiarity を採ります。既に距離と visit の 2 入力で決定的に実装・検査済みだからです。退けた案は TerritoryConfidence で、入力（anchor 到達・逸脱距離・特徴量距離・分岐の深さ）の一部が未実装のため、精度を確かめられません。特徴量距離などは実装後に familiarity の入力へ追加します（#202）。

## 後続 Issue への分割（#202）と実装状況

| 分割  | 内容                                            | 実装                                                                                                                                                                                                                                           |
| --- | --------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 1   | OpeningTerritory / TerritoryTracker の I/F     | `banken_nunu_territory.py`                                                                                                                                                                                                                   |
| 2   | anchor / route の取り込みと OpeningProvider adapter | `shogi_adapter.py`（SFEN・USI の変換と `OpeningProviderSource`）。C++ の `OpeningProvider` の呼び出しは `registry_bridge.py` の `OpeningBridge` → `kadoka_banken_nunu_bridge opening`（`bridge.cpp` の `build_opening_provider`・`answer_opening_queries`）。接続済み |
| 3   | anchor-start / deviation self-play 生成計画       | `anchor_selfplay.py`（ジョブの計画と seed・設定 hash。`openings_for_runner` で開始局面の列にする）→ `tools/usi_match/usi_match.py` の `run_match(openings=...)` と `run_pair(fixed_opening=...)`。接続済み（学習時の分岐の揺らぎは runner に無く未接続）                                      |
| 4   | Territory Dataset Recipe / provenance         | 依存しない部分: `territory_dataset.py`（provenance の検査・採用判定・逸脱 bucket・Recipe の定義。#511）。本体の残り: `registry_bridge.py` の `register_recipe` → `kadoka_banken_nunu_bridge dataset-add` → C++ `DatasetRegistry::add`、同一棋譜の上限・マニフェスト（この main に未取り込み。#202） |
| 5   | SpecialistModel の学習                           | `specialist.py`（v1 は局面ごとの着手の出現回数による軽量モデル。NN は後続で差し替え）                                                                                                                                                                                        |
| 6   | familiarity / OOD 境界                          | `banken_nunu_territory.py`（決定的な scorer と段階）、`specialist.coverage_from_samples`                                                                                                                                                               |
| 7   | Full Engine / fallback 統合                     | `engine.py`（`BankenNunuEngine`。fallback 使用率を記録）                                                                                                                                                                                              |
| 8   | BankenNunu Package                            | `package.py`（機械 ID `kadoka.shogi.banken_nunu`、検査、JSON 保存）→ `registry_bridge.py` の `register_package` → `kadoka_banken_nunu_bridge model-add` → C++ `LocalModelRegistry::add`。接続済み                                                            |
| 9   | 専用 benchmark / Champion gate                  | `benchmark.py`（領域別勝率・完走率・collapse・SpecialistEloDelta の gate）                                                                                                                                                                                 |

本 v1 の制約:

- 分割 3 の学習時の分岐の揺らぎ（top-k・root randomization・branch depth）は、既存の対局 runner に無いため未接続です。runner へは開始局面（anchor への経路）だけを渡します。
- 分割 5 の NN 学習は未接続です（v1 は軽量モデル）。
- anchor への経路が実際に anchor へ到達するかは、局面の走査をしないため検査していません。caller が保証します（#202）。
- 閾値・件数・割合（信頼度、距離、visit、anchor 起点の割合、同一棋譜の上限、CORE の margin、学習時の top-k など）は、すべて仮の値（#202）です。

## 分割 4 の残件（#511）

- 承認の記録: 実装済みです（#511。下の「外部データの承認の記録」）。
- 責務: 共有 Dataset Pool（#197）を使う時も番犬の Recipe を独立させる手順を定め、外部データの承認を誰がどう記録するかを決めます（#511。下の「共有 Dataset Pool を使う時の手順」と「決定事項と退けた案」で決定済み）。
- 依存先: 分割 4 の本体（#202 の分割 4 のブランチにある `territory_dataset.py` の登録用の辞書 `recipe_dataset_values`、`registry_bridge.py` の `register_recipe`、同一棋譜の上限、マニフェスト）は、この main には未取り込みです。そのため、登録への接続は本体の取り込み後に行います（未実装。#202 の分割 4）。承認の部品は本体に依存しません（#511）。
- Pool 側の承認検査: 共有 Dataset Pool（#197）の検査は #197 の実装に依存するため、この main では実装できません（未実装。#197）。

### Territory Dataset の Recipe と provenance（依存しない部分を実装済み）

- 部品: `tools/banken_nunu/territory_dataset.py`（試験: `tests/banken_nunu/territory_dataset_test.py`）。#202 の分割 4 の本体と同じ名前ですが、この部品は依存しない部分だけを持ちます。取り込み時は同じファイルとして統合します（#202）。
- 含むもの: `PROVENANCE_KEYS` の検査（`parse_provenance`）、保存用の辞書（`provenance_to_dict`）、採用判定（`is_admissible_for_specialist`。外部データは `ExternalApproval` があった時だけ採用）、逸脱の分類（`classify_deviation`）、設定 hash（`config_hash`）、Recipe の定義（`TerritoryRecipe`。構成の不整合を `__post_init__` で拒否）、`build_recipe`。
- Recipe の `dataset_id` は生成設定 hash の先頭 16 桁です（`DATASET_ID_LENGTH`。#511 で決定。理由は「決定事項と退けた案」）。
- 含まないもの（依存先の未取り込み。#202 の分割 4）: 登録用の 13 項目の辞書、`registry_bridge.py` による `dataset-add`、同一棋譜の上限、マニフェスト。
- 逸脱の分類の定義は暫定です（#202）。閾値や割合は持ちません。

### 外部データの承認の記録（実装済み）

- 部品: `tools/banken_nunu/external_approval.py`（試験: `tests/banken_nunu/external_approval_test.py`）。
- 記録する値: `ExternalApproval(approver_id, approved_at)`。`approver_id` は承認者の不透明な ID（空白と @ を含まない。氏名やメールアドレスは使わない）、`approved_at` はタイムゾーン付きの ISO 8601 の日時です。
- 既定: 承認は無い状態です。外部データを含む Recipe は `require_external_approval` で拒否します。承認を自動で作る経路は作りません。承認は人が行い、呼び出し側が `ExternalApproval` を渡します。
- 保存: `write_external_approval_record` が `<保存先>/<dataset_id>.approval.json` に dataset_id・承認者の ID・承認日時を書きます。同じ内容は再書込みせず、違う内容への上書きは失敗します。
- 登録の項目（C++ の DatasetMetadata の 13 項目）は変えません。承認の記録は登録の行に入れず、別ファイルで残します。

### 共有 Dataset Pool を使う時の手順（Recipe を独立させる）

1. 番犬の Recipe は、縄張りの provenance だけから作ります。他の Recipe の record を混ぜません。
2. 番犬の Dataset を `dataset-add` で登録します。dataset_id は番犬の生成設定 hash の先頭 16 桁です（16 桁に確定。#511）。同じ内容は `exists`、同じ ID で内容が違えば失敗します。
3. Pool（#197）は番犬の Dataset を参照するだけです。Pool 側へ入れる時は dataset_id と digest で指定し、番犬の Recipe の records は書き換えません。
4. Pool から外部の出所を参照する時は、承認の記録（`<dataset_id>.approval.json`）が無ければ使いません。Pool 側の検査は #197 で実装します（未実装）。

### 決定事項と退けた案

- 承認の保存先: 別ファイル（JSON）を採ります。退けた案は DatasetMetadata に承認の項目を足すことです。C++ の登録形式と `dataset-add` の 13 項目を変えることになり、既存の Registry の試験に影響するためです。
- 承認者の表記: 不透明な ID を採ります。退けた案は氏名やメールアドレスです（個人情報を記録しないため）。
- 既定の承認: 手動の承認だけにします。退けた案は外部データを自動で承認することです。ライセンスが確認できない外部データを黙って使うことになるためです。
- Pool との関係: 番犬の Recipe は独立させ、参照だけにします。退けた案は Pool の共有 Recipe へ番犬の record を混ぜることです。縄張りの検査と provenance が崩れるためです。
- dataset_id の表示長: 先頭 16 桁（64 bit）に確定します（#511）。理由は次の 3 つです。(a) 同じ Registry 内で 16 桁の衝突は実用上起きにくい。(b) 万一衝突しても `dataset-add` は同じ ID で内容が違えば失敗するため、既存の Dataset を黙って上書きしない（#511）。(c) 完全な生成設定 hash は provenance の `config_hash`（64 桁）に残るため、表示を短くしても識別は失われない（#511）。退けた案は全 64 桁（ID と表示が長すぎる）と 8 桁（衝突が増える）です。この決定は Recipe 本体（#202 の分割 4）を取り込んだ時に、同じ長さで実装します（#202）。

## 未確定の点

- 昇格条件（SpecialistEloDelta など）は未定です。
- 閾値（信頼度・anchor 起点の割合）は仮の値で、Issue #202 の実測後に定義します。
- 状態名と用語は「状態名と用語の決定」の節で決めました。ユーザー指示の番号の記録は、同じ番号を他の作業が使っているため未記録です。
