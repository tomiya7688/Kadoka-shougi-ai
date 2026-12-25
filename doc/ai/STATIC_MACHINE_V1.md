# スタティックマシン v1（最初の単位）

- 目的: 着手前後の盤面変化量を最小化する手を選ぶ最初の単位を定義する。
- 状態: 実装中（最初の単位と累積・強制変化まで。残りは後続単位）
- 最終確認日: 2026-12-25
- 関連: [Issue #360 スタティックマシン](../ai_catalog/ISSUES_428-357.md)、[Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)
- 範囲: 合法手の候補から、着手前後の盤面特徴の変化量（StaticFootprint）が最小の手を argmin で選ぶ部分。加えて、着手列の累積（CumulativeFootprint）と強制変化（ForcedChange）。
- 追加: CumulativeFootprint（着手列の合計）と ForcedChange（候補の最小 StaticFootprint）。
- 対象外: 1手先以外の評価（Horizon・Opponent-induced delta）、StillnessBasin、Pure/Reference、#323の表示、強さ制約つき variant。

## 要約

スタティックマシンは「着手前後で盤面状態の変化量が最も小さい手」を選ぶ公式AIです。最初の単位では、変化量の算出と argmin 選択だけを `kadoka::static_machine` に実装します。盤面からの特徴量の取り出しは含みません。呼び出し側が着手後の特徴量を作って渡します。

## 構成

```
select_static_move(before, candidates, weights)
  -> board_delta(before, candidate.after)   成分ごとの絶対差
  -> static_footprint(delta, weights)       重み付き合計
  -> argmin（同点処理つき）
```

- 実装: `tools/static_machine/include/kadoka/static_machine/static_machine.hpp` と `tools/static_machine/src/static_machine.cpp`
- 検証: `tests/static_machine_test.cpp`（CMakeのターゲット `kadoka_static_machine_test`）
- 依存: 標準ライブラリのみ。Core には依存しない。

## 暫定の BoardDelta 契約（#359 の確定後に置き換える）

暫定: #359（ダイナミックマシン）の BoardDelta はまだ無い。本単位では次の4成分だけを持つ最小の型を #360 側で定義する。#359 の確定後に置き換える。

| 成分 | 意味 |
| --- | --- |
| `piece_placement` | 駒配置の変化 |
| `material` | 駒割・持駒の変化 |
| `control_map` | 利きの変化 |
| `mobility` | 機動力の変化 |

各成分は `|after - before|` とする。方向を問わず大きく変わることを嫌うためである。

## 累積と強制変化

- `cumulative_footprint(footprints)`: 指した順の StaticFootprint を先頭から合計する。空列は `0.0`。負・非有限の値は `invalid_argument`。理由: 対局全体の静かさを1つの数で比べるため。
- `forced_change(before, candidates, weights)`: 候補の最小 StaticFootprint を返す。候補が空なら `nullopt`。理由: 静かな手が無い局面（王手応手など）を測るため。argmin の選択結果と同じ値になる。

## 既定値（固定の初期値）

- 重み: 全成分 `1.0`。理由: 同じ尺度に正規化された特徴量を前提にし、どの成分も優先しない初期値とするため。実測後に見直す。
- 同点処理: 1. StaticFootprint の昇順、2. 駒配置の変化量の昇順、3. `move_key`（USI表記など）の昇順、4. 候補列の位置の昇順。理由: Issue の tie break（最小の正規化 BoardDelta、最小の PiecePlacementDelta、正準の手順序）に従い、位置まで決めて決定的にするため。
- 正規化: 呼び出し側の責務。特徴量は 0 以上の有限値を必須とする。理由: 尺度の決定は #359 の契約で行うため、本単位では検査のみ行う。
- 候補が空: `nullopt` を返す。理由: 手を作らず、呼び出し側が停止理由を決められるようにするため。
- 不正入力（NaN・無限大・負の値・負の重み）: `invalid_argument` を送出する。理由: 不正な値で選択を黙って進めないため。

## 検証

- 変化量が増減どちら向きでも同じ大きさになること。
- 変化量が最小の手が argmin で選ばれること。
- 同点処理（駒配置、`move_key`、位置の順）。
- 候補が空のとき選択が作られないこと。
- 重みを変えると選択が変わること。
- 不正入力が拒否されること。
- CumulativeFootprint が空列で 0、複数値の合計になること。不正値が拒否されること。
- ForcedChange が候補の最小 StaticFootprint と一致し、候補が空なら nullopt になること。

## 後続単位（未完了）

Issue #360 の完了条件のうち、次は本単位の対象外で、後続単位として残します。

- [ ] #359 BoardDelta contract の共有（仕様不足: #359 の実装が main に無いため。確定後に暫定型を置き換える）
- [x] CumulativeFootprint（本単位で実装）
- [x] ForcedChange（本単位で実装）
- [ ] StillnessBasin
- [ ] opponent-induced delta
- [ ] reversibility telemetry
- [ ] Anti-Static benchmark
- [ ] Dynamic vs Static paired benchmark
- [ ] strength-guard variant
- [ ] latent-static research
- [ ] incremental Delta Engine 共有
- [ ] low-transition dataset tags
- [ ] Pure/Reference
- [ ] #323 visualization
- [ ] AI creation component
- [ ] Core の盤面から特徴量を作る adapter（盤面 → BoardFeatures）
