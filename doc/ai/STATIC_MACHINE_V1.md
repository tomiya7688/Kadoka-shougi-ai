# スタティックマシン v1（最初の単位）

- 目的: 着手前後の盤面変化量を最小化する手を選ぶ単位と、その累積・強制変化量・識別名を定義する。
- 状態: 実装中（Core 非依存の単位のみ。残りは後続単位で、依存先を各項目に明記）
- 最終確認日: 2026-12-24
- 関連: [Issue #360 スタティックマシン](../ai_catalog/ISSUES_428-357.md)、ダイナミックマシン v1（#359、BoardDelta の正本。origin/main の doc/ai/tree/DYNAMIC_MACHINE_V1.md。本ブランチの基点には未収録）、[Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)
- 範囲: 特徴量の変化量（StaticFootprint）の算出、argmin 選択、累積変化量（CumulativeFootprint）、強制変化量（ForcedChange）、Pure/Reference の識別名。
- 対象外（未実装、依存を明記）: 下の「後続単位」を参照。

## 要約

スタティックマシンは「着手前後で盤面状態の変化量が最も小さい手」を選ぶ公式AIです。本単位では、Core に依存しない部分を `kadoka::static_machine` に実装します。変化量の算出、argmin 選択、対局全体の累積変化量、局面の強制変化量、Pure/Reference の識別名を含みます。盤面からの特徴量の取り出しは含みません。呼び出し側が着手後の特徴量を作って渡します。

## 構成

```
select_static_move(before, candidates, weights)
  -> board_delta(before, candidate.after)   成分ごとの絶対差
  -> static_footprint(delta, weights)       重み付き合計（StaticFootprint）
  -> argmin（同点処理つき）                 StaticSelection

forced_change(before, candidates, weights)  = 候補の最小 StaticFootprint（nullopt は候補が空）
select_strength_guarded_static_move(before, evaluated, epsilon, weights)
  -> 評価値が 最良値 - epsilon 以上の候補に絞ってから argmin（strength-guard variant）
count_low_delta_moves(before, candidates, threshold, weights)
  -> StaticFootprint が閾値以下の合法手数（StillnessBasin の特徴量の1つ）
tag_transition(footprint, low_threshold, high_threshold)
  -> low / middle / high の遷移タグ（low-transition dataset tags の判定部）
expected_total_delta(OpponentInducedDelta, gamma)
  -> SelfDelta + gamma * OpponentReplyDelta（相手応手の変化量は呼び出し側が集計して渡す）
CumulativeFootprint::add(footprint)         対局全体の Σ StaticFootprint と手数
```

- 実装: `tools/static_machine/include/kadoka/static_machine/static_machine.hpp` と `tools/static_machine/src/static_machine.cpp`
- 検証: `tests/static_machine_test.cpp`（CMakeのターゲット `kadoka_static_machine_test`、12件）
- 依存: 標準ライブラリのみ。Core には依存しない。

## BoardDelta の契約（現状と #359 との関係）

現状の BoardDelta は4成分（`piece_placement`・`material`・`control_map`・`mobility`）の最小契約です。ダイナミックマシン v1（#359）の BoardDelta は10成分で、Core の局面から特徴量を作る `extract_features` を持ちます。両者の接続は未実装です。

- 未実装（依存: `kadoka_shogi_dynamic_machine` の `BoardDeltaEvaluator` と `extract_features`、Core の `Position`）: 本単位の4成分を #359 の10成分と同じ extractor・正規化・version に置き換え、selector だけを argmin に反転させる。
- 同じ物差しで最大変化（#359）と最小変化（#360）を比べるため、置き換え後は両者が同じ `BoardDeltaEvaluator` を使う。

各成分は `|after - before|` とします。方向を問わず大きく変わることを嫌うためです。

## 既定値（固定の初期値）

- 重み: 全成分 `1.0`。理由: 同じ尺度に正規化された特徴量を前提にし、どの成分も優先しない初期値とするため。実測後に見直す（実測の Issue: #360）。
- 同点処理: 1. StaticFootprint の昇順、2. 駒配置の変化量の昇順、3. `move_key`（USI表記など）の昇順、4. 候補列の位置の昇順。理由: Issue の tie break（最小の正規化 BoardDelta、最小の PiecePlacementDelta、正準の手順序）に従い、位置まで決めて決定的にするため。
- 正規化: 呼び出し側の責務。特徴量は 0 以上の有限値を必須とする。理由: 尺度の決定は #359 の契約で行うため、本単位では検査のみ行う。
- 候補が空: `nullopt` を返す。理由: 手を作らず、呼び出し側が停止理由を決められるようにするため。
- 不正入力（NaN・無限大・負の値・負の重み）: `invalid_argument` を送出する。理由: 不正な値で選択を黙って進めないため。

## 累積変化量と強制変化量

- CumulativeFootprint（Issue #360 の CumulativeFootprint = Σ StaticFootprint(move)）: 1手ごとの StaticFootprint を `add` で足し込み、`total` と `plies` を返す。不正な値は拒否し、状態を変えない。
- ForcedChange（Issue #360 の `min_a BoardDelta(s,a)`）: 候補の最小 StaticFootprint を返す。候補が空なら `nullopt`。値が高い局面は、どの手を選んでも大きな変化しか選べない局面である。

## Pure/Reference の識別名

識別名だけを予約します。対応する Engine は未実装です。

| 識別名 | 対応 | 状態 |
| --- | --- | --- |
| `pure_static_position_v1`（`kPureName`） | 公式Pure（argmin BoardDelta、強さガードなし） | 選択の部分は実装済み。Engine 接続は未実装（依存: Core の Engine・合法手） |
| `pure_min_board_state_delta_v1` | 盤面状態の変化量を最小化する | 識別名のみ（依存: #359 の BoardDelta 接続） |
| `pure_min_control_map_delta_v1` | 利きの変化量を最小化する | 識別名のみ（依存: #359 の control 成分） |
| `pure_stillness_basin_v1` | Stillness Basin への入りやすさ | 識別名のみ（依存: Core の局面グラフ） |
| `pure_latent_static_v1` | 学習済み埋め込みの変化量を最小化する | 識別名のみ（依存: 学習モデル） |
| `pure_static_horizon_v1` | k手先までの累積変化量を最小化する | 識別名のみ（依存: Core の探索） |

公式Pureの識別名は、Dynamic 側の `pure_dynamic_position_v1` と対になるよう `pure_static_position_v1` とした。

## 検証

- 変化量が増減どちら向きでも同じ大きさになること。
- 変化量が最小の手が argmin で選ばれること。
- 同点処理（駒配置、`move_key`、位置の順）。
- 候補が空のとき選択が作られないこと。
- 重みを変えると選択が変わること。
- 不正入力が拒否されること。
- 累積変化量が手ごとの合計と手数になり、不正な値で状態が変わらないこと。
- 強制変化量が候補の最小 StaticFootprint と一致し、候補が空なら `nullopt` になること。
- 相手応手を含む合計変化量が `self + gamma * reply` になり、gamma 0 で自分の変化量だけになること。不正な gamma・変化量が拒否されること。
- 遷移タグの境界（low 閾値・high 閾値の値そのもの）と、閾値の順序・不正値が拒否されること。
- Pure/Reference の識別名が6件あり、公式Pureを含み、重複しないこと。

## 後続単位（未実装）

Issue #360 の完了条件のうち、次は本単位の対象外で、依存先を併記します。

- [ ] #359 BoardDelta contract の共有（未実装。依存: `kadoka_shogi_dynamic_machine` の `BoardDeltaEvaluator` と `extract_features`、Core の `Position`）
- [x] CumulativeFootprint（本単位で実装）
- [x] ForcedChange（本単位で実装）
- [ ] StillnessBasin（部分実装: 低変化量の合法手数 `count_low_delta_moves` のみ。閾値は呼び出し側が指定し、既定値は実測後に定義する（実測の Issue: #360）。局面グラフ・循環の特徴は未実装。依存: Core の局面グラフ）
- [ ] opponent-induced delta（合計式の純粋関数 `expected_total_delta` のみ実装。相手応手の変化量の集計方法は仕様不足で未定義。gamma は既定値を持たず実測後に定義（実測の Issue: #360）。依存: Core の相手手生成）
- [ ] reversibility telemetry（未実装。依存: Core の局面の取り消し）
- [ ] Anti-Static benchmark（未実装。依存: 対局評価の基盤と対戦相手の Engine）
- [ ] Dynamic vs Static paired benchmark（未実装。依存: #359 の対局評価と Core の対局実行）
- [x] strength-guard variant（選択の純粋関数 `select_strength_guarded_static_move` を本単位で実装。epsilon は既定値を持たず、実測後に定義する（実測の Issue: #360）。評価値の出所は Core の評価で、依存: Core の評価値と対局評価）
- [ ] latent-static research（未実装。依存: 学習モデル）
- [ ] incremental Delta Engine 共有（未実装。依存: #359 の Delta Engine）
- [ ] low-transition dataset tags（区分の判定 `tag_transition` のみ実装。閾値は既定値を持たず実測後に定義（実測の Issue: #360）。依存: #359 の `dataset_tags` と閾値の実測）
- [ ] Pure/Reference の Engine 接続（識別名は本単位で予約。依存: Core の Engine）
- [ ] #323 visualization（未実装。依存: #323 の表示基盤）
- [ ] AI creation component（未実装。依存: #359 の BoardDeltaEvaluator の直列化）
- [ ] Core の盤面から特徴量を作る adapter（未実装。依存: Core の `Position` と `extract_features`）
