# Model Merging / Task Arithmetic による Specialist 統合 v1

- 状態: v1 仕様（一部実装、一部は未実装。未実装の依存先は各表に明記）
- 最終確認日: 2026-12-23
- 関連: [Issue #253 の欠落リスト](../ai_catalog/ISSUES_301-252.md)、[親 Issue #205 の欠落リスト](../ai_catalog/ISSUES_251-203.md)、[Meta-selector / Confidence Router 系の欠落リスト](../ai_catalog/ISSUES_356-302.md)、[Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)

## 要約

同一の base モデルから opening、endgame、aggressive、defensive などに fine-tune した specialist を、重み空間で 1 つに統合できるかを研究するための枠です。統合（Task Arithmetic）、出力のアンサンブル、Meta-selector の 3 方式を、同じ計算量の条件で比べます。統合後は、specialist ごとの benchmark を必ず再評価し、性能の破壊的干渉を検出します。

本書の対象は、統合の数値処理（`kadoka::model_merge`）、計算量の計上、破壊的干渉の判定、結果からの係数調整です。学習済み重みの取得、対局ベンチマークの実行、比較ハーネスは本書の対象外で、依存先を明記して未実装とします。

## 目的

Issue #253 の目的は、次のとおりです。opening、endgame、aggressive、defensive などにfine-tuneした同一 base 由来の specialist を、重み空間で統合できるかを研究します。統合の結果を、ルーティングやアンサンブルの代わりとして採用するかは、比べて決めます。

## 注意

モデル統合は、routing や ensemble の代替とは限りません。統合、アンサンブル、Meta-selector を、同一の計算量条件で比べます。破壊的干渉を検出するため、各 specialist の benchmark を統合後にも必ず再評価します。再評価の無い統合は採用の根拠にしません。

## 対象と前提

- 対象は、同一 base 由来の specialist だけです。異なる base の重みは統合しません。
- 同じ層構成（パラメータ名と要素数）を持つことを、統合の前に検査します。
- 重みは平らな実数の列として扱います。`ParameterSet` は、パラメータ名から実数の列への対応で、名前順に走査されます。

## 3 方式と計算量

1 回の着手決定でかかる forward 回数を、方式ごとに数えます（`forward_passes`）。

| 方式 | 作るもの | forward 回数 | 数え方 |
| --- | --- | --- | --- |
| merge（Task Arithmetic） | 統合後の重み 1 つ | 1 | 統合モデルを 1 回呼ぶ |
| ensemble | specialist の出力の平均 | specialist の数 | 全 specialist を 1 回ずつ呼ぶ |
| meta-selector | 選択器の出力から 1 体を選ぶ | 選択器の回数 + 1 | 選択器を呼び、選ばれた specialist を 1 回呼ぶ |

同一計算量の比較では、この forward 回数を予算として揃えます。余った予算を探索量などに使う方法は、比較ハーネスの責務です。その比較ハーネスは未実装です（依存: 探索ランナーと対局ベンチマーク）。

## 重みの統合（Task Arithmetic）

specialist i のタスクベクトルを、τ_i = θ_i − θ_base とします。統合後の重みは、次の式で作ります。

θ_merged = θ_base + Σ λ_i τ_i

係数 λ_i は 0 以上 1 以下とします。既定値は λ_i = 1 / N（N は specialist の数）です。この既定値では、統合は重みの平均と一致します。

### 係数の選び方

| 案 | 採否 | 理由 |
| --- | --- | --- |
| λ_i = 1 / N | 採用（既定） | 加算の過大を防ぎ、重みの平均と一致する。説明しやすい |
| λ_i = 1（全部を足す） | 退けた | N 体を足すと、同じ方向の変化が重なって過大になる |
| λ_i を 1 より大きくする | 退けた | 既定の範囲外。必要性が出た時は、仕様とテストを同時に更新する |

既定の係数から調整する方法は、後述の「結果からの係数調整」で行います。

## 破壊的干渉の判定

統合後の重みで、specialist ごとに benchmark の勝率を再評価します。統合前（単独）の勝率との差を取ります。差が許容幅を下回る時、その specialist は破壊的干渉とみなします。

- 差 = 統合後の勝率 − 単独の勝率
- 破壊的干渉 = 差 < −許容幅
- 許容幅は呼び出し側が決めます。既定値は置きません（隠れた値を避けるため）。0 以上の有限値です。
- 統合後の再評価が無い specialist は、判定を拒否します（`std::invalid_argument`）。

破壊的干渉を検出したら、報告します。その後の扱い（統合を採用しない、係数を調整するなど）は、ハーネスと後述の係数調整で決めます。

## 結果からの係数調整

破壊的干渉の判定結果から、次の統合の係数を調整します。

| 判定 | 調整 |
| --- | --- |
| 破壊的干渉 | λ ← λ × (1 − step) |
| 性能が下がらなかった（差 ≥ 0） | λ ← λ + step × (1 − λ) |
| 低下が許容幅内 | 変えない |

step は 0 より大きく 1 以下です。λ が 0 の specialist も、性能が下がらなければ 0 から回復できます。

## 実装の状況

| 項目 | 状態 | 実装箇所・依存 |
| --- | --- | --- |
| タスクベクトルの作成と層構成の検査 | 実装済み | `task_vector`（`tools/model_merge/src/model_merge.cpp`） |
| Task Arithmetic による統合 | 実装済み | `merge_task_arithmetic` |
| 係数の既定値 1 / N | 実装済み | `uniform_coefficients` |
| 出力のアンサンブル（平均） | 実装済み | `ensemble_average`（出力の平均まで。対局での利用は未実装） |
| Meta-selector の選択（最大のスコア、同点は先頭） | 実装済み | `select_specialist`（選択器の学習は未実装。依存: 学習データと specialist の学習結果） |
| 方式ごとの forward 回数の計上 | 実装済み | `forward_passes` |
| 破壊的干渉の判定（再評価必須） | 実装済み | `detect_destructive_interference`（判定の入力となる再評価の実行は未実装。依存: 対局ベンチマーク） |
| 結果からの係数調整 | 実装済み | `adjust_coefficients`（自動で繰り返すループは未実装。依存: 比較ハーネスと再評価） |
| merge・ensemble・Meta-selector の同一計算量比較 | 未実装（依存: 探索ランナー、対局ベンチマーク、学習済み specialist の重み） | 未作成 |
| 実際の重みを使う統合の検証 | 未実装（依存: 同一 base の specialist の学習と checkpoint の取得） | 未作成 |
| 同一 base であることの checkpoint 上の確認 | 未実装（依存: checkpoint 管理で base の hash を記録すること） | 未作成 |

## 完了確認

`kadoka_model_merge_test` は、次を検査します。

- タスクベクトルが specialist − base になること、層構成の不一致を拒否すること
- 係数 1 / N の統合が重みの平均と一致すること、係数 1 の単独統合が specialist と一致すること
- 係数の数・範囲・NaN、specialist の 0 件、層構成の不一致を拒否すること
- アンサンブルの平均、Meta-selector の同点処理、空と NaN の拒否
- forward 回数（merge は 1、ensemble は個数、meta-selector は選択器の回数 + 1）
- 許容幅を超える低下の検出、許容幅内の低下と改善の非検出、再評価の欠落の拒否
- 係数調整（破壊的干渉での縮小、改善での 1 への接近、許容幅内の維持、0 からの回復）

`kadoka_shogi_model_merge` は、通常の C++ ビルドへ含まれます（`CMakeLists.txt`）。
