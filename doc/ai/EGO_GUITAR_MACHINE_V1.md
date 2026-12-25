# エゴギターマシーン v1

- 目的: Issue #312 のエゴギターマシーン（少ない simulation で探索予算を有望な根の手へ集中させる公式AI）の仕様と、実装の範囲・未達を定めます。
- 状態: v2 実装（固定規則の Gumbel 根選抜と Sequential Halving に加え、リーグ世代による数値の自動調整、版番号付きチェックポイント、探索の訪問回数を教師にした学習の土台を含む。NN 接続と実対局の配線は後続）
- 最終確認日: 2026-12-22
- 関連: [シーソー v1](SEESAW_V1.md)、[賢者メリースライムの構成と部品の評価](../specifications/SAGE_COMPOSITION_V1.md)、[設計書の目次](../README.md)

## 要約

エゴギターマシーンは、根の合法手を Gumbel ノイズと事前 logit で候補に絞り、Sequential Halving で残り予算を有望な候補へ段階的に配るAIです。根の各候補は seed 付き rollout の平均報酬で評価します。

v2 では、Sequential Halving の数値（初期候補数・completed Q の c_visit と c_scale・rollout の打ち切り手数）を、リーグの 1 世代ごとに 1 回だけ更新できるようにします。更新は、候補の数値が現在の数値に対して得点率の信頼区間の下限で 0.5 を超えたときだけ採用します。数値と世代番号は版番号付きのテキストで保存し、読めない版は読み込みません。探索の訪問回数分布を教師にした交差エントロピーの学習（決定的、seed 固定）も含みます。NN の prior への接続と実対局の配線は後続です。

## 目的と非目標

- 目的: 同じ simulation 予算で、全合法手を均等に読む方式より、有望な手へ予算を集中させること。リーグ結果から、その数値を世代ごとに改善すること。
- 非目標（v2）: NN の policy/value の本格接続、MuZero 型の潜在動力学、Registry への公式登録、実対局（ai_league）への配線（後続）、同一時間の強さ比較（後続）。
- 採用の判断: 同一予算で均等配分（flat）より弱い構成は採用しない。強さの比較は後続の対局測定で行う（#312 の「強さ優先の採用基準」）。リーグ世代の gate は、この判断の一部で、点推定だけの勝率で採用しない。

## 学習・自動調整の扱い（決定: 2026-12-22 主担当）

「学習」は機械学習だけを指しません。対局の結果や探索の記録によって、振る舞いや数値を変えるものはすべて学習として扱います。Issue #312 は、Sequential Halving の数値の自動調整（時間帯・局面特性別）、search-aware training、League tuning を求めるため、本 AI は学習を持つ個体として実装します。

### リーグ世代による数値の自動調整

- 更新の単位: リーグの 1 世代ごとに 1 回。1 世代は候補の数値と現在の数値の対局 N 局（既定 N = 200。仮の値、#312）。
- 候補の作り方: 乱数を使わず、世代番号の 8 通りの固定規則で決める。4 つの数値（initial_candidates は ±2、c_visit は ±10、c_scale は ×1.25 か ÷1.25、rollout_cap は ±16）それぞれに、増やす向きと減らす向きがある。世代番号 mod 8 で 1 つを選ぶ。範囲は下限と上限で切る。
- 採用の gate: 有効局数が N 局に達し、候補の得点率の信頼区間の下限が 0.5 を超えたときだけ採用する。得点率は、勝ち 1、千日手・手数上限 0.5、負け 0 で、有効局の平均とする。下限は 平均 − 1.96 × 標準誤差（標準誤差は有効局の得点の標本分散から求める）。採用しなければ現在の数値を保つ。
- 世代番号: 採用の有無に関わらず、1 世代を終えるたびに 1 増やす。
- 対局の数え方: 千日手・手数上限・投了は結果に数える（千日手と手数上限は引き分け）。違法手と例外は結果に数えず、件数を別に記録する。
- 保存: 数値と世代番号を、テキスト形式（版番号 1）のチェックポイントに保存する。版が違う、項目が欠ける、範囲外の値がある場合は読み込まず、例外にする。

### 退けた案

- 候補の数値を都度変える（乱数で毎回ずらす）: 同じ世代の候補が試行ごとに変わり、どの数値が効いたかを追えない。また、採用の母集団が揃わなくなるため退けました。固定規則で候補を決めます。
- 勝率の点推定だけで採用する: N 局の誤差を無視すると、偶然の勝ちで数値が動きます。信頼区間の下限で判定します。
- 既存の `champion_gate`（`tools/kadoka_best`）を再利用する: これは公式モデルの昇格用で、得点率の閾値（点推定）と安全指標で判定します。本件の信頼区間の基準とは判定の形が違うため、再利用せず、本 AI の中に小さな gate を置きます。

### search-aware training

- 教師: 根の探索（Gumbel + Sequential Halving）が各手に割り当てた訪問回数を、合計 1 に正規化した分布。
- 損失: 教師と、予測の softmax 分布との交差エントロピー。線形の softmax 事前分布（素性は呼び出し側が渡す）を勾配降下で学習する。
- 決定性: 初期値は seed から作り、サンプルは渡された順に処理する。同じ入力・seed なら同じ重みになる。
- 目的: 探索なしの精度だけで最適化せず、探索を通した教師に合わせる。N-sim の探索と実対局の強さの測定は後続。

## 探索の流れ（v1 から変更なし）

1. 根の合法手（Core の列挙）に、seed から Gumbel ノイズ `g = -log(-log(u))` を作る。事前 logit は未指定なら 0。
1. `logit + g` の大きい順に `min(initial_candidates, 合法手数, 予算)` 個を候補にする。候補の外は simulation を受けず、最終判定の対象にもならない。
1. 候補が 1 個、または予算が 0 なら simulation せずに返す。
1. Sequential Halving: round 数は `ceil(log2(候補数))`。各 round で残予算を残り候補へ均等配分し（最低 1 回）、simulation は履歴つき rollout（一様ランダム着手、`rollout_cap` で打ち切り、打ち切りは固定の駒価値評価）の根視点報酬。
1. round の終わりに score の高い半分（切り上げ）を残す。
1. score = `gumbel + prior_logit + (c_visit + max_visits) * c_scale * Q`。未試行の手の Q は試行済みの平均で補う（completed Q の簡易版）。最終の手は残った候補の score の最大。同点は先頭。

終局と千日手は Core の判定（`adjudicate_terminal_position`、`adjudicate_repetition`）を使い、独自に作りません。

## 固定の既定値（EgoGuitarConfig）と自動調整の対象

| 項目                 | 既定値      | 意味                              | 根拠                        |
| ------------------ | -------- | ------------------------------- | ------------------------- |
| seed               | 1        | Gumbel ノイズと rollout の種          | 再現性（#312）                 |
| budget             | 64       | simulation 総数（node_limit が無いとき） | #312 の low-budget 領域の中央付近 |
| initial_candidates | 16       | 根の候補数の上限（自動調整の対象）               | Gumbel 論文の既定値             |
| rollout_cap        | 64       | rollout の打ち切り手数（自動調整の対象）        | #312 の初期値                 |
| score_scale_cp     | 1000     | 駒価値（cp）を [-1,1] へ写す除数           | 既存の flat MC と同じ           |
| c_visit / c_scale  | 50 / 1.0 | completed Q のスケール（自動調整の対象）      | Gumbel 論文の既定値             |
| 世代の対局数 N           | 200      | 1 世代の候補対局数（仮の値、#312）            | #312 の仮の値。実測後に定義          |

数値は仮の推測値ではなく、上の出典に基づく固定の既定値です。自動調整で動かすのは、上の「自動調整の対象」の 4 項目だけです。seed・budget・score_scale_cp は動かしません。同一時間での強さ比較はまだ行っていません（未完了の項目を参照）。

## 停止理由

`completed`（候補が 1 個になるまで完了）、`budget_exhausted`（予算が尽きた）、`single_candidate`（候補が 1 個）、`time_limit`、`cancel`、`terminal`、`no_legal_moves` のいずれか。時間切れや中断でも、その時点で残っている候補から合法手を返します（deadline 前に合法手を返す）。

## 検証

- 試験: `tests/egoguitar_gumbel_test.cpp`（ctest 名 `egoguitar_gumbel_test`）。一手詰めの選択、seed の再現性、予算内の simulation と 16 候補から 4 round への縮小、候補数の縮小、予算 0 と候補 1、開始前の中断と時間切れでも合法手、事前 logit の反映、終局と不正入力の拒否、Engine の履歴つき探索を確かめます。
- 試験: `tests/egoguitar_tuning_test.cpp`（ctest 名 `egoguitar_tuning_test`）。候補の固定規則と範囲、gate の下限（点推定だけでは採用しない例を含む）、不足局数で採用しないこと、違法手と例外が結果に入らず件数に残ること、チェックポイントの往復、未知の版・欠落・範囲外の拒否、訪問分布の教師、交差エントロピーの減少と同じ seed での再現を確かめます。

## 完了条件の達成状況（Issue #312）

- [x] Gumbel root search（v1: 根の候補選抜と completed Q の簡易式）
- [x] Sequential Halving（固定の半減と予算配分）
- [x] deadline-aware fallback（時間切れ・中断で合法手を返す）
- [x] 汎用Gumbel Presetとの分離（Preset ではなく個体の名前付き Engine として分けた）
- [ ] 公式AI manifest / Registry 登録（未実装。後続）
- [ ] vanilla PUCT baseline 比較、10〜256 simulation の benchmark、wall-clock strength curve（未実装。後続）
- [ ] tactical safety / rescue（未実装。後続）
- [ ] adaptive batching、adaptive budget allocation（未実装。NN がないため後続）
- [~] low-budget search-aware training（v2: 訪問分布の交差エントロピーの学習の土台。素性の抽出と NN への接続は後続）
- [~] AI Pool / League tuning（v2: 1 世代の更新、信頼区間の gate、チェックポイント。実対局の配線（ai_league）は後続）
- [ ] same-time-control League A/B、GTX1080 Standard benchmark（未実装。後続）
- [x] checkpoint / versioning（v2: 数値と世代番号のテキスト形式、版番号 1）
- [ ] 賢者メリースライム Expert I/F（未実装。後続）

## 未完了の項目

- NN の policy prior と value の接続（現状は事前 logit が一様、value は駒価値の rollout 打ち切り）。素性の抽出（局面と手から線形モデルの入力を作る）も後続。
- 実対局（`tools/ai_league` の対局日程と評価）から、1 世代の結果を gate へ渡す配線。v2 では結果を渡す口（GamePlayer）までを実装する。
- 同一時間の強さ比較と、N = 200 の値の実測による見直し（#312）。

## 仕様不足（#312）

未完了の完了条件のうち、今の実装だけでは決められず、推測の値を置かないものを残します。各項目には、待っている依存先を書きます。

- 公式AI manifest / Registry 登録: 依存: Registry 登録の形式（既存の Registry の I/F の確定）。
- tactical safety / rescue: 依存: 安全策の選択規則と、policy 非依存の候補枠・uncertainty の閾値（仕様が未定。値は未決）。
- vanilla PUCT baseline 比較、10〜256 simulation の benchmark、wall-clock strength curve、same-time League A/B、GTX1080 Standard benchmark: 依存: 対局測定の配線（`tools/ai_league` への接続）と、NN の接続。
- adaptive batching、adaptive budget allocation: 依存: NN 推論（バッチ化）の接続。
- low-budget search-aware training の素性抽出と NN への接続: 依存: NN の policy/value の接続。
- 賢者メリースライム Expert I/F: 依存: #16 の Expert I/F の仕様。
- 同一時間の強さ比較と、N = 200 の実測による見直し: 依存: 実対局の配線（上の対局測定）。

## 承認

- 承認: 主担当 / 承認日: 2026-12-22
- 承認の対象: 上の「固定の既定値」「探索の流れ」「学習・自動調整の扱い（リーグ世代、gate、search-aware training、退けた案）」。v2 では学習・自動調整を含むこと。
