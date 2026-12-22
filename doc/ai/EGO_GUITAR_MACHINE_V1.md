# エゴギターマシーン v1

- 目的: Issue #312 のエゴギターマシーン（少ない simulation で探索予算を有望な根の手へ集中させる公式AI）の仕様と、実装の範囲・未達を定めます。
- 状態: v1 実装（固定規則の Gumbel 根選抜と Sequential Halving。学習・自動調整は未実装）
- 最終確認日: 2026-12-22
- 関連: [シーソー v1](SEESAW_V1.md)、[賢者メリースライムの構成と部品の評価](../specifications/SAGE_COMPOSITION_V1.md)、[設計書の目次](../README.md)

## 要約

エゴギターマシーンは、根の合法手を Gumbel ノイズと事前 logit で候補に絞り、Sequential Halving で残り予算を有望な候補へ段階的に配るAIです。v1 は、根の各候補に対する seed 付き rollout の平均報酬で評価します。事前分布（NN prior）と学習はまだ接続していません。予算・候補数・rollout の打ち切りは固定の既定値で、リーグ結果から自動で動かしません。

## 目的と非目標

- 目的: 同じ simulation 予算で、全合法手を均等に読む方式より、有望な手へ予算を集中させること。
- 非目標（v1）: NN の policy/value、学習、リーグ結果による数値調整、MuZero 型の潜在動力学、Registry への公式登録。
- 採用の判断: 同一予算で均等配分（flat）より弱い構成は採用しない。強さの比較は後続の対局測定で行う（#312 の「強さ優先の採用基準」）。

## 学習・自動調整の扱い（主担当の判断が必要）

Issue #312 の意図には、Sequential Halving の数値を「時間帯・局面特性別に自動チューニング可能にする」こと、「search-aware training」、「AI Pool / League tuning」が含まれます。これは対局の結果から振る舞いや数値を変える仕組みで、学習の一種です。よって本 AI は学習を持つ個体として扱います。

ただし v1 のコミットには、この学習・調整の仕組みを含めません。理由は、NN・教師データ・対局の採用 gate がこのワークツリーに無く、未接続のまま自動更新を入れると設計の根拠を欠くためです。v1 の数値は固定の既定値で、リーグ結果からは動きません。学習・調整の実装は後続として残します（未完了の項目を参照）。

## 探索の流れ（v1）

1. 根の合法手（Core の列挙）に、seed から Gumbel ノイズ `g = -log(-log(u))` を作る。事前 logit は未指定なら 0。
1. `logit + g` の大きい順に `min(initial_candidates, 合法手数, 予算)` 個を候補にする。候補の外は simulation を受けず、最終判定の対象にもならない。
1. 候補が 1 個、または予算が 0 なら simulation せずに返す。
1. Sequential Halving: round 数は `ceil(log2(候補数))`。各 round で残予算を残り候補へ均等配分し（最低 1 回）、simulation は履歴つき rollout（一様ランダム着手、`rollout_cap` で打ち切り、打ち切りは固定の駒価値評価）の根視点報酬。
1. round の終わりに score の高い半分（切り上げ）を残す。
1. score = `gumbel + prior_logit + (c_visit + max_visits) * c_scale * Q`。未試行の手の Q は試行済みの平均で補う（completed Q の簡易版）。最終の手は残った候補の score の最大。同点は先頭。

終局と千日手は Core の判定（`adjudicate_terminal_position`、`adjudicate_repetition`）を使い、独自に作りません。

## 固定の既定値（EgoGuitarConfig）

| 項目                 | 既定値      | 意味                              | 根拠                        |
| ------------------ | -------- | ------------------------------- | ------------------------- |
| seed               | 1        | Gumbel ノイズと rollout の種          | 再現性（#312）                 |
| budget             | 64       | simulation 総数（node_limit が無いとき） | #312 の low-budget 領域の中央付近 |
| initial_candidates | 16       | 根の候補数の上限                        | Gumbel 論文の既定値             |
| rollout_cap        | 64       | rollout の打ち切り手数                 | #312 の初期値                 |
| score_scale_cp     | 1000     | 駒価値（cp）を [-1,1] へ写す除数           | 既存の flat MC と同じ           |
| c_visit / c_scale  | 50 / 1.0 | completed Q のスケール               | Gumbel 論文の既定値             |

数値は仮の推測値ではなく、上の出典に基づく固定の既定値です。ただし、同一時間での強さ比較はまだ行っていません（未完了の項目を参照）。

## 停止理由

`completed`（候補が 1 個になるまで完了）、`budget_exhausted`（予算が尽きた）、`single_candidate`（候補が 1 個）、`time_limit`、`cancel`、`terminal`、`no_legal_moves` のいずれか。時間切れや中断でも、その時点で残っている候補から合法手を返します（deadline 前に合法手を返す）。

## 検証

- 試験: `tests/egoguitar_gumbel_test.cpp`（ctest 名 `egoguitar_gumbel_test`）。一手詰めの選択、seed の再現性、予算内の simulation と 16 候補から 4 round への縮小、候補数の縮小、予算 0 と候補 1、開始前の中断と時間切れでも合法手、事前 logit の反映、終局と不正入力の拒否、Engine の履歴つき探索を確かめます。

## 完了条件の達成状況（Issue #312）

- [x] Gumbel root search（v1: 根の候補選抜と completed Q の簡易式）
- [x] Sequential Halving（固定の半減と予算配分）
- [x] deadline-aware fallback（時間切れ・中断で合法手を返す）
- [x] 汎用Gumbel Presetとの分離（Preset ではなく個体の名前付き Engine として分けた）
- [ ] 公式AI manifest / Registry 登録（未実装。後続）
- [ ] vanilla PUCT baseline 比較、10〜256 simulation の benchmark、wall-clock strength curve（未実装。後続）
- [ ] tactical safety / rescue（未実装。後続）
- [ ] adaptive batching、adaptive budget allocation（未実装。NN がないため後続）
- [ ] low-budget search-aware training、AI Pool / League tuning（未実装。上の「学習・自動調整の扱い」を参照）
- [ ] same-time-control League A/B、GTX1080 Standard benchmark（未実装。後続）
- [ ] checkpoint / versioning（未実装。学習の後続）
- [ ] 賢者メリースライム Expert I/F（未実装。後続）

## 未完了の項目

- NN の policy prior と value の接続（現状は事前 logit が一様、value は駒価値の rollout 打ち切り）。
- 学習・自動調整（上の判断を主担当が決めるまで未着手）。
- 同一時間の強さ比較と採用 gate。

## 承認

- 承認: 主担当 / 承認日: 2026-12-22
- 承認の対象: 上の「固定の既定値」「探索の流れ」「学習・自動調整の扱い」（v1 は学習を含まないこと）。
