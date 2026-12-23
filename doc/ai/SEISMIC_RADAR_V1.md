# 震度レーダー v1（仮想摂動による脆弱性の探索）

- 目的: 局面の構造グラフへ固定の仮想摂動（probe）を加え、有界な伝播で脆弱地点（SeismicMap）・断層（FaultLine）・震源（Epicenter）を求め、候補手の震度評価（SeismicScore）を出す純粋な計算の仕様と実装を定義します。
- 状態: v1 の core（盤面非依存）を実装済み（テスト付き、CMake に登録済み）。盤面からの構造グラフ作成（Core adapter）、探索への統合、GUI、データセット、物理実験（#384）は後続です。
- 最終確認日: 2026-12-23
- 関連: [αβ探索 v1](tree/ALPHA_BETA_SEARCH_V1.md)（評価関数の交換）、[逃げ恥 Courage ablation v1](FEAR_LAB_V1.md)（同じ base での比較手法の参考）、Issue #390・#387（運命の案内人は目的指向、本仕様は脆弱性探索）。

## 要約

震度レーダーは、良い手を探す前に盤面の地盤を調べます。盤面の特徴を節と辺の小さな構造グラフにし、固定の7種の probe を重要地点へ1つずつ加えます。probe は盤面を改変せず、節の安定度へ損失を与えます。損失は支えの辺を通じて深さ3までしか伝わらないので、無限に伝播しません。得られた震度（連続値）から SeismicMap と FaultLine を作り、1手番に一度だけ作ってから、上位の候補手の刺激（敵の震源）と補強（自陣）を測ります。候補手の評価は `SeismicScore = alpha * AttackSeismicGain + beta * ReinforcementGain + gamma * BaseValue` で、基本評価が下限を下回る候補は選びません。

## 対象と対象外

| 項目                                                     | 扱い                                 | 根拠                         |
| ------------------------------------------------------ | ---------------------------------- | -------------------------- |
| StructuralNode / StructuralEdge / StructuralGraph      | 実装                                 | #390 の完了条件                 |
| fixed ProbeSet（7件）と SeismicResult                      | 実装                                 | #390 の完了条件                 |
| bounded propagation（深さ上限3）と Aftershock                 | 実装（ラウンド 1..3 を Aftershock とみなす）    | #390 の完了条件                 |
| SeismicMap（重要地点の震度と安定の余裕）                              | 実装                                 | #390 の完了条件                 |
| FaultLine と Epicenter                                  | 実装（辺をたどる有界な探索）                     | #390 の完了条件                 |
| AttackSeismicGain / ReinforcementGain / strength floor | 実装                                 | #390 の完了条件                 |
| TurnContext cache と telemetry                          | 実装（候補手の間で共有）                       | #390 の完了条件                 |
| deterministic fixtures                                 | 実装（`tests/seismic_radar_test.cpp`） | #390 の完了条件                 |
| 盤面から構造グラフを作る Core adapter                              | 対象外（前提不足。下記）                       | 盤面と利きの取得部品が必要              |
| 探索への統合（SpecialtyObjective 化）                           | 対象外（#378 の後続）                      | TurnContext を探索に渡す口が要る     |
| Pure / Reference（`pure_*_v1`）                          | 対象外（後続）                            | 統合版の部品が無いため、参照式を先に決める必要がある |
| GUI（震度レーダーの表示）                                         | 対象外（#323 の後続）                      | 表示の部品が無い                   |
| データセットと学習（FragilityPredictor など）                       | 対象外（後続）                            | 実戦データの収集が要る                |
| 物理実験（PHYSICS_SEISMIC、#384）                             | 対象外（v0 の source of truth にしない）     | 本文の方針                      |

## 構成

- `tools/seismic_radar/include/kadoka/seismic_radar/seismic_radar.hpp` と `src/seismic_radar.cpp`: 型・検査・probe・SeismicMap・FaultLine・候補手の評価。
- `tests/seismic_radar_test.cpp`: 検証（CTest 名 `kadoka_seismic_radar_test`）。
- `CMakeLists.txt`: ライブラリ `kadoka_shogi_seismic_radar` とテストの追記のみ。盤面や Core には依存しません。

## 固定の仕様

- 構造グラフ: 節は id（添字と一致）・特徴の種類・地点（0〜80）・安定度（[0,1]）を持ちます。辺は（支え, 依存, 伝達 [0,1]）の有向で、自己ループは禁止です。
- 固定 ProbeSet（順序も固定）: 利き+1、利き-1、守りの除去、攻めの追加、筋の開閉、要所の占有、利き数の減少。`probes_per_square` はこの先頭から取ります（既定 4）。
- 仮想摂動: 対象の節の安定度から probe の損失を引きます（盤面は変えません）。損失は安定度を超えません。
- 有界な伝播: ラウンドごとに、直前に損失を受けた節から辺の伝達の強さを掛けた量を、依存する節へ渡します。ラウンド数は `propagation_depth`（既定 3、上限 3）で止まるので、循環があっても有限です。
- 損傷: LocalDamage は震源の損失、PropagatedDamage は他の節の損失の合計、CollapseMagnitude はその和です。増幅率は PropagatedDamage / LocalDamage（震源が0なら0）です。
- SeismicIntensity(x): 地点の probe の CollapseMagnitude の平均（連続値。頭打ちはしない）。
- StabilityReserve(x): `1 / (1 + SeismicIntensity(x))`。揺れに強いほど1に近づきます。
- SeismicMap: 重要地点（安定度の昇順、同点は添字の昇順、上限 16）の震度・余裕・増幅率。
- FaultLine: 震度が断層の震源の下限以上の地点から、伝達が断層の辺の下限以上の辺だけを、深さの上限までたどった節の並び（長さ2以上）。展開数は予算（既定 4096）で止め、`budget_exhausted` を記録します。並べ替えは震源の震度の降順、長さの降順、節の並びの昇順です。
- AttackSeismicGain(a): 候補の刺激した節のうち SeismicMap に入る節の震度の最大（入らなければ0）。
- ReinforcementGain(a): 補強した節の安定度を増分だけ上げ、SeismicMap の各地点の震度を再計算した時の低下の合計。
- SeismicScore(a) = alpha * AttackSeismicGain + beta * ReinforcementGain + gamma * BaseValue。基本評価が `base_strength_floor` 未満の候補は選びません（eligible = false）。
- 候補の選択: 入力順（基本評価の降順を想定）の先頭 `root_top_n`（上限 8）件から、下限を満たし SeismicScore が最大のもの。同点は先に出た候補。下限を満たす候補が無い時は空を返し、呼び出し側が基本探索の手へ戻します。

## 仮の値（#390）

以下の値は v1 の既定案です。実測で定義し直す前提で、コードの同じ行に #390 を書いています。

| 名前                                       | 既定値             | 役割                |
| ---------------------------------------- | --------------- | ----------------- |
| probe の損失（7件）                            | 0.20〜0.40       | probe ごとの仮想摂動の大きさ |
| collapse_threshold                       | 0.1             | 崩壊とみなす残存安定度の下限    |
| fault_coupling_threshold                 | 0.5             | 断層の辺とみなす伝達の下限     |
| fault_intensity_threshold                | 0.2             | 断層の震源とみなす震度の下限    |
| max_fault_lines / fault_expansion_budget | 8 / 4096        | 断層の出力数と探索の予算      |
| reinforcement_delta                      | 0.2             | 補強による安定度の増分       |
| alpha / beta / gamma                     | 1.0 / 0.5 / 1.0 | SeismicScore の重み  |
| base_strength_floor                      | -0.5            | 基本評価の下限           |

## 採用した判断（未確定だった部分）

- Aftershock は、1次の崩壊（ラウンド0）の後のラウンド1〜3として表します。Aftershock の連鎖表示は GUI 側で作ります。
- Reinforcement は、補強した節の安定度を増やして重要地点の震度を再計算する方式にしました。盤面は変えず、探索の補助として構造グラフの上でだけ行います。
- 候補の刺激と補強は、呼び出し側が節の添字で渡します（盤面の手からの変換は adapter の仕事）。
- 辺の伝達は減衰させず、損失の上限（安定度）と深さの上限だけで止めます。増幅は、複数の経路が合流した時に起きます。
- 仮想盤面を合法な実局面と混同しないよう、core の型は盤面の型に依存させず、probe の結果は評価に使うだけで、着手の正否の根拠にはしません。

## 前提不足（未解決）

- 盤面から構造グラフ（節・辺・安定度）を作る adapter: 利き・守り駒・支えの依存を、Core の局面と合法手から取る部品が必要です（#217 の履歴・合法手・終局判定を使う想定）。このリポジトリの現在の main では、この adapter の入り口はまだ作っていません。
- 探索への統合（#378 の SpecialtyObjective）と、TurnContext を候補手の生成と共有する口。
- Pure / Reference（`pure_*_v1`）、GUI（#323）、データセット（#390 の dataset recipe）、物理実験（#384）。

## 検証

- `kadoka_seismic_radar_test`: 入力検査、固定 ProbeSet の順序、鎖と循環の伝播（深さ上限で停止）、安定度による損失の上限、SeismicMap の決定性と上限、FaultLine の長さ・個数・並び・予算、候補手の SeismicScore・下限・選択（root_top_n の限定を含む）を確かめます。
