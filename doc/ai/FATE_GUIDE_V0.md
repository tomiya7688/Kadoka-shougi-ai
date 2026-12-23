# 運命の案内人 v0 設計

- 目的: 相手の望ましい未来の前提条件を依存グラフとして逆算し、複数の未来で共有される前提（因果鎖の弱点）を、安全な候補の中で壊す手を選ぶ目的関数を定める。
- 状態: v0 の純粋部分を実装済み（Issue #387 の一部）。未来の検出・前提の抽出（Core 盤面と PV が必要）、Core adapter、Registry、GUI、telemetry の保存、オフライン因果再分析は未実装。
- 最終確認日: 2026-12-23
- 関連文書: [ISSUES_428-357（#387 の完了条件）](../ai_catalog/ISSUES_428-357.md)、[ROM v0](ROM_DISENGAGEMENT_V0.md)（候補ごとの特徴量と安全床の書き方の参照）、[Specialty 共通骨組み](../../tools/specialty)

## 要約

運命の案内人は、相手の有望な未来（例: 飛車の2筋侵入）から、その成立に必要な前提を逆向きに辿り、前提のグラフを作ります。複数の未来が同じ前提に依存するほど、その前提の危険度（Criticality）が高くなります。候補手は、壊せる前提の危険度の減少量（FateBreakScore）で評価し、基礎評価が最良から大きく下がる手は安全床で除外します。

v0 の実装（`tools/fate`）は、呼び出し側が作った未来・前提・候補手の特徴量を入力とする純粋関数です。盤面を読まず、局面を変更しません。

## 範囲

- 対象: `tools/fate`（ライブラリ `kadoka_shogi_fate`、試験 `fate_test`）、`tests/fate_test.cpp`。
- 実装済み: 未来と前提の型（FutureEvent・PrerequisiteInput）、FateGraph の構築と予算（K 本の線・N 個の前提）、前提の共有、辺の割合、Criticality、FateBreakScore、候補数の予算（N 個）、安全床、同点の扱い、入力検証、グラフの統計。
- 未実装（前提不足）: 下の「未解決事項」を参照。

## 構成

```mermaid
flowchart LR
  Ev[未来と経路の入力] --> Build[build_fate_graph]
  Pre[前提の特徴量の入力] --> Build
  Build --> G[FateGraph]
  G --> Crit[criticality_map]
  Crit --> Break[fate_break_score]
  Cand[候補手と壊れる前提] --> Break
  Break --> Sel[select_fate_break]
  Sel --> Move[指し手]
  G --> Stats[graph_stats]
```

- `fate_graph`: 未来・前提・辺の型、予算の適用、グラフの構築（`build_fate_graph`）、統計（`graph_stats`）。
- `fate_objective`: 前提ごとの Criticality（`criticality_map`）、候補手の FateBreakScore（`fate_break_score`）、安全床つきの選択（`select_fate_break`）。

## 未来と経路

未来（`FutureEvent`）は、種類・線の番号・危険度（value）・信頼度（confidence）・成立経路（routes）を持ちます。

- routes の外側は OR（代替経路）、内側は AND（同時に必要な前提キー）です。
- v0 の対象の種類は次の8つです（`FutureEventKind`）: 詰み攻め、玉周辺への侵入、大きな駒得、成り、線の開通、突破、重要な升の占有、玉の逃げ道の除去。
- 種類ごとの検出条件は呼び出し側が決めます。本モジュールは種類を識別子として扱います。

## 前提と予算

前提（`PrerequisiteInput`）は、キー・種類（`FateNodeType` の7種）・証拠（仮説か証明済みか）・信頼度・破壊費用を持ちます。

| 予算   | 既定値 | 意味                                                            |
| ---- | --- | ------------------------------------------------------------- |
| K    | 4   | 使う相手の有望な線の本数。`line_index` が K 未満の未来だけを使う                     |
| N    | 32  | 予算内の前提の数。routes が参照する前提を入力の順に並べ、先頭 N 個を予算内にする         |
| 候補数  | 8   | 基礎評価の高い順に、評価する根の合法手の数                                         |

予算外の前提は未来の成立条件として数えますが、破壊の対象にはしません（保守的な扱い）。

## Criticality

候補手が壊した後の状態（壊された前提の集合 D）で、前提 P ごとに次を求めます。

- 生き残った経路: 経路のうち D の前提を含まないもの。残った経路が1つも無い未来は消えたものとします。
- Necessity(P): 生き残った経路のうち P を含む割合の最大値（経路の割合による近似）。
- FutureDamage(P): P に依存する生き残った未来の value × confidence の和。
- SharedDependency(P): P に依存する生き残った未来の数。
- Confidence(P): 前提の信頼度。仮説は `hypothesis_discount` を掛ける。

```
Criticality(P | D) = 0                                   （P が D に含まれる時）
                   = Necessity × FutureDamage × SharedDependency × Confidence / (DestroyCost + epsilon)
```

`hypothesis_discount` の既定値 0.5 と安全床の許容差 50 cp は仮の値です（#387）。実測後に定義します。

## FateBreakScore と選択

候補手 a が壊す前提の集合を D_a（予算内のものだけ）とします。

```
FateBreakScore(a) = sum_P [ Criticality(P | ∅) - Criticality(P | D_a) ]
```

選択の規則は次のとおりです。

1. 基礎評価の高い順（同点は入力の順）に、候補数の上限 N 個まで取る。
2. 最良の基礎評価 - floor_margin_cp 以上の候補を安全とする（安全床。`use_strength_floor` が false の時は全候補が安全）。
3. 安全な候補の中で FateBreakScore が最大の手を選ぶ。同点は基礎評価が高い方、それも同点なら入力の順。

安全な候補が無い時は選ばれず、理由は `no_safe_candidate` です。候補が無い時は `no_candidates` です。

## 代替経路の扱い

OR の経路があると、前提を1つ壊しても未来は残ることがあります。残った経路の前提は必要性が上がるため、その前提を壊す得は小さくなります（`criticality_map` が生き残った経路だけで Necessity を求めるため）。これは「壊しても別経路で成立する前提を、先に壊しても無駄」という判断を表します。

## テスト

`tests/fate_test.cpp` で次を検査します（決定論的なフィクスチャ）。

- 共有前提を壊す手の得（12）が、単独の前提を壊す手の得（6）より大きいこと。
- 代替経路が残る時、片方の前提を壊す得が 0 になり、未来が消える前提の得（1）より小さいこと。
- 仮説の割引（得 1）と、証明済み（得 2）の違い。
- 前提数の予算で、予算外の前提の得が 0 になること。
- 線の予算 K で、範囲外の未来と前提が除かれること。
- AND の辺の割合 1、OR の辺の割合 0.5。
- 安全床の有無で選ばれる手が変わること。
- 同点の扱い（入力の順、基礎評価の高い順）。
- 候補数の予算（評価外の手は選ばれない）。
- 空の候補、入力の検証（重複・未知キー・空の経路・非有限値・範囲外の設定）。

## 未解決事項（前提不足と後続単位）

- FutureEventDetector（盤面と PV から未来を検出する固定の v0 検出器）: Core の盤面と、AlphaBeta の PV が必要です。本モジュールは検出結果を入力として受けます。
- PrerequisiteExtractor（未来の直前局面を逆向きに見て前提を抽出する処理）: 同じく Core と PV が必要です。
- Core adapter、SpecialtyObjective 化、TurnContext での FateGraph の共有: 後続単位です。
- Registry 登録、固定条件の対局、GUI 表示、telemetry の JSON Lines 保存: 後続単位です。
- Pure/Reference（`pure_fate_*_v1`）、FutureEvent ablation、オフライン因果再分析の recipe: 後続単位です。
- 因果の確定: 本 v0 の Necessity は経路の割合による近似で、因果の証明ではありません。反事実の再探索による検証は後続単位です。

## 完了条件（#387 の一覧との対応）

| 完了条件                                    | 状態                                  |
| --------------------------------------- | ----------------------------------- |
| FutureEvent contract                    | 実装（入力の型と検証）                         |
| fixed v0 event detectors                | 未実装（前提不足。上の未解決事項）                   |
| FateNode/FateEdge                       | 実装                                  |
| prerequisite extractor                  | 未実装（前提不足。入力で受ける）                    |
| shared dependency aggregation           | 実装（同じキーの前提を1ノードに集約）                 |
| Criticality                             | 実装                                  |
| DestroyCost                             | 実装（前提ごとの入力。0 除算は epsilon で避ける）       |
| FateBreakObjective                      | 実装（純粋関数。SpecialtyObjective 化は後続）      |
| top-N/K budget                          | 実装（候補数 N・線 K・前提数 N）                 |
| TurnContext shared graph                | 未実装（後続。グラフは局面由来で候補間で共有できる形）         |
| deterministic fixtures                  | 実装（`tests/fate_test.cpp`）             |
| telemetry                               | 一部（`graph_stats`。保存は後続）               |
| Pure/Reference・GUI・offline recipe      | 未実装（後続）                             |
