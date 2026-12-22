# 震度レーダー v0（仮想摂動による脆弱点・断層・連鎖崩壊の探索）

- 目的: 局面の構造ノードへ固定の仮想摂動（probe）を加え、小さな変化が何段先まで伝わるかを測る「地質調査AI」の v0 を定めます。
- 状態: 実装済み（純粋な C++ の feature 水準 core、テスト付き、CMake に登録済み）。Core 局面からのグラフ生成、GUI、物理実験、データ校正は後続です（#390）。
- 最終確認日: 2026-12-22
- 承認: 主担当 / 承認日: 2026-12-22
- 関連 Issue: [#390](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/390)
- 関連: [αβ探索 v1](tree/ALPHA_BETA_SEARCH_V1.md)、[悪手評価 I/F v1](katai_yatsu/BAD_MOVE_EVALUATOR_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

震度レーダーは、良い手を直接探す AI ではなく、**現在の構造が小さな揺れに対してどこから崩れるか**を測る AI です。v0 は、構造ノード（駒・利き・支えなどの特徴を升に結びつけたもの）と、その支えの依存辺からなる小さなグラフを入力に取ります。固定の4種の probe を地点ごとに加え、有界な深さ（既定 3）までの伝播を決定的に計算します。結果として、震度マップ（SeismicMap）、断層線（FaultLine）、候補手ごとの攻撃震度利得・自陣補強利得・震源（Epicenter）を返します。学習は行わず、同じ入力と同じ設定からは必ず同じ結果を返します。

## 設計判断

### 学習を入れない理由

Issue は、実戦の崩壊から震度ラベルを校正する後続案（FragilityPredictor など）と、非学習の v0 を区別して書いています。v0 の完了条件は、構造・固定 probe・伝播・震度マップ・断層線・震源・補強・決定性のテストです。学習器は完了条件にありません。Issue も「非学習型には学習を強制しない」「採用条件は同一条件の未学習評価で判定する」と定めています。そのため v0 は学習を持ちません。対局結果から数値を自動で書き換える経路も作りません。数値は設定（`SeismicConfig`）として外から渡し、既定値は仮の値として #390 を付けます。校正の経路は、データセットの録り方を定めた後続作業（#390）で別に扱います。

### 数値を自動更新しない理由

Issue の採用条件は「同一条件の未学習評価で固有目的が改善すること」です。対局結果で数値を自動更新すると、この条件を検証しにくくなります。そこで v0 では、数値の変更は設定の変更として記録し、評価実験で判定します。自動更新の経路は #390 の後続で、採用条件を満たす実験が揃った時に作ります。

## 入力と出力

### 構造グラフ（StructuralGraph）

- `StructuralNode`: `id`（一意）、`type`（特徴の種類）、`square`（升の番号 0〜80）、`own`（自陣なら true）、`stability`（`[0, 1]`、1 は強い地盤）、`importance`（`[0, 1]`、probe 地点の選び方に使う）。
- `StructuralEdge`: `support` が崩れると `dependent` が影響を受ける依存辺。`coupling`（`[0, 1]`）は伝わりやすさ。
- 入力の検証: 値が有限で範囲内、id が一意、辺の端点が存在すること、自己ループでないこと。違反は `std::invalid_argument` で拒否します。
- v0 は盤面から直接グラフを作りません。盤面からの特徴抽出（Core adapter）は #217 の完了後に接続します（#390）。

### 固定 probe（ProbeSet）

probe は次の4種で、強さ（`strength`）は固定値です。

| probe               | 意味       | 強さ（仮）      |
| ------------------- | -------- | ---------- |
| `ControlPressure`   | 利きへの圧力   | 0.5（#390）  |
| `DefenderRemoval`   | 守り駒の除去感度 | 1.0（#390）  |
| `LineOpen`          | 筋の開閉感度   | 0.75（#390） |
| `MobilityReduction` | 利きの減少感度  | 0.25（#390） |

局面を変更せず、特徴の水準の仮想変更として扱います。仮想変更は合法局面と混同しません。

### 局所損傷と伝播

- 局所損傷: `local = strength * (1 - stability(x))`。安定度 1 の地点は揺れても損傷しません。
- 伝播: 幅優先で、依存辺 `u -> v` ごとに `incoming = damage(u) * coupling * (1 - stability(v))` を計算します。`incoming < min_damage` の辺は打ち切ります。各ノードは1回の probe で最大1回だけ訪問します。これにより循環があっても止まります。
- 深さの上限は `propagation_depth`（既定 3、許される値は 1〜3）です。上限で止まり、次の層が残った時は `depth_limit_reached` を立てます。無限の伝播は禁止です。
- 増幅率: `amplification = propagated / local`（local が 0 なら 0）。

### 震度マップ（SeismicMap）

重要な地点は、`importance` の降順（同点は id の昇順）で上位 `important_squares` 件です。地点 x の震度は、固定 probe 全体の平均です。

- `intensity(x) = mean_p (local(x, p) + propagated(x, p))`
- `amplification(x)`: probe の平均増幅率。
- `propagation_depth(x)`: probe の最大伝播深さ。
- `stability_reserve(x) = clamp(1 - intensity(x), 0, 1)`。揺れても評価がほぼ変わらない強い地盤を表します。

### 断層線（FaultLine）

各 probe の伝播で、最も深く、同深さなら損傷の大きいノードへの経路を取ります。経路が2ノード以上で、総伝播量が `fault_threshold` 以上なら断層線にします。同じ経路は1件にまとめ、強さの降順に並べます。

### 候補手の評価（Epicenter、攻撃・補強）

候補手は、基本価値（`base_value`）と、各ノードの安定度の変化（`changes`）を持ちます。

1. 基本価値の高い順に、上位 `root_top_n` 件だけを震度で測ります（既定 8、#390）。それ以外は評価対象外です。
2. 変化後の安定度で、同じ地点・同じ probe の震度を再計算します。
3. `AttackSeismicGain = Σ_敵地点 max(0, 変化後の震度 - 元の震度)`
4. `ReinforcementGain = Σ_自陣地点 max(0, 元の震度 - 変化後の震度)`
5. `Epicenter` は、敵地点のうち震度の増加が最大の地点です。増加が無ければ無しです。
6. `SeismicScore = alpha * AttackSeismicGain + beta * ReinforcementGain + gamma * base_value`
7. 基本価値が `strength_floor` 未満の候補は選びません。残りのうち SeismicScore が最大の候補を選びます。同点は入力順で先の候補です。有効な候補が無ければ `nullopt` を返します。

### テレメトリ

`SeismicTelemetry` は、適用した probe 数、訪問したノードの総数、最大伝播深さ、深さの上限で止まったかを返します。

## 既定値（仮の値）

| 設定                         | 既定   | 意味                 | 扱い      |
| -------------------------- | ---- | ------------------ | ------- |
| `important_squares`        | 16   | 重要地点の数の上限          | 仮（#390） |
| `probes_per_square`        | 4    | 地点ごとの probe 数（1〜4） | 仮（#390） |
| `propagation_depth`        | 3    | 伝播の深さの上限（1〜3）      | 仮（#390） |
| `root_top_n`               | 8    | 震度で測る候補の数          | 仮（#390） |
| `min_damage`               | 0.01 | 伝播を打ち切る損傷の下限       | 仮（#390） |
| `fault_threshold`          | 0.1  | 断層線とみなす総伝播量の下限     | 仮（#390） |
| `alpha` / `beta` / `gamma` | 1.0  | 攻撃・補強・基本価値の重み      | 仮（#390） |
| `strength_floor`           | 0.0  | 基本価値の下限（強さの床）      | 仮（#390） |

すべての既定値は初期の提案です。実測後に決めます（#390）。

## 完了条件の状態

| 完了条件                                  | 状態  | 根拠（実装箇所）                                                                  |
| ------------------------------------- | --- | ------------------------------------------------------------------------- |
| StructuralNode / Edge                 | 達成  | `seismic_radar.hpp` の `StructuralNode`、`StructuralEdge`、`StructuralGraph` |
| 固定 ProbeSet と SeismicResult           | 達成  | `fixed_probe_set`、`probe_node` と `SeismicResult`                          |
| SeismicMap / FaultLine / Epicenter    | 達成  | `analyze`、`select_seismic_candidate`                                      |
| 有界な伝播                                 | 達成  | `propagation_depth` の上限と訪問済みの記録                                           |
| AttackSeismicGain / ReinforcementGain | 達成  | `CandidateScore`                                                          |
| 強さの床                                  | 達成  | `strength_floor` と `CandidateScore::eligible`                             |
| TurnContext のキャッシュ                    | 部分  | 震度マップは `SeismicAnalysis` に1回だけ作る。局面ごとのキャッシュ層は #390 の後続                    |
| 決定的な fixture                          | 達成  | `tests/seismic_radar_test.cpp`                                            |
| テレメトリ                                 | 達成  | `SeismicTelemetry`                                                        |
| Pure / Reference 登録                   | 未実装 | #390 の後続（`pure_seismic_probe_v1` などの登録）                                   |
| GUI 設計                                | 未実装 | #390 の後続                                                                  |
| dataset recipe                        | 未実装 | #390 の後続（校正用データの録り方）                                                      |
| #384 の物理実験                            | 未実装 | #390 の後続（research backend として任意）                                          |
| Core 局面からのグラフ生成                       | 未実装 | #217 の完了後に接続（#390）                                                        |

## 非目標

- 通常評価への置換。震度は既存の評価や探索を置き換えません。
- 盤面の合法性の変更。仮想変更は局面を変えません。
- 学習器と数値の自動更新（上の設計判断を参照）。

## 検証

- テスト: `ctest --test-dir build -R seismic_radar_test --output-on-failure`
- 検査: `python3 tools/check_docs.py doc`、`python3 tools/check_links.py doc/ai/SEISMIC_RADAR_V0.md`
