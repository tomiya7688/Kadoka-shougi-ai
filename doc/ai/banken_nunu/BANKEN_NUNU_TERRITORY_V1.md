# 番犬ヌーヌー Opening Territory v1

- 目的: 番犬ヌーヌーの縄張り（Opening Territory）の意味・状態遷移・境界・学習データの出所・比較方法を、実装前に確定します。
- 状態: v1 仕様（未確定の値は #202 の実測後に定義します）
- 最終確認日: 2026-12-28
- 関連: [番犬ヌーヌー（Issue #202）](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/202)、[OpeningProvider（#74）](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/74)、[設計書の目次](../../README.md)

## 要約

番犬ヌーヌーは、定跡の形を「縄張り」として決め、その内部と境界を深く学習する専門 AI です。縄張りは `OpeningTerritory`（正規経路・anchor・許される変化・手数の上限）で表します。対局中の局面は `TerritoryState`（ROUTE / IN_TERRITORY / NEAR_TERRITORY / OUT_OF_TERRITORY）に分類します。相手が定跡から外れても、familiarity（信頼度）の段階で専門モデルの継続・比較・fallback を決めます。定跡へ盤面を戻す判定はしません。学習データには provenance（出所）タグを付けます。縄張りと状態遷移は `tools/banken_nunu/banken_nunu_territory.py`、出所タグの schema と採用判定は `tools/banken_nunu/provenance.py` にあり、学習記録を bucket に分ける Recipe は `tools/banken_nunu/territory_recipe.py` にあります。いずれもゲーム非依存（局面と着手は文字列）です。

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

信頼度の算出は `FamiliarityScorer`（`score(obs, policy)`）の I/F で差し替えられます。既定は上の式の `DistanceCoverageScorer` で、`classify` と `TerritoryTracker` の `scorer` 引数で交換します。0 から 1 の外の値と非有限の値は、段階へ丸めずに失敗にします。専門モデルと fallback は `MoveSource` で交換します。案は「呼び出し側が段階を直接渡す」と「score を返す I/F」の 2 つで、後者を採りました。閾値の判定が 1 か所に残り、方式を同じ閾値で比べられるためです。

段階は `score >= high_threshold` で HIGH、`score >= low_threshold` で MEDIUM、それ未満で LOW です。既定値（high 0.8、low 0.4、max_distance 4、min_coverage 10）は未確定の値で、#202 の実測後に定義します。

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

fallback は固定の AI に依存させず、`MoveSource`（`select_move(position_id, legal_moves)`）の I/F で差し替えます。fallback を使った割合は benchmark で必ず記録します。`MoveSource` の I/F と、状態・信頼度から着手の供給源を選ぶ `select_move` は `tools/banken_nunu/fallback_select.py` に実装済みです。Full Engine への組み込みは未実装です（依存: 分割 2・5）。

## anchor-start 学習

本節は方式の定義です。生成の実装は本書の対象の版にありません（分割 3）。

- anchor の局面のスナップショットから self-play を大量に生成します（第一級の方式）。
- 実対局には経路の走査があるため、一定割合は初期局面から通しで生成します。anchor 起点の既定の割合は 70% です（仮の値: #202）。
- 分岐は学習時だけ探索に揺らぎを入れます（root randomization、top-k、opponent diversity、seed、branch depth）。評価時は決定的な profile を使います。
- 分岐の seed は、基準 seed・縄張り・anchor・分岐番号の sha256 から決定的に導出します。

## 逸脱の mining と bucket

分類は `tools/banken_nunu/deviation.py` の `classify_deviation`、Recipe は `tools/banken_nunu/territory_recipe.py` にあります。

相手が定跡から外れた局面を、専用の Dataset として集めます。`classify_deviation` で次の 3 つに分けます。

- `canonical`: 許される変化の中にある逸脱
- `counter`: 許される変化の外で、専門側が咎めた逸脱
- `weird`: 許される変化の外で、咎められなかった逸脱

対象は、逸脱した局面、咎められた・咎められなかった局面、縄張りの境界付近、fallback へ移った局面です。生成開始時の状態は出所タグの `territory_state_at_start` に残ります。対局の途中の境界付近と fallback への移行を記録する処理は未実装です（分割 7、#202）。

## Territory Dataset Recipe

`TerritoryRecipe` は、定跡上（`on_route`）と逸脱 3 種の 4 bucket を持ちます。全 bucket の重みに正の値が必要なので、deviation mining を外した Recipe は作れません。重みの既定は均等です（仮の値: #202）。学習の実測が無く、合成データでは棋力への影響を推定できないため、中立な値にしました。

- `deviation_ply` は、逸脱した手の 0 始まりの位置です。その手までの経路を分類します。
- 「咎めた」は、専門側がその対局に勝ったことです。案は評価値の下落幅の閾値と勝敗の 2 つで、勝敗を採りました。校正した評価器と閾値が要らず、ゲームに依存しないためです。勝敗は逸脱以外の要因も含むので、評価器の校正後に見直します（#202）。
- 別の縄張り、対象より後の世代、未承認の外部データは除きます。同じ着手列の棋譜は 1 件だけ採用します。
- `resolve_recipe` は記録の順序に依存せず、bucket ごとの `dataset_id`・`expected_digest`・`role`・`weight` と記録 ID を返します。空の bucket は `missing` に出します。
- 項目名は C++ の `DatasetRecipeSource` に合わせています。Dataset の登録と解決器への接続は未接続です（#48、#202）。

## provenance（出所タグ）

学習データには次のタグを付けます。`tools/banken_nunu/provenance.py` に実装済みです。

`territory_id`、`anchor_id`、`route_id`、`generation`、`opponent`、`source`（self / league / external）、`deviation_ply`（逸脱しなければ -1）、`territory_state_at_start`、`familiarity`、`seed`、`config_hash`（生成設定を正規化した JSON の sha256）。

- `PROVENANCE_KEYS` が必須キーの一覧です。`parse_provenance` は、キーの過不足（未知のキーを含む）と値の形式を検査します。
- 型の決め方（#202 の本文に記載なし。本書で決めた内容です）:
  - `territory_id`・`anchor_id`・`route_id`: 空でない文字列
  - `generation`・`seed`: 0 以上の整数（bool は整数として扱わない）
  - `opponent`: 文字列（自己対局は空文字列）
  - `source`: `DataSource`（self / league / external）
  - `deviation_ply`: -1（逸脱なし）か 0 以上
  - `territory_state_at_start`: `TerritoryState` の値
  - `familiarity`: `FamiliarityLevel`（HIGH / MEDIUM / LOW）。score ではなく段階を保存します。閾値の版は `config_hash` に含めます。
  - `config_hash`: 小文字の 16 進 64 桁。`config_hash` 関数が、キー順に依存しない JSON の sha256 を返します。
- 専門 Dataset への採用は `is_admissible_for_specialist` で決めます。自己対局とリーグのデータは採用します。外部データは承認があった時だけ採用します。
- 共有 Dataset Pool を使っても、番犬の Recipe は独立させます。

## #74 OpeningProvider との境界

- OpeningProvider（`tools/opening_provider`）は、現局面で定跡候補を返す汎用部品です。
- 番犬ヌーヌーは、どの定跡領域を専門とするかを定義し、その領域から集めたデータで専門モデルを学習し、領域の内外を認識して着手を決めます。
- OpeningProvider だけで番犬ヌーヌーを実現したことにはしません。OpeningProvider は、OpeningPolicy（ROUTE 用）の候補源として再利用できます。
- OpeningProvider との接続（anchor と route の取り込み adapter）は未実装です（依存: #217 の履歴付き局面・合法手、SFEN と USI の変換）。

## 比較方法

次の 4 つを比べ、「定跡ブックのおかげか、専門学習が効いたか」を分けます。本節は定義です。実行は未実装です（依存: 分割 9）。

1. 全局面を通常学習した同じ基礎 architecture
1. OpeningProvider だけを追加したもの
1. 番犬ヌーヌー
1. 縄張りの異なる番犬ヌーヌー同士

評価指標は次の一覧で定義します。in / near / out の勝率、canonical 経路の完走率、逸脱への応答、fallback 使用率、coverage、branch diversity、未見の分岐・相手への性能、一般の勝率、推論時間とメモリ。閾値は実測後に定義します。

## ゲーム非依存の境界

コアは局面と着手を不透明な文字列として扱います。将棋の定跡名・合法手生成・SFEN には依存しません。将棋の adapter は後続の分割で作ります。オセロ等の初動固定が強いゲームへの転用は、同じコアで anchor と経路を与えることで行います。

## C++ への接続（設計・未実装）

接続の口は、CMake の実行ファイル `kadoka_banken_nunu_bridge`（`tools/banken_nunu/bridge/`）として設計します。Python は `tools/banken_nunu/registry_bridge.py` からこれを呼びます。行はタブ区切りで、標準入力と引数で渡します。本節の口は main に無く、未実装です（依存: 分割 2・4・8、`tools/dataset_registry` と `tools/model_registry` の登録口）。

| 動作                           | 入力                                 | 出力                                    | C++ の呼び出し先                                                   |
| ---------------------------- | ---------------------------------- | ------------------------------------- | ------------------------------------------------------------ |
| `opening <book.tsv>`         | 標準入力: 局面の識別子の行                     | 候補の行 `usi TAB 信頼度 TAB 重み`、終端は `END`   | `InMemoryOpeningProvider::add`・`OpeningProvider::candidates` |
| `dataset-add <registry_dir>` | 標準入力: 13 項目の行（`DATASET_FIELDS` の順） | `added` / `exists`                    | `DatasetRegistry::add`                                       |
| `model-add <registry_dir>`   | 標準入力: 13 項目の行（`MODEL_FIELDS` の順）   | `added` / `exists`（同じ ID と版で内容が違えば失敗） | `LocalModelRegistry::add`・`get`                              |

- 定跡の行は `局面の識別子 TAB SFEN TAB USI TAB 信頼度 TAB 重み` です。USI は SFEN の局面で合法手か確かめ、違えば失敗します。
- 失敗は標準エラーと終了コード 1 です。項目数の誤り・範囲外の値・不明な用途は失敗にします。
- 登録の対応は次のとおりです。Recipe の `source_type` は外部データを含めば `external`、無ければ `self_play`（リーグは自己生成として扱う）。`dataset_id` は設定 hash の先頭 16 桁。生成元・対戦相手は空です。Package の `model_id` は機械 ID、`source_kind` は `user_trained`、`artifact_sha256` はパッケージ JSON のハッシュです。

## 状態名と用語の決定（#202 の矛盾）

Issue のコメント（2026-12-16）は CORE / FRINGE / OUTSIDE と TerritoryConfidence を使い、本文は ROUTE / IN / NEAR / OUT と familiarity を使います。精度が高くなる方を選びます。

- 状態: ROUTE / IN_TERRITORY / NEAR_TERRITORY / OUT_OF_TERRITORY を採ります。ROUTE（正規経路上）は 3 ゾーンに無い情報で、経路の不変条件の検査に使うためです。退けた案は CORE / FRINGE / OUTSIDE の 3 ゾーンです（ROUTE を表せず、既存の実装とテストに合わないため）。ゾーンが必要な評価は、IN を CORE、NEAR を FRINGE、OUT を OUTSIDE に対応させて使えます（対応は #202 で確定します）。
- 用語: familiarity を採ります。既に距離と visit の 2 入力で決定的に実装・検査済みだからです。退けた案は TerritoryConfidence で、入力（anchor 到達・逸脱距離・特徴量距離・分岐の深さ）の一部が未実装のため、精度を確かめられません。特徴量距離などは実装後に familiarity の入力へ追加します（#202）。

## 後続 Issue への分割（#202）と実装状況（main 時点）

| 分割  | 内容                                            | 状況（main）                                                                                                                                                         |
| --- | --------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 1   | OpeningTerritory / TerritoryTracker の I/F     | 実装済み: `tools/banken_nunu/banken_nunu_territory.py`（テスト: `tests/banken_nunu/banken_nunu_territory_test.py`）                                                       |
| 2   | anchor / route の取り込みと OpeningProvider adapter | 未実装（依存: #217 の履歴付き局面・合法手、SFEN と USI の変換）。C++ の `OpeningProvider` は `tools/opening_provider` に既存です。                                                               |
| 3   | anchor-start / deviation self-play 生成計画       | 未実装（依存: 対局 runner への開始局面の受け渡し。`tools/usi_match` は既存）                                                                                                             |
| 4   | Territory Dataset Recipe / provenance | 実装済み: `provenance.py`、`deviation.py`、`territory_recipe.py`（テスト: `provenance_test.py`、`territory_recipe_test.py`）。Dataset の登録口への接続は未接続（#48） |
| 5   | SpecialistModel の学習                           | 未実装（依存: 分割 3 の生成データ）                                                                                                                                             |
| 6   | familiarity / OOD 境界 | 一部実装: 交換できる scorer の I/F と決定的な既定の scorer。学習データの coverage 集計は未実装 |
| 7   | Full Engine / fallback 統合                     | 一部実装: 着手選択と fallback 境界（`tools/banken_nunu/fallback_select.py`、テスト: `tests/banken_nunu/fallback_select_test.py`）。Full Engine への組み込みは未実装（依存: 分割 2・5・6）                                                                    |
| 8   | BankenNunu Package                            | 未実装（依存: 分割 5・7、`tools/model_registry` の登録口）                                                                                                                      |
| 9   | 専用 benchmark / Champion gate                  | 未実装（依存: 分割 7）。比較方法と指標の一覧は本書で定義のみ                                                                                                                                 |

分割の起票案です。各行を 1 件の Issue にします。起票は未実施です（#202）。

| 分割 | 起票する Issue の完了条件 |
| --- | --- |
| 2 | anchor と route を取り込み、合法手を確かめて OpeningProvider へ渡せる |
| 3 | anchor 起点と通しの生成計画を seed から再現でき、対局 runner へ開始局面を渡せる |
| 4 | Recipe の source を Dataset の登録口と解決器へ接続できる |
| 5 | Recipe の記録から専門モデルを学習し、`MoveSource` として使える |
| 6 | 学習データの visit を集計し、scorer の閾値を実測で決められる |
| 7 | 縄張り判定・専門モデル・fallback を 1 局通して実行し、使用率を記録できる |
| 8 | 構成一式を Package にして Model Registry へ登録できる |
| 9 | 比較方法の 4 条件を同じ設定で対局し、指標を出力できる |

分割 1 は実装済みのため起票しません。分割 2 から 9 の一部は、枝 `claude/w8000-i202-1798202723` と PR #901 に未取り込みの実装があります。起票の前に取り込みを判断します（#202）。

## 完了条件の状況（main 時点）

| 完了条件（Issue #202）                               | 状況                                                    |
| ---------------------------------------------- | ----------------------------------------------------- |
| `OpeningTerritory` の意味と I/F を確定                | 済（「OpeningTerritory」節と `banken_nunu_territory.py`）    |
| ROUTE / IN / NEAR / OUT の状態遷移を定義               | 済（「状態遷移」節と `classify`・`TerritoryTracker`）             |
| 相手の定跡逸脱時の継続・fallback 境界を定義                     | 済（境界の定義と判定、`select_move`）。Full Engine への組み込みは未実装（依存: 分割 2・5）             |
| anchor-start 学習方式を定義                           | 済（定義）。生成は未実装（依存: 分割 3）                                |
| deviation mining を Dataset Recipe に含める | 済（「Territory Dataset Recipe」節と `territory_recipe.py`）。登録口への接続は未接続（#48） |
| provenance schema を定義                          | 済（`provenance.py` と `provenance_test.py`）             |
| specialist / familiarity / fallback を交換可能にする | 済（`MoveSource` と `FamiliarityScorer`）。専門モデルの学習は分割 5 |
| #74 OpeningProvider との責務境界・再利用方法を文書化           | 済（「#74 OpeningProvider との境界」節）。adapter は未実装（依存: #217） |
| 通常学習 / OpeningProvider-only baseline との比較方法を定義 | 定義済み（「比較方法」節）。実行は未実装（依存: 分割 9）                        |
| 将棋以外へ転用可能なゲーム非依存境界を維持                          | 済（コアは不透明な文字列。provenance も文字列の識別子）                     |
| `doc/ai/banken_nunu/` に日本語正本を作成                | 済（本書）                                                 |
| 後続実装 Issue へ分割 | 未達。分割表と起票案は定義済みで、Issue の起票と番号の付与が残っています（#202） |

## 本 v1 の制約

- 分割 2・3・5・8・9 の実装と、分割 7 の Full Engine への組み込みは、本書の対象の版にありません。
- 分割 3 の学習時の分岐の揺らぎ（top-k・root randomization・branch depth）は未実装です。
- anchor への経路が実際に anchor へ到達するかは、局面の走査をしないため検査していません。caller が保証します（#202）。
- `classify` は同型の判定をせず、`equivalent_anchor_ids` を caller から受け取ります（同型の判定は分割 2 の依存先）。
- 閾値・件数・割合（信頼度、距離、visit、anchor 起点の割合、同一棋譜の上限、学習時の top-k など）は、すべて未確定の値（#202）です。

## 未確定の点

- 昇格条件（SpecialistEloDelta など）は未定です。
- 閾値（信頼度・anchor 起点の割合）は未確定の値で、Issue #202 の実測後に定義します。
- 状態名と用語は「状態名と用語の決定」の節で決めました。ユーザー指示の番号の記録は、同じ番号を他の作業が使っているため未記録です。
