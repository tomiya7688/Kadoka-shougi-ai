# 番犬ヌーヌー 設計（v1）

- 目的: 特定の定跡・序盤形を「縄張り（Opening Territory）」として定め、その内側と境界を専門的に学習するAI「番犬ヌーヌー」の設計を定めます。
- 状態: 設計確定（v1）。純粋ロジック（縄張り・状態遷移・熟知度・学習補助・来歴・比較検査）は `kadoka_banken_nunu` として実装済みです。学習器（`tools/banken_nunu/learner.py`）も実装済みです。ゲーム局面への接続（将棋 adapter）と、学習→対局→再学習の循環は #217 に依存して未了です。未了は [欠落リスト](../../development/gap_lists/nunu.md) に書きます。
- 最終確認日: 2026-12-18
- 対象 Issue: [#202 番犬ヌーヌー: 特定定跡・局面領域へ特化するOpening Territory AIを設計する](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/202)
- 関連文書: [OpeningProvider v1](../../training/OPENING_PROVIDER_V1.md)（#74 の部品）、[公式学習レシピ v1](../../training/TRAINING_RECIPE_V1.md)、[AI Package manifest の権限・資源](../../specifications/AI_PACKAGE_MANIFEST_PERMISSIONS.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

番犬ヌーヌーは、定跡を暗記するAIではありません。序盤の到達経路を狭く固定し（縄張り）、その内側と境界を深く学習する専門AIです。縄張りの定義は `OpeningTerritory` が持ち、対局中の位置は状態（ROUTE / IN_TERRITORY / NEAR_TERRITORY / OUT_OF_TERRITORY）で表します。相手が定跡から外れたときは、熟知度（familiarity）で専門モデルを続けるか、fallback に任せるかを決めます。専門モデルの目的は縄張りへ戻ることではなく、通常の勝敗・評価の改善です。

本 v1 は、Issue 本文の完了条件に対応する設計を定め、その純粋ロジックを実装します。実装の場所は §14 に書きます。

## 範囲と対象外

- 範囲: 縄張りの定義（I/F）、状態遷移、逸脱時の境界、anchor-start 学習、逸脱の採掘（deviation mining）、データの来歴（provenance）、交換可能な部品、#74 OpeningProvider との境界、比較方法、ゲーム非依存の境界。
- 対象外: 全定跡を一体で学習する汎用 Opening AI、定跡 DB の網羅、特定の将棋戦法の固定、fallback の固定先（Kadoka Best 等）、定跡へ盤面を強制的に戻す目的関数、専門モデル architecture の固定。

## 用語

| 用語               | 意味                                                        |
| ---------------- | --------------------------------------------------------- |
| 縄張り（Territory）   | 専門学習の対象となる局面領域。`OpeningTerritory` で定義します。                 |
| canonical route  | 縄張りの基準となる手順（初動の並び）。                                       |
| anchor           | 縄張り内の代表局面。ここから自己対局の学習データを生成します。                           |
| 逸脱（deviation）    | 相手（または自分）が canonical route から外れる着手。                       |
| 熟知度（familiarity） | 現局面が学習分布にどれだけ近いかを表す決定的なスコア。high / medium / low の3段階で扱います。 |
| specialist       | 縄張りのデータで学習した専門モデル。                                        |
| fallback         | 縄張りの専門性を使えない局面で手を決める戦略。I/F で交換します。                        |

## 1. OpeningTerritory（縄張りの I/F）

`OpeningTerritory` は、縄張りを表す不変の定義です。特定の対局 AI の内部には置かず、ゲーム非依存の核として扱います（§9）。

| フィールド                      | 型の考え方               | 説明                                        |
| -------------------------- | ------------------- | ----------------------------------------- |
| `territory_id`             | 文字列（空不可）            | 縄張りの識別子。学習データの provenance に入ります。          |
| `ruleset`                  | 文字列                 | 対象のゲームと規則の識別子（例: 将棋の規則版）。                 |
| `canonical_routes`         | 手順の並びのリスト           | 基準となる手順。`route_id` を持ちます。                 |
| `anchor_positions`         | 局面の識別子とスナップショットのリスト | 学習の起点とする代表局面。`anchor_id` と到達 route を持ちます。 |
| `allowed_route_variations` | route の集合           | 基準の手順に含めてよい同系統の変化。                        |
| `max_opening_ply`          | 整数（0 以上）            | 縄張りとして扱う最大の手数。超えた後は通常の状態判定に任せます。          |
| `position_matcher`         | 関数（局面 → 一致種別）       | 一致の種別を返します（§1.1）。                         |
| `familiarity_policy`       | 設定（§4）              | 熟知度の算出方法と閾値を持ちます。                         |
| `fallback_policy`          | 設定（§4）              | OUT_OF_TERRITORY 時の fallback を指定します。      |

### 1.1 一致の種別

「何手目まで定跡なら縄張り」という手数だけの判定にはしません。一致は次の種別で区別します。

| 種別               | 意味                                   |
| ---------------- | ------------------------------------ |
| `exact_route`    | 手順が canonical route と一致する。           |
| `exact_position` | 手順は違うが、局面（手番と履歴を除く盤面）が anchor と一致する。 |
| `transposition`  | 手順前後の入れ替えなどで、別の手順が同じ局面へ合流する。         |
| `near`           | どの anchor とも一致しないが、距離が近い。            |
| `none`           | 一致しない。                               |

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

| 状態               | 意味                       | 手の決め方（§3）                            |
| ---------------- | ------------------------ | ------------------------------------ |
| ROUTE            | canonical route 上にいる。    | OpeningPolicy（#74 の供給源）を優先する。        |
| IN_TERRITORY     | anchor 到達後、専門学習分布の内側にいる。 | specialist を使う。                      |
| NEAR_TERRITORY   | 逸脱したが学習分布に十分近い。          | specialist を使い、fallback 候補を比較して記録する。 |
| OUT_OF_TERRITORY | 専門性を信用すべきでない未知の領域。       | fallback を使う。                        |

- 状態の切り替えには、ヒステリシス（連続する手数の条件）を持たせて振動を防ぎます。手数の値は実測で決めます（#202）。
- 熟知度は、同じ局面に対して常に同じ値を返します（決定的）。
- ROUTE は、手順が canonical route から外れた時点で終わります。`max_opening_ply` を超えた後は、ROUTE へ戻りません。

### 2.1 3ゾーン表記との対応

#202 の議論では CORE / FRINGE / OUTSIDE の3ゾーンも使われています。本書では次のように対応させ、状態は4つを正とします。

| ゾーン     | 状態               | 熟知度    |
| ------- | ---------------- | ------ |
| CORE    | IN_TERRITORY     | high   |
| FRINGE  | NEAR_TERRITORY   | medium |
| OUTSIDE | OUT_OF_TERRITORY | low    |

ROUTE は、ゾーンとは別に手順で判定します。

## 3. 相手が定跡を外れたときの境界

番犬ヌーヌー最大の設計点です。縄張りから外れた瞬間に通常 AI へ丸投げすると「定跡を知っているだけの AI」になります。一方、専門モデルを無条件に使い続けると分布のずれで崩れます。そこで熟知度で分けます。

| 熟知度    | 状態        | 手の決め方                                                                    |
| ------ | --------- | ------------------------------------------------------------------------ |
| high   | IN / NEAR | specialist の手を採用します。                                                     |
| medium | NEAR      | specialist の手を採用し、fallback の候補を同じ局面で評価して記録します。採用の切り替えは、今後の実測で決めます（#202）。 |
| low    | OUT       | fallback の手を採用します。specialist は使いません。                                     |

- 専門モデルの目的は、anchor へ戻ることではありません。通常の勝敗・評価の改善です。
- 盤面の類似度だけを理由に、不自然な手で anchor 形へ戻すことは禁止します。`exact_route` へ戻すための手は生成しません。
- 復帰手の扱い（canonical route へ戻す手を、どの状態で候補にするか）は未確定です（§11 の U-2）。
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

| bucket    | 意味                   |
| --------- | -------------------- |
| canonical | canonical route 上の手。 |
| counter   | 逸脱に対して有効に応じた手。       |
| weird     | 逸脱の後に意味の薄い手。         |

Dataset Recipe には次を含めます。

- データの出所（anchor-start の自己対局、通し対局、逸脱の採掘）と、各 bucket の比率（設定値）。
- 分割の単位。局面のランダム分割にしません。game・branch family・opponent・generation の単位で分けます。
- 評価用の局面が学習データへ流入しないこと（評価局面の hash で検査します）。
- 他 AI のデータは、無条件に専門 Dataset へ混ぜません。混ぜる場合は provenance の source で区別します（§7）。

## 7. Provenance（データの来歴）schema

#197 の共有 Dataset Pool を使っても、Recipe は独立させます。各局面データには次のタグを付けます。

| フィールド                       | 型の考え方                        | 説明                                 |
| --------------------------- | ---------------------------- | ---------------------------------- |
| `territory_id`              | 文字列                          | 縄張りの識別子。                           |
| `anchor_id`                 | 文字列（空可）                      | anchor-start の場合の anchor。通し対局では空。  |
| `route_id`                  | 文字列（空可）                      | 対応する canonical route。              |
| `generation`                | 整数                           | 番犬の世代。                             |
| `opponent`                  | 文字列                          | 対戦相手の識別子。                          |
| `source`                    | 列挙（self / league / external） | データの出所。                            |
| `deviation_ply`             | 整数（空可）                       | canonical route から外れた手数。           |
| `territory_state_at_start`  | 列挙（§2）                       | 対局開始時の状態。                          |
| `familiarity`               | 列挙（high / medium / low）      | 局面の熟知度。                            |
| `seed`                      | 整数                           | 学習時の揺らぎの seed。                     |
| `config_hash`               | 文字列                          | 生成設定の hash。                        |
| `game_id` / `branch_family` | 文字列                          | 対局の識別子と分岐の系統。分割の単位に使います（§6）。       |
| `deviation_ply`             | 整数                           | canonical route から外れた手数（-1 は逸脱なし）。 |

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
- 勝率だけで設計変更を正当化しません（§11 の U-5）。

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

| I/F                 | 役割                          | 交換の例                     |
| ------------------- | --------------------------- | ------------------------ |
| `SpecialistModel`   | 局面から手の候補と評価を返します。           | NN、木、軽量モデル               |
| `FamiliarityScorer` | 局面の熟知度（§4）を返します。            | 決定的な距離・訪問回数・coverage の計算 |
| `FallbackStrategy`  | OUT_OF_TERRITORY などで手を返します。 | 通常の探索（既定）、他の AI          |

fallback は特定の AI に固定しません（非対象: Kadoka Best への固定）。

### 9.3 ゲーム非依存の境界

核の概念は次だけにします。

- opening route、anchor state、territory、deviation、familiarity。

将棋の局面・合法手・手順前後は adapter で扱います。core は将棋の定跡名に依存しません。将来オセロ等へ転用するときは、同じ core に別の adapter を足します。

## 10. #74 OpeningProvider との境界

| 責務                                           | 担当                                |
| -------------------------------------------- | --------------------------------- |
| 現局面で定跡の候補手を返す（`OpeningProvider::candidates`） | #74（既存の `tools/opening_provider`） |
| 縄張りを定義し、状態を判定し、逸脱時の境界を決める                    | 番犬ヌーヌー（本書）                        |

- 番犬ヌーヌーは、ROUTE 状態での手の供給に `OpeningProvider` を再利用します。`choose_with_opening` の定跡側に、canonical route の候補を登録します。
- `OpeningProvider` だけでは番犬ヌーヌーを実現したことになりません。縄張り・状態・熟知度・専門モデルは、番犬ヌーヌー側で持ちます。
- `OpeningProvider` は `shogi::Move` に依存しているため、ゲーム非依存ではありません。番犬ヌーヌーの core からは直接使わず、将棋 adapter 経由で使います。

## 11. 未解決事項の決定

Issue 本文とコメントの未確定事項を、精度が高くなる側で決めました。各行に、理由と退けた案を書きます。主担当の承認は、後から変更するときに必要になります。

| ID  | 決定                                                                                                                                            | 理由                                                                | 退けた案                                                             |
| --- | --------------------------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------- | ---------------------------------------------------------------- |
| U-1 | 状態は ROUTE / IN / NEAR / OUT の4つ。3ゾーンは §2.1 で対応づける。                                                                                            | 4状態のほうが ROUTE（手順）と熟知度（局面）を分けて扱え、精度の差を測れます。                        | 3ゾーンだけにする案は、ROUTE の区別が消えるため退けました。                                |
| U-2 | 復帰手（canonical route へ戻す手）は生成しません。                                                                                                             | 本文が「定跡へ無理やり戻る」を禁止しており、専門性は戻ることではなく勝敗で測るためです。                      | 復帰手を候補に入れる案は、本文の非目標と矛盾するため退けました。                                 |
| U-3 | NEAR では専門モデルの手を採用し、fallback の手は候補として記録だけします。                                                                                                  | 専門モデルは学習分布に近い局面で訓練されており、fallback の手は比較の材料として fallback 使用率を測るためです。 | 両方を評価して高いほうを採る案は、2つの評価の尺度が揃っていないため退けました。                         |
| U-4 | 用語は `familiarity` を正とします。`TerritoryConfidence` は使いません。                                                                                        | 本文の用語であり、名前を変えない方針に合うためです。                                        | `TerritoryConfidence` を採る案は、本文と違う名前になるため退けました。                   |
| U-5 | 昇格は `SpecialistEloDelta(fringe) > 0` かつ `SpecialistEloDelta(core) > core_margin` とし、OUT は判定しません。core_margin の既定は 0 です（#202）。                  | OUT では専門モデルを使わないため判定できず、既定の margin は実測までの初期値です。                   | 勝率だけで昇格させる案は、本文が退けているため退けました。OUT も判定する案は、使わない手を評価することになるため退けました。 |
| U-6 | 閾値の既定値は high 0.6、medium 0.3、near_distance 2、hold_plies 2、min_visits 3、anchor-start の top_k 3・branch_depth 8・通し対局 20% です（#202。すべて設定値で、実測で変える）。 | 既定の初期値として置き、設定で変えられるようにします。                                       | 閾値を固定値として埋め込む案は、実測で変えられないため退けました。                                |
| U-7 | #217 と共通部分（時間切れ判定、駒損・玉の安全度）には依存します。core は局面と手を文字列の識別子で扱い、将棋の型に依存しません。                                                                         | 依存先を待たずに、ゲーム非依存の core を先に作れるためです。                                 | 将棋の型に直接依存する案は、ゲーム非依存の境界を壊すため退けました。                               |

## 12. 学習の設定（依頼の D-57 に対応）

番犬ヌーヌーには学習器があるため、学習の設定をこの Issue の範囲に含めます。学習の頻度と学習データの出所は、AI ごとに `LearningSettings` で決めます。

| 項目                                                     | 内容                                                                 |
| ------------------------------------------------------ | ------------------------------------------------------------------ |
| `every_n_games`                                        | 何局終了ごとに学習するか（1以上）。AI ごとに変えられます。                                    |
| `self_percent` / `league_percent` / `external_percent` | 学習データの出所の割合（合計100）。自分の対局のみは self 100、リーグ全体は league 100、混合は割合を分けます。 |

- 学習の入口は共通の形（`tools/learning_core` の CLI と同じ引数の並び）で、`tools/banken_nunu/learner.py` の `main` と `run_learning` が受け持ちます。
- 学習データの元（`data_policy`）は4つです。`league_all`（リーグ全体）、`self_only`（自分の対局のみ）、`league_random_subset`（リーグ内からシャードを seed で一部だけ選ぶ）、`auto`（自動選択）。
- 自動選択の基準は「共通の検証データの損失が最小の候補を選ぶ」です。各候補を `probe_epochs` だけ学習し、リーグと自分の検証用シャードで、方策の交差エントロピーと価値の二乗誤差の和を比べます。精度が上がる方を選ぶ方針（D-52、D-61）に従います。
- 退けた案: 対局数の多さで選ぶ案は、データ量を見て質を測らないため退けました。勝率で選ぶ案は、対局の生成（#217）の後でないと測れないため退けました。固定の既定値の案は、精度の根拠がないため退けました。
- 抽出と分割は seed から決定的に行います。検証への振り分けはシャード名の SHA-256 で固定します（局面単位の分割はしません）。
- 学習基盤の出所は `light_league` と `official_league` の2種だけです。`league_all` と `league_random_subset` は `official_league`、`self_only` は `light_league` として扱い、実際の元は結果 JSON の `data_policy` に残します。出所の種類を増やす変更は学習基盤の担当に任せます（未了）。
- 学習器（specialist）は `learning_core.trainer.train` を使い、段階学習の計画は1段階（`final`）です。チェックポイントと結果 JSON は出力先に残ります。
- 高速化（D-54）は次のとおりです。
  - 学習基盤の既存の高速化を使います。GPU では bf16 の自動混合精度（`amp`）、デバイスの自動選択と理由の記録、スレッド数の上限（資源の分割）です。
  - 学習器が加えるものは `configure_acceleration` で有効にし、結果 JSON の `acceleration` に実際の値を残します。GPU では cuDNN の自動選択（benchmark）と TF32、CPU では非正規化数の即時ゼロ化（flush denormal）です。
  - 評価は推論モードで行い、GPU では学習と同じ bf16 の自動混合精度を使います。
  - 学習基盤に無いものは次を依存として残します（#428）。転送の固定メモリと非同期転送、`torch.compile` と channels_last、CPU の明示的な SIMD カーネル。いずれも学習基盤の変更が必要なため、#428 の担当で行います。
- 「学習→対局→再学習」の循環（D-54）は、対局の生成が #217 に依存するため未了です。依存: #217（履歴付き局面・対局の生成）。

## 13. 後続実装の分割案

後続の Issue は、依頼により発行していません。番号は未発行のままにします。

1. 縄張り・状態遷移・熟知度・学習補助（§1 から §8）: 実装済み（§14）。
2. 将棋 adapter（局面・合法手・手順前後を `OpeningTerritory` の文字列の識別子へ写す）: 依存: #217（履歴付き局面・合法手・終局判定）。未了。
3. #74 OpeningProvider を `RouteBook` へ包む adapter: 未了。依存: 2。
4. 学習器（specialist の学習と入口）: 実施（§12）。学習→対局→再学習の循環は依存: #217。
5. 縄張り専用 benchmark と BankenNunu パッケージの Model Registry 登録: 未了。依存: 2、4、リーグ対局の時間切れ判定（共通部分。Issue 番号は未確認）。

## 14. 完了条件と実装の対応

[#202](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/202) の完了条件と、その実装場所です。

| 完了条件                                           | 本書    | 実装場所                                                                                                                                                             | テスト                                                                                          | 状態                         |
| ---------------------------------------------- | ----- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------- | -------------------------- |
| `OpeningTerritory` の意味と I/F を確定                | §1    | `tools/banken_nunu/include/kadoka/banken_nunu/banken_nunu.hpp`（OpeningTerritory、validate_territory）                                                              | `tests/banken_nunu_test.cpp`（test_validation）                                                | 実施                         |
| ROUTE / IN / NEAR / OUT の状態遷移を定義               | §2    | `banken_nunu.hpp`（TerritoryTracker::step）、`src/banken_nunu.cpp`                                                                                                  | test_route_to_anchor、test_deviation_and_hysteresis、test_hysteresis_switch                    | 実施                         |
| 相手の定跡逸脱時の継続・fallback 境界を定義                     | §3、§4 | `banken_nunu.hpp`（TerritoryTracker::decide、band_of、DistanceCoverageScorer）                                                                                       | test_decide_sources、test_out_uses_fallback、test_distance_scorer                              | 実施（閾値は U-6）                |
| anchor-start 学習方式を定義                           | §5    | `banken_nunu.hpp`（choose_start、choose_anchor_index、sample_training_move）                                                                                         | test_anchor_start                                                                            | 実施                         |
| deviation mining を Dataset Recipe へ含める         | §6    | `banken_nunu.hpp`（classify_deviation、DeviationBucket）                                                                                                            | test_deviation_buckets                                                                       | 実施（Recipe の組み立ては学習器の依存: 4） |
| provenance schema を定義                          | §7    | `banken_nunu.hpp`（Provenance、validate_provenance、split_of、find_leaked_positions）                                                                                 | test_provenance                                                                              | 実施                         |
| specialist / familiarity / fallback を交換可能にする   | §9.2  | `banken_nunu.hpp`（SpecialistModel、FamiliarityScorer、FallbackStrategy、RouteBook）                                                                                  | test_decide_sources（差し替えの供給源）                                                                | 実施（具体的な専門モデルは依存: 4）        |
| #74 OpeningProvider との責務境界・再利用方法を文書化           | §10   | 本書（§10）。RouteBook が接続の I/F                                                                                                                                       | —                                                                                            | 文書化のみ（adapter は未了: 依存: 3）  |
| 通常学習 / OpeningProvider-only baseline との比較方法を定義 | §8.1  | `banken_nunu.hpp`（BaselineKind、ComparisonRun、comparison_errors）                                                                                                  | test_comparison_and_metrics                                                                  | 実施（実行は依存: 5）               |
| 将棋以外へ転用可能なゲーム非依存境界を維持                          | §9.3  | 実装全体が標準ライブラリのみ（局面と手は文字列の識別子）                                                                                                                                     | —                                                                                            | 実施                         |
| `doc/ai/banken_nunu/` に日本語正本を作成                | 本書    | `doc/ai/banken_nunu/BANKEN_NUNU_V1.md`                                                                                                                           | check_docs、check_links                                                                       | 実施                         |
| 後続実装 Issue へ分割                                 | §13   | 分割案のみ                                                                                                                                                            | —                                                                                            | 未了（発行は依頼により保留）             |
| 学習の頻度・データ選択（D-57）                              | §12   | `banken_nunu.hpp`（LearningSettings、is_training_turn、source_for_sample）、`tools/banken_nunu/learner.py`（LearnerSettings、run_learning、choose_policy、probe_policies） | `tests/banken_nunu_test.cpp`（test_learning_settings）、`tests/banken_nunu/learner_test.py`（8件） | 実施（循環は #217 に依存）           |
| specialist の学習器（D-54 の学習器部分）                   | §12   | `tools/banken_nunu/learner.py`                                                                                                                                   | `tests/banken_nunu/learner_test.py`                                                          | 実施（対局との循環は依存: #217）        |

## 関連

- [欠落リスト: nunu](../../development/gap_lists/nunu.md)
- [Issue カタログ（202〜74）](../../ai_catalog/ISSUES_202-74.md)
