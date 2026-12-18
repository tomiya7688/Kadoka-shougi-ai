# 番犬ヌーヌー 設計（v1）

- 目的: 特定の定跡・序盤形を「縄張り（Opening Territory）」として定め、その内側と境界を専門的に学習するAI「番犬ヌーヌー」の設計を定めます。
- 状態: 設計確定（v1）。実装は未着手です。実装の未了は [欠落リスト](../../development/gap_lists/nunu.md) に書きます。
- 最終確認日: 2026-12-18
- 対象 Issue: [#202 番犬ヌーヌー: 特定定跡・局面領域へ特化するOpening Territory AIを設計する](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/202)
- 関連文書: [OpeningProvider v1](../../training/OPENING_PROVIDER_V1.md)（#74 の部品）、[公式学習レシピ v1](../../training/TRAINING_RECIPE_V1.md)、[AI Package manifest の権限・資源](../../specifications/AI_PACKAGE_MANIFEST_PERMISSIONS.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

番犬ヌーヌーは、定跡を暗記するAIではありません。序盤の到達経路を狭く固定し（縄張り）、その内側と境界を深く学習する専門AIです。縄張りの定義は `OpeningTerritory` が持ち、対局中の位置は状態（ROUTE / IN_TERRITORY / NEAR_TERRITORY / OUT_OF_TERRITORY）で表します。相手が定跡から外れたときは、熟知度（familiarity）で専門モデルを続けるか、fallback に任せるかを決めます。専門モデルの目的は縄張りへ戻ることではなく、通常の勝敗・評価の改善です。

本 v1 は、Issue 本文の完了条件に対応する設計を定めます。後続の実装は、本書の「後続実装 Issue の分割」に従って別 Issue で行います。

## 範囲と対象外

- 範囲: 縄張りの定義（I/F）、状態遷移、逸脱時の境界、anchor-start 学習、逸脱の採掘（deviation mining）、データの来歴（provenance）、交換可能な部品、#74 OpeningProvider との境界、比較方法、ゲーム非依存の境界。
- 対象外: 全定跡を一体で学習する汎用 Opening AI、定跡 DB の網羅、特定の将棋戦法の固定、fallback の固定先（Kadoka Best 等）、定跡へ盤面を強制的に戻す目的関数、専門モデル architecture の固定。

## 用語

| 用語 | 意味 |
| --- | --- |
| 縄張り（Territory） | 専門学習の対象となる局面領域。`OpeningTerritory` で定義します。 |
| canonical route | 縄張りの基準となる手順（初動の並び）。 |
| anchor | 縄張り内の代表局面。ここから自己対局の学習データを生成します。 |
| 逸脱（deviation） | 相手（または自分）が canonical route から外れる着手。 |
| 熟知度（familiarity） | 現局面が学習分布にどれだけ近いかを表す決定的なスコア。high / medium / low の3段階で扱います。 |
| specialist | 縄張りのデータで学習した専門モデル。 |
| fallback | 縄張りの専門性を使えない局面で手を決める戦略。I/F で交換します。 |

## 1. OpeningTerritory（縄張りの I/F）

`OpeningTerritory` は、縄張りを表す不変の定義です。特定の対局 AI の内部には置かず、ゲーム非依存の核として扱います（§9）。

| フィールド | 型の考え方 | 説明 |
| --- | --- | --- |
| `territory_id` | 文字列（空不可） | 縄張りの識別子。学習データの provenance に入ります。 |
| `ruleset` | 文字列 | 対象のゲームと規則の識別子（例: 将棋の規則版）。 |
| `canonical_routes` | 手順の並びのリスト | 基準となる手順。`route_id` を持ちます。 |
| `anchor_positions` | 局面の識別子とスナップショットのリスト | 学習の起点とする代表局面。`anchor_id` と到達 route を持ちます。 |
| `allowed_route_variations` | route の集合 | 基準の手順に含めてよい同系統の変化。 |
| `max_opening_ply` | 整数（0 以上） | 縄張りとして扱う最大の手数。超えた後は通常の状態判定に任せます。 |
| `position_matcher` | 関数（局面 → 一致種別） | 一致の種別を返します（§1.1）。 |
| `familiarity_policy` | 設定（§4） | 熟知度の算出方法と閾値を持ちます。 |
| `fallback_policy` | 設定（§4） | OUT_OF_TERRITORY 時の fallback を指定します。 |

### 1.1 一致の種別

「何手目まで定跡なら縄張り」という手数だけの判定にはしません。一致は次の種別で区別します。

| 種別 | 意味 |
| --- | --- |
| `exact_route` | 手順が canonical route と一致する。 |
| `exact_position` | 手順は違うが、局面（手番と履歴を除く盤面）が anchor と一致する。 |
| `transposition` | 手順前後の入れ替えなどで、別の手順が同じ局面へ合流する。 |
| `near` | どの anchor とも一致しないが、距離が近い。 |
| `none` | 一致しない。 |

`transposition` は `exact_position` の一種として扱えますが、学習の provenance には手順が違うことを残します。

## 2. 状態遷移（ROUTE / IN / NEAR / OUT）

対局中の状態は、単純な bool の `in_book` にしません。4状態で表します。

```mermaid
stateDiagram-v2
    [*] --> ROUTE
    ROUTE --> ROUTE: exact_route で手順が続く
    ROUTE --> IN_TERRITORY: anchor に到達（exact_position / transposition）
    ROUTE --> NEAR_TERRITORY: 逸脱し、熟知度 medium
    ROUTE --> OUT_OF_TERRITORY: 逸脱し、熟知度 low
    IN_TERRITORY --> NEAR_TERRITORY: 熟知度が medium へ下がる
    IN_TERRITORY --> OUT_OF_TERRITORY: 熟知度が low へ下がる
    NEAR_TERRITORY --> IN_TERRITORY: 熟知度が high へ戻る
    NEAR_TERRITORY --> OUT_OF_TERRITORY: 熟知度が low へ下がる
    OUT_OF_TERRITORY --> NEAR_TERRITORY: 熟知度が medium へ戻る
    OUT_OF_TERRITORY --> IN_TERRITORY: 熟知度が high へ戻る
```

| 状態 | 意味 | 手の決め方（§3） |
| --- | --- | --- |
| ROUTE | canonical route 上にいる。 | OpeningPolicy（#74 の供給源）を優先する。 |
| IN_TERRITORY | anchor 到達後、専門学習分布の内側にいる。 | specialist を使う。 |
| NEAR_TERRITORY | 逸脱したが学習分布に十分近い。 | specialist を使い、fallback 候補を比較して記録する。 |
| OUT_OF_TERRITORY | 専門性を信用すべきでない未知の領域。 | fallback を使う。 |

- 状態の切り替えには、ヒステリシス（連続する手数の条件）を持たせて振動を防ぎます。手数の値は実測で決めます（#202）。
- 熟知度は、同じ局面に対して常に同じ値を返します（決定的）。
- ROUTE は、手順が canonical route から外れた時点で終わります。`max_opening_ply` を超えた後は、ROUTE へ戻りません。

### 2.1 3ゾーン表記との対応

#202 の議論では CORE / FRINGE / OUTSIDE の3ゾーンも使われています。本書では次のように対応させ、状態は4つを正とします。

| ゾーン | 状態 | 熟知度 |
| --- | --- | --- |
| CORE | IN_TERRITORY | high |
| FRINGE | NEAR_TERRITORY | medium |
| OUTSIDE | OUT_OF_TERRITORY | low |

ROUTE は、ゾーンとは別に手順で判定します。

## 3. 相手が定跡を外れたときの境界

番犬ヌーヌー最大の設計点です。縄張りから外れた瞬間に通常 AI へ丸投げすると「定跡を知っているだけの AI」になります。一方、専門モデルを無条件に使い続けると分布のずれで崩れます。そこで熟知度で分けます。

| 熟知度 | 状態 | 手の決め方 |
| --- | --- | --- |
| high | IN / NEAR | specialist の手を採用します。 |
| medium | NEAR | specialist の手を採用し、fallback の候補を同じ局面で評価して記録します。採用の切り替えは、今後の実測で決めます（#202）。 |
| low | OUT | fallback の手を採用します。specialist は使いません。 |

- 専門モデルの目的は、anchor へ戻ることではありません。通常の勝敗・評価の改善です。
- 盤面の類似度だけを理由に、不自然な手で anchor 形へ戻すことは禁止します。`exact_route` へ戻すための手は生成しません。
- 復帰手の扱い（canonical route へ戻す手を、どの状態で候補にするか）は未確定です（§10 の未解決事項 U-2）。
- OUT_OF_TERRITORY の fallback は、通常の探索（`FallbackStrategy` の既定実装）とします。通常の探索は fallback の一つであり、I/F は交換できます。

## 4. 熟知度（familiarity）

熟知度は、次の情報から決定的に算出します（v1 では learned OOD detector を必須にしません）。

- 局面の特徴量の距離（最も近い anchor または学習済み局面までの距離）。
- 既知局面の訪問回数（学習データでの出現数）。
- 学習データの coverage（その領域のデータがどれだけあるか）。

閾値（high / medium / low の境界）は、設定値として持ちます。値は実測後に決めます（#202）。閾値を変えたときは、設定の hash が変わり、provenance に残ります。

## 5. anchor-start 学習

毎回初期局面から定跡を再生すると、学習データが同じ棋譜ばかりになります。そこで anchor を学習の起点にします。

```text
canonical route
  ↓
anchor snapshot（局面・履歴の hash・route_id・anchor_id）
  ↓
anchor から自己対局を大量生成（学習時のみ探索の揺らぎを入れる）
```

- 学習時の揺らぎ: root randomization、top-k / near-best sampling、opponent diversity、exploration seed、branch depth schedule を設定で持ちます。
- 評価時は deterministic profile を使います。同じ設定・同じ seed で再現できます。
- 実対局では route を通ってくるため、一定割合は初期局面からの通しの対局も生成します。割合は設定値です（#202）。
- anchor の暗記だけで、その先の分岐に弱くならないよう、anchor 後の分岐数を記録して偏りを見ます（§8 の branch diversity）。

## 6. 逸脱の採掘（deviation mining）と Dataset Recipe

逸脱の局面は、特に価値の高いデータです。次の局面を専用の Dataset として集めます。

- canonical route から相手が外れた局面。
- その逸脱を咎められた局面、咎められなかった局面。
- 縄張りの境界付近の局面。
- fallback へ移行した局面。

逸脱は、次の bucket に分けて記録します（#202 のコメント案）。

| bucket | 意味 |
| --- | --- |
| canonical | canonical route 上の手。 |
| counter | 逸脱に対して有効に応じた手。 |
| weird | 逸脱の後に意味の薄い手。 |

Dataset Recipe には次を含めます。

- データの出所（anchor-start の自己対局、通し対局、逸脱の採掘）と、各 bucket の比率（設定値）。
- 分割の単位。局面のランダム分割にしません。game・branch family・opponent・generation の単位で分けます。
- 評価用の局面が学習データへ流入しないこと（評価局面の hash で検査します）。
- 他 AI のデータは、無条件に専門 Dataset へ混ぜません。混ぜる場合は provenance の source で区別します（§7）。

## 7. Provenance（データの来歴）schema

#197 の共有 Dataset Pool を使っても、Recipe は独立させます。各局面データには次のタグを付けます。

| フィールド | 型の考え方 | 説明 |
| --- | --- | --- |
| `territory_id` | 文字列 | 縄張りの識別子。 |
| `anchor_id` | 文字列（空可） | anchor-start の場合の anchor。通し対局では空。 |
| `route_id` | 文字列（空可） | 対応する canonical route。 |
| `generation` | 整数 | 番犬の世代。 |
| `opponent` | 文字列 | 対戦相手の識別子。 |
| `source` | 列挙（self / league / external） | データの出所。 |
| `deviation_ply` | 整数（空可） | canonical route から外れた手数。 |
| `territory_state_at_start` | 列挙（§2） | 対局開始時の状態。 |
| `familiarity` | 列挙（high / medium / low） | 局面の熟知度。 |
| `seed` | 整数 | 学習時の揺らぎの seed。 |
| `config_hash` | 文字列 | 生成設定の hash。 |

## 8. 評価指標と比較方法

通常の Elo・勝率だけでは、専門 AI として成功したかは分かりません。次を記録します。

- 状態別の勝率: IN_TERRITORY、NEAR_TERRITORY、OUT_OF_TERRITORY の各勝率。
- canonical route の完走率。
- 相手の逸脱への応答の成績。
- fallback 使用率（必ず記録します）。
- territory coverage と branch diversity。
- unseen 相手への成績、一般の Elo・勝率、推論時間とメモリ。

### 8.1 比較対象

1. 同じ基礎 architecture を全局面で通常学習した baseline（B0）。
2. OpeningProvider だけを追加した baseline（B1。specialist を持たない）。
3. 番犬ヌーヌー（N）。
4. 縄張りの異なる番犬ヌーヌー同士（N と N'）。

これにより「定跡ブックの効果」と「専門学習の効果」を分けます。

### 8.2 昇格条件（案）

- 専門性の判定は、ゾーンごとの specialist の Elo 差（`SpecialistEloDelta(zone)`）で行う案があります（#202 のコメント案）。`SpecialistEloDelta(zone) > 0` を最低条件とし、CORE は十分な margin を要求します。margin の値は実測後に決めます（#202）。
- 勝率だけで設計変更を正当化しません（§10 U-5）。

## 9. 交換可能な部品と将棋以外への転用

### 9.1 パッケージ構成

```text
BankenNunuPackage（machine id: kadoka.shogi.banken_nunu）
├─ metadata
├─ territory definition（OpeningTerritory）
├─ opening policy / route data（OpeningProvider の供給源）
├─ specialist model
├─ familiarity config / model
├─ fallback config
├─ training recipe（§6、§7）
└─ evaluation（§8）
```

専門モデルは NN・木・軽量モデルのいずれでも置き換えられるようにします。「番犬ヌーヌー」は学習方式と推論の境界を含む AI 設計であり、特定の NN architecture 名にはしません。

### 9.2 I/F

| I/F | 役割 | 交換の例 |
| --- | --- | --- |
| `SpecialistModel` | 局面から手の候補と評価を返します。 | NN、木、軽量モデル |
| `FamiliarityScorer` | 局面の熟知度（§4）を返します。 | 決定的な距離・訪問回数・coverage の計算 |
| `FallbackStrategy` | OUT_OF_TERRITORY などで手を返します。 | 通常の探索（既定）、他の AI |

fallback は特定の AI に固定しません（非対象: Kadoka Best への固定）。

### 9.3 ゲーム非依存の境界

核の概念は次だけにします。

- opening route、anchor state、territory、deviation、familiarity。

将棋の局面・合法手・手順前後は adapter で扱います。core は将棋の定跡名に依存しません。将来オセロ等へ転用するときは、同じ core に別の adapter を足します。

## 10. #74 OpeningProvider との境界

| 責務 | 担当 |
| --- | --- |
| 現局面で定跡の候補手を返す（`OpeningProvider::candidates`） | #74（既存の `tools/opening_provider`） |
| 縄張りを定義し、状態を判定し、逸脱時の境界を決める | 番犬ヌーヌー（本書） |

- 番犬ヌーヌーは、ROUTE 状態での手の供給に `OpeningProvider` を再利用します。`choose_with_opening` の定跡側に、canonical route の候補を登録します。
- `OpeningProvider` だけでは番犬ヌーヌーを実現したことになりません。縄張り・状態・熟知度・専門モデルは、番犬ヌーヌー側で持ちます。
- `OpeningProvider` は `shogi::Move` に依存しているため、ゲーム非依存ではありません。番犬ヌーヌーの core からは直接使わず、将棋 adapter 経由で使います。

## 11. 未解決事項（設計で残るもの）

| ID | 内容 | 扱い |
| --- | --- | --- |
| U-1 | 状態名は ROUTE / IN / NEAR / OUT の4つを正とします。3ゾーン表記との対応は §2.1 のとおりです。 | 設計で確定（対応表で対応づけ）。 |
| U-2 | 復帰手（canonical route へ戻す手）を候補に入れるか。本文は「無理やり戻る」を禁止し、設計案の一部は復帰手を認めます。 | 未確定（#202）。v1 では復帰手を生成しません。 |
| U-3 | medium の採用は、specialist 優先か、fallback との比較で決めるか。 | 未確定（#202）。v1 は specialist を採用し、fallback を比較記録します。 |
| U-4 | 用語の `familiarity` と `TerritoryConfidence`（#202 のコメント）。 | `familiarity` を正とします。`TerritoryConfidence` は使いません。 |
| U-5 | 昇格の最終形（勝率と `SpecialistEloDelta` の組み合わせ、margin）。 | 未確定（#202、実測後）。 |
| U-6 | 閾値（熟知度の境界、ヒステリシス、anchor-start の割合、bucket の比率）。 | 未確定（#202、実測後）。設定値として持ちます。 |
| U-7 | 共通部分への依存: 履歴付き局面・合法手・終局判定（#217）、リーグ対局の時間切れ、駒損と玉の安全度のコマンド。 | 依存先が未完了です。欠落リストに `依存:` として残します。 |

## 12. 完了条件と本書の対応

[#202](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/202) の完了条件は次のとおりです。

| 完了条件 | 本書の場所 | 状態 |
| --- | --- | --- |
| `OpeningTerritory` の意味と I/F を確定 | §1 | 設計済み |
| ROUTE / IN / NEAR / OUT の状態遷移を定義 | §2 | 設計済み |
| 相手の定跡逸脱時の継続・fallback 境界を定義 | §3、§4 | 設計済み（閾値は U-6） |
| anchor-start 学習方式を定義 | §5 | 設計済み |
| deviation mining を Dataset Recipe へ含める | §6 | 設計済み |
| provenance schema を定義 | §7 | 設計済み |
| specialist / familiarity / fallback を交換可能にする | §9.2 | I/F を設計済み（実装は未了） |
| #74 OpeningProvider との責務境界・再利用方法を文書化 | §10 | 設計済み |
| 通常学習 baseline / OpeningProvider-only baseline との比較方法を定義 | §8.1 | 設計済み |
| 将棋以外へ転用可能なゲーム非依存境界を維持 | §9.3 | 設計済み |
| `doc/ai/banken_nunu/` に日本語正本を作成 | 本文書 | 作成済み |
| 後続実装 Issue へ分割 | §13 | 分割案のみ（Issue 番号は未発行） |

## 13. 後続実装 Issue の分割案

Issue 番号はまだ発行していません。番号を発行したら、欠落リストと Issue カタログに書きます。

1. OpeningTerritory / TerritoryTracker の I/F と純粋ロジックの fixture（§1、§2）。
2. anchor 局面・route の取り込みと #74 OpeningProvider への adapter（§10）。
3. anchor-start・逸脱の自己対局生成器（§5、§6）。
4. Territory Dataset Recipe と provenance（§6、§7）。
5. SpecialistModel の学習パイプライン（§9.2）。
6. 熟知度（FamiliarityScorer）と境界（§3、§4）。
7. Full Engine と fallback の統合（§3、§9.2）。
8. BankenNunu Package と Model Registry 登録（§9.1）。
9. 縄張り専用 benchmark と Champion gate（§8）。

実装の順序は、純粋ロジックの fixture から始め、Core adapter、Registry、固定条件の対局へ進めます。#217 が完了するまでは、履歴付き局面を使う部分を着手しません。

## 関連

- [欠落リスト: nunu](../../development/gap_lists/nunu.md)
- [Issue カタログ（202〜74）](../../ai_catalog/ISSUES_202-74.md)
