# 教師合意（Teacher Consensus）v1

- 状態: v1 仕様
- 最終確認日: 2026-12-31
- 関連: [Multi-engine Relabeling v1](MULTI_ENGINE_RELABELING_V1.md)、[Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)、Issue #563

## 要約

複数の教師（評価器）の候補手評価を、尺度を混ぜずに「教師内順位」「尺度別regret」「合意度」へ変換します。cp・詰み・WDLの値は生平均しません。教師内の比較だけで順位を決め、評価欠損と教師の失敗を区別します。失敗した教師は合意度の分母に入れません。

## 目的と範囲

- 対象: 候補手ごとに教師の評価値を受け取り、教師ごとの順位・regret・1位候補手・合意度を返す計算。
- 対象外: 教師の評価そのもの、詰み値の写し方（呼び出し側が決める）、既存の relabel バッチへの組み込み、学習データの書き出し。

## 入出力契約

| 項目 | 契約 |
| --- | --- |
| 尺度 | `cp`（大きいほど良い）、`mate`（手番側の大きいほど良い値に写したもの）、`wdl`（0以上1以下、大きいほど良い） |
| 欠損 | 候補手の値が無い。順位・regretは nullopt（0埋めしない） |
| 失敗 | 教師の評価全体が無い。値は全て欠損でなければならず、順位・regretは nullopt |
| 順位 | 教師内で値の大きい順。同点は同順位（1始まり） |
| regret | 教師内の最良値との差。尺度の単位のまま記録する（尺度を混ぜない） |
| 合意候補 | 評価教師の1位集合で、1位に入った教師数が最大の候補手（同数は添字の小さい方）。評価教師が無ければ無し |
| 合意度 | 合意候補を1位に含む評価教師数 / 評価教師数。合意候補が無ければ無し |

不正入力（候補手数0、教師0件、教師ID空・重複、値の長さ不一致、非有限値、wdlの範囲外、失敗教師に値がある場合）は `std::invalid_argument` で拒否します。入力は変更しません。

## 実装の所在

- 公開API: `tools/teacher_consensus/include/kadoka/teacher_consensus/teacher_consensus.hpp`（`build_teacher_consensus`）
- 実装: `tools/teacher_consensus/src/teacher_consensus.cpp`
- CMake: `kadoka_shogi_teacher_consensus`（ライブラリ）、`kadoka_teacher_consensus_test`（CTest）

## 試験（fixture）

`tests/teacher_consensus_test.cpp` が次を検証します。

| fixture | 確認する内容 |
| --- | --- |
| cp の同点 | 同点は同順位。最良値との差がregretになる |
| 詰み尺度 | mate の値が cp と混ざらず、mate 内の順位・regretだけで比べる |
| 欠損と失敗 | 欠損を0埋めしない。失敗教師は順位を持たず、評価教師の分母に入らない |
| 合意と同数 | 1位集合の多数決で合意候補を選ぶ。同数は添字の小さい方 |
| 教師順序の入替 | 教師の並びを逆にしても順位・1位候補・合意数が変わらない |
| 評価教師なし | 全教師失敗・全値欠損のとき合意候補と合意度を持たない |
| 不正入力 | 契約違反を `invalid_argument` で拒否する |
| 固定seed比較 | 下記の比較。不変条件（順序不変、regret非負、順位範囲、合意度範囲）を200件で確認する |

## 固定seed比較（既存との比較）

- seed: 563。線形合同法で教師数2〜4、候補手数2〜5、尺度（cp・mate・wdl）の循環、失敗教師（約1/10）、欠損（約1/6）を生成する。
- 基準: 尺度を混ぜた生平均（失敗していない教師の値を候補手ごとに平均し、最大を選ぶ）。本番では使わない比較用の基準。
- 結果（`kadoka_teacher_consensus_test` の標準出力）: `cases=200 with_consensus=199 naive_mismatch=101 failed_teachers=61`
- 読み方: 合意候補が決まった199件のうち101件で、生平均の基準と合意候補が異なった。差の原因は、尺度の混在（mate の値が他の尺度を支配する）と推定する。原因ごとの内訳は測っていない。
- 不変条件の結果: 200件すべてで、教師順序の逆転に対して合意候補と合意数が変わらず、regretは非負、順位は候補手数の範囲内だった。

## 既存の relabeling との関係

- main の Multi-engine Relabeling v1 は、各 backend の結果を独立した行として保持し、disagreement を元データと併せて確認できるようにします。候補手の評価値を集約する処理は main に無いため、本モジュールと機能が重複する箇所はありません。
- 本モジュールは既存 API を変更しません。Confidence Scorer の `engine_disagreement`（0から1）への変換は、利用側が本モジュールの結果から行います。その式は本 v1 では定めません。

## 未解決事項

- 合意度を `engine_disagreement` へ写す式は未定義（別 Issue で決める）。
- 詰み値の写し方（手数に応じた値の割り当て）は呼び出し側の責任で、本 v1 では定めません。
- 性能（大きな候補手数での計算量）は未測定です。候補手数が少ない前提で、順位計算は候補手数の2乗の計算量です。
