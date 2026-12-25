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
- 登録の対応は次のとおりです。Recipe の `source_type` は外部データを含めば `external`、無ければ `self_play`（リーグは自己生成として扱う）。`dataset_id` は設定 hash の先頭 16 桁（表示用の長さ。仮の値: #202）。生成元・対戦相手は空です。Package の `model_id` は機械 ID、`source_kind` は `user_trained`、`artifact_sha256` はパッケージ JSON のハッシュです。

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
| 4   | Territory Dataset Recipe / provenance         | `territory_recipe.py`（採用判定・同一棋譜の上限・逸脱 bucket・マニフェスト）→ `registry_bridge.py` の `register_recipe` → `kadoka_banken_nunu_bridge dataset-add` → C++ `DatasetRegistry::add`。接続済み                                                                   |
| 5   | SpecialistModel の学習                           | `specialist.py`（v1 は局面ごとの着手の出現回数による軽量モデル。NN は後続で差し替え）                                                                                                                                                                                        |
| 6   | familiarity / OOD 境界                          | `banken_nunu_territory.py`（決定的な scorer と段階）、`specialist.coverage_from_samples`                                                                                                                                                               |
| 7   | Full Engine / fallback 統合                     | 着手選択は `move_choice.py`（`choose_move`・`MoveStats`）、対局の接続点は `full_chooser.py`（`FullEngineChooser`、局面の判定を受けて手を選び、選べない時は None）。USI 入口は `usi_entry.py`（`BankenUsiSession`）と C++ core（`kadoka_banken_nunu_legal`）で作る。縄張りの判定の供給元は未実装（#508、#202）。（#514） |
| 8   | BankenNunu Package                            | `package.py`（機械 ID `kadoka.shogi.banken_nunu`、検査、JSON 保存）→ `registry_bridge.py` の `register_package` → `kadoka_banken_nunu_bridge model-add` → C++ `LocalModelRegistry::add`。接続済み                                                            |
| 9   | 専用 benchmark / Champion gate                  | `benchmark.py`（領域別勝率・完走率・collapse・SpecialistEloDelta の gate）                                                                                                                                                                                 |

## USI 入口と合法手の出所（#514）

- 入口: `tools/banken_nunu/usi_entry.py` の `BankenUsiSession` が USI の `usi`・`isready`・`position`・`go`・`quit` に応答します。着手の選び方（専門モデルの候補）は `chooser`（局面 → USI の手、選べない時は None）として差し込みます。
- 合法手の出所: `tools/banken_nunu/legal_moves.py` の `LegalMoveSource` が、C++ の実行ファイル `kadoka_banken_nunu_legal`（`tools/banken_nunu/legal/main.cpp`）を呼びます。C++ は USI の `position` の語（`startpos` か `sfen`、続く `moves`）から局面を作り、`generate_legal_moves` の合法手と SFEN を 1 行（SFEN TAB 手を空白区切り）で返します。不正な局面は終了コード 1 です。
- 投了の規則: chooser が合法手でない手や None を返した時、合法手が無い時、合法手の問い合わせが失敗した時は `bestmove resign` を返します。不正な `position` は前の局面を保ち、標準エラーに報告します。
- MEDIUM の候補比較の既定: 専門モデルの候補を使います（Issue #514 の本文の既定）。仮の値です（#514）。実測による決定は未実施です。専門モデルの chooser（分割 5）と fallback 統合（分割 7）が無いため、比較の対局を行えません。
- 1 手ごとに実行ファイルを起動します。起動の時間の計測は未実施です（#514）。

本 v1 の制約:

- 分割 3 の学習時の分岐の揺らぎ（top-k・root randomization・branch depth）は、既存の対局 runner に無いため未接続です。runner へは開始局面（anchor への経路）だけを渡します。
- 分割 5 の NN 学習は未接続です（v1 は軽量モデル）。
- anchor への経路が実際に anchor へ到達するかは、局面の走査をしないため検査していません。caller が保証します（#202）。
- 閾値・件数・割合（信頼度、距離、visit、anchor 起点の割合、同一棋譜の上限、CORE の margin、学習時の top-k など）は、すべて仮の値（#202）です。

## 着手選択の純粋部分（分割 7、#514）

- 所在: `tools/banken_nunu/move_choice.py`。縄張りの判定（`TerritoryDecision`）と合法手（文字列の列）から 1 手を選びます。標準ライブラリのみを使います。
- 規則: ROUTE は定跡候補、次に専門モデル、次に fallback の順です。IN / NEAR は専門モデル、合法手が無ければ fallback です。MEDIUM（比較あり）は両方の候補を `comparison` に記録し、`medium_prefers` の側を選びます。OUT は fallback で、fallback が無ければ失敗にします（既定の手で代用しません）。
- 既定: `medium_prefers` は専門モデル（`DEFAULT_MEDIUM_PREFERS`）です。実測で決める値のため #514 と書きます。
- 使用率: `MoveStats` が fallback の使用件数と使用率（小数 6 桁）を数えます。
- fallback の理由の区分（#514、`FALLBACK_REASONS`）: `specialist_no_move`（専門モデルが合法手を返せず fallback へ移った。ROUTE で定跡候補も無い場合を含む）、`out_of_territory`（OUT）、`medium_fallback_preferred`（MEDIUM で優先側が fallback）、`medium_specialist_no_move`（MEDIUM で優先側の専門モデルが手を返さず fallback）。`MoveChoice.fallback_reason` に入り、fallback を使った時だけ付きます（`fallback_used` と食い違えば失敗）。`MoveStats.reasons` が理由別の件数を数えます。区分の境界は実測の材料であり、閾値ではありません。
- 対局の接続点: `tools/banken_nunu/full_chooser.py` の `FullEngineChooser` は、`decision_of`（局面 → 縄張りの判定）を受け、`choose_move` で手を選び、`MoveStats` に記録します。選べない時（OUT で fallback が無い、合法手が無い）は None を返し、USI 入口が投了します。想定外の例外は握りつぶしません。
- 未実装（依存）:
  - `decision_of` の供給元（anchor からの距離と学習データの visit 回数から `Observation` を作る経路）は未実装です（#508、#202）。
  - 専門モデルの実体（分割 5 の `SpecialistModel` を `MoveSource` にする接続）と、fallback の具体の実装は未接続です。既定は無しで、無い時は OUT・比較のない局面で投了します（#202）。
  - 依存先（#514 の本文どおり、main に無いもの）: 分割 5 の NN 学習の置き換え（#202）、分割 6 の familiarity の入力追加（特徴量距離など、#202）、学習基盤（#66。学習の runner が未着のため、学習は実行しない）。これらが届くまで、専門モデルの手は既存の軽量モデルか未接続のままです。
  - 依存しない部分（本節の区分・規則・集計・USI 入口・試験）は実装済みです。USI の実行ファイル `kadoka_banken_nunu_legal` は CMake の `ctest` で実物を試験します。
  - 対局で MEDIUM の既定を実測する作業（#514）。
- 別ブランチ `claude/ai-issue-202-b3-1797923749` の `engine.py`（`BankenNunuEngine`、`choose_move` の別実装、`anchor_selfplay` に依存）は、本節の `choose_move` と二重になるため取り込んでいません。どちらを正とするかは #202 で決めます（#514）。

## 未確定の点

- 昇格条件（SpecialistEloDelta など）は未定です。
- MEDIUM の比較で既定に使う側（専門モデルか fallback か）は実測で決めます（#514）。
- 閾値（信頼度・anchor 起点の割合）は仮の値で、Issue #202 の実測後に定義します。
- 状態名と用語は「状態名と用語の決定」の節で決めました。ユーザー指示の番号の記録は、同じ番号を他の作業が使っているため未記録です。
