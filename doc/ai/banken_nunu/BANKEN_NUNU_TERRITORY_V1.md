# 番犬ヌーヌー Opening Territory v1

- 目的: 番犬ヌーヌーの縄張り（Opening Territory）の意味・状態遷移・境界・学習データの出所・比較方法を、実装前に確定します。
- 状態: v1 仕様（一部は仮の値で、実測後に定義します）
- 最終確認日: 2026-12-18
- 関連: [番犬ヌーヌー（Issue #202）](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/202)、[OpeningProvider（#74）](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/74)、[設計書の目次](../../README.md)

## 要約

番犬ヌーヌーは、定跡の形を「縄張り」として決め、その内部と境界を深く学習する専門 AI です。縄張りは `OpeningTerritory`（正規経路・anchor・許される変化・手数の上限）で表します。対局中の局面は `TerritoryState`（ROUTE / IN_TERRITORY / NEAR_TERRITORY / OUT_OF_TERRITORY）に分類します。相手が定跡から外れても、familiarity（信頼度）の段階で専門モデルの継続・比較・fallback を決めます。定跡へ盤面を戻す判定はしません。学習データには provenance（出所）タグを付けます。コードは `tools/banken_nunu/banken_nunu_territory.py` にあり、ゲーム非依存（局面と着手は文字列）です。

## 基本思想

縄張りは「目標局面」ではなく「専門知識が有効な領域」です。専門モデルの目的は anchor への回帰ではなく、通常の勝敗や評価の改善です。定跡ブックは学習空間を狭めるための入口で、暗記を目的にしません。

## OpeningTerritory

| フィールド | 意味 |
| --- | --- |
| `territory_id` | 縄張りの識別子 |
| `game_id` / `ruleset` | ゲームとルールの識別子 |
| `canonical_routes` | 正規の定跡経路（着手の列）。1 本以上 |
| `anchor_positions` | 専門学習の起点となる局面の識別子。1 つ以上 |
| `allowed_variations` | 正規として扱う変化の経路 |
| `max_opening_ply` | 定跡として扱う最大手数（0 以上） |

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

| 条件 | 状態 | 一致 |
| --- | --- | --- |
| 正規経路の上（手数が上限以内）で anchor 未到達 | ROUTE | EXACT_ROUTE |
| 正規経路の上で anchor に到達 | IN_TERRITORY | EXACT_POSITION / TRANSPOSITION |
| 逸脱後、信頼度 HIGH、anchor に合流 | IN_TERRITORY | EXACT_POSITION / TRANSPOSITION |
| 逸脱後、信頼度 HIGH、anchor 未到達 | NEAR_TERRITORY | NEAR |
| 逸脱後、信頼度 MEDIUM | NEAR_TERRITORY（fallback 比較あり） | NEAR |
| 逸脱後、信頼度 LOW | OUT_OF_TERRITORY | NONE |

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

## 後続 Issue への分割（#202）と実装状況

| 分割 | 内容 | 実装 |
| --- | --- | --- |
| 1 | OpeningTerritory / TerritoryTracker の I/F | `banken_nunu_territory.py` |
| 2 | anchor / route の取り込みと OpeningProvider adapter | `shogi_adapter.py`（SFEN・USI の変換と `OpeningProviderSource`。OpeningProvider の実体の呼び出しは caller が渡す） |
| 3 | anchor-start / deviation self-play 生成計画 | `anchor_selfplay.py`（ジョブの計画と seed・設定 hash。対局の実行は既存の対局 runner へ渡す） |
| 4 | Territory Dataset Recipe / provenance | `territory_recipe.py`（採用判定・同一棋譜の上限・逸脱 bucket・マニフェスト） |
| 5 | SpecialistModel の学習 | `specialist.py`（v1 は局面ごとの着手の出現回数による軽量モデル。NN は後続で差し替え） |
| 6 | familiarity / OOD 境界 | `banken_nunu_territory.py`（決定的な scorer と段階）、`specialist.coverage_from_samples` |
| 7 | Full Engine / fallback 統合 | `engine.py`（`BankenNunuEngine`。fallback 使用率を記録） |
| 8 | BankenNunu Package | `package.py`（機械 ID `kadoka.shogi.banken_nunu`、検査、JSON 保存。C++ の Model Registry への登録は未接続） |
| 9 | 専用 benchmark / Champion gate | `benchmark.py`（領域別勝率・完走率・collapse・SpecialistEloDelta の gate） |

本 v1 の制約:

- 分割 2 の OpeningProvider は、C++ の実体を Python から呼ぶ仕組みが未接続です。caller が関数として渡します。
- 分割 3 の対局の実行、分割 5 の NN 学習、分割 8 の Model Registry 登録は未接続です。
- 閾値・件数・割合（信頼度、距離、visit、anchor 起点の割合、同一棋譜の上限、CORE の margin、学習時の top-k など）は、すべて仮の値（#202）です。

## 未確定の点

- 状態の分類（ROUTE / IN / NEAR / OUT と、コメントの CORE / FRINGE / OUTSIDE）の正本は未定です。本書は ROUTE / IN / NEAR / OUT を採ります。
- 用語の familiarity と TerritoryConfidence の関係は未定です。本書は familiarity を使います。
- 昇格条件（SpecialistEloDelta など）は未定です。
- 閾値（信頼度・anchor 起点の割合）は仮の値で、Issue #202 の実測後に定義します。
