# Median-Band Random v1

- 目的: 全合法手を強い探索で順位付けし、評価順位の中央帯 K 手から一様ランダムに1手を選ぶ公式 AI の仕様と実装状況を定めます。
- 状態: v1 実装（Issue #354）。完了条件は一部が達成、一部が部分、残りが未実装です（後述の状態表）。
- 最終確認日: 2026-12-23

## 要約

Median-Band Random は、最善手を探す AI ではなく「真ん中くらいの手」を指す AI です。合法手をすべて同じ深さ・同じノード上限の αβ 探索で評価し、評価値の降順に並べます。順位の中央（評価の高い手から数えて (N+1)/2 付近）の K 手（既定 5 手）を帯として取り、その中から seed で一様に 1 手を選びます。

ランダム性は最後の一様抽選だけにあります。合法手の列挙、評価、並べ替え、帯の抽出はすべて決定的です。同じ局面・同じ設定・同じ seed なら同じ手が返ります。

v1 では、評価順位の中央帯（公式）、評価値の中央帯（研究 preset）、詰みと強制負けを避ける SAFE_MEDIAN（比較用）、帯の幅・後悔・分布・安定性の指標、深さの掃引、JSON 記録、Registry 登録、対局ハーネスを実装しました。

## 対象読者と使い方

AI の方式を比べる開発者と、対局の記録を再現したい開発者向けです。

- `MedianBandSelector::select`: 局面 1 つから、記録（`MedianBandOutcome`）を得ます。
- `MedianBandEngine`: 対局に使う Engine です。`name()` は Registry の ID を返します。
- `run_depth_sweep`: 同じ局面を深さの列で選び直し、深さ別の記録を得ます（探索予算の掃引）。
- `band_stability`: 深さの異なる 2 回の選択から、中央帯の一致度を得ます。
- `trace_to_json`: 記録を #323 の可視化が読む JSON 文字列にします。
- `make_median_band_participant` / `register_median_band_participant` / `run_median_band_league`: Registry 登録と対局ハーネスです。

## 手順

1. 合法手を `generate_legal_moves` で列挙します（Core のみ）。0 手なら `no_legal_move` を返します。
2. 各合法手について、着手後の局面を次の順で判定します。
   - Core の `adjudicate_terminal_position` で終局なら、勝ち・負けを ±詰み、引き分けを 0 とします。
   - 履歴に足して Core の `adjudicate_repetition` で千日手なら、連続王手の負けを ±詰み、引き分けを 0 とします（履歴が 13 局面未満なら判定しません）。
   - それ以外は、同じ深さ（`depth`）と 1 手あたりのノード上限（`node_limit_per_move`）で αβ 探索し、評価値の符号を反転します。深さに届かなければ未完了です。
3. 完了した候補を評価値の降順に並べます（同点は合法手の生成順）。
4. 中央帯を取ります（下の「帯の取り方」）。
5. 帯から `seed` で一様に 1 手を選びます（拒否サンプリングで剰余の偏りを無くします）。

### 帯の取り方

- 順位の中央（既定 `BandCenter::Rank`）: N 手の順位の中央は、下側の中央（添字 `(N-1)/2`）とします。K' = min(K, N) とし、その位置を中心に K' 手の窓を取ります。窓が範囲外に出る時は端にずらします。
  - N=7, K=5 は順位 2〜6 位、N=4, K=2 は順位 2 と 3 位です。
- 評価値の中央（`BandCenter::Score`、研究用）: 完了した候補の評価値の中央値（偶数個は中央 2 つの平均）から |評価値 − 中央値| が小さい順に K 手を取ります。同距離は順位の上を優先します。

## 同点・未完了・予算の扱い

- 同点: 順位は評価値の降順に、同点は合法手の生成順で決めます。乱数で同点を決めることはしません（乱数は最後の抽選だけに使うため）。
- 未完了: 深さに届かなかった候補（ノード上限・時間上限・中断要求・総ノード上限）は順位付けに入れません。
- 全候補が未完了: 評価値を使わず、生成順の中央帯から seed で選びます（`incomplete_fallback`）。合法手は必ず返します。
- 一部が未完了: 完了した候補だけで帯を取り、`median_band_partial` を記録します。
- 候補ごとの予算: 1 手あたりのノード上限と、残りの総ノード数の小さい方を使います。候補の探索には、残りの時間も渡します。

## SAFE_MEDIAN（比較用の preset）

`safe_median = true` の時は、公式の既定と分けた比較用の選択です。

- 完了した候補に勝ちの手（詰み相当）があれば、その手すべてから一様に選びます（`safe_forced_win`）。mate in 1 を外しません。
- 勝ちの手が無ければ、強制負けの手を除いた候補の中央帯から選びます（`safe_median`）。
- 全候補が強制負けなら、中央帯から選びます（`safe_all_forced_loss`）。

公式の既定（`safe_median = false`）では、詰みや強制負けも中央帯の対象です。これは仕様どおりの振る舞いです。

## 指標

| 指標 | 定義 |
| --- | --- |
| MedianRegret | 完了した候補の最善の評価値 − 選んだ手の評価値 |
| WorstGap | 選んだ手の評価値 − 完了した候補の最悪の評価値 |
| BandSpread | 中央帯の最大の評価値 − 最小の評価値 |
| 分布 | 完了した候補の評価値の最善・四分位（線形補間）・中央値・最悪・平均・母分散・歪度 |
| BandMembershipStability | 浅い深さの中央帯のうち、深い深さの中央帯にも残った割合（|A∩B| / |A|） |
| MedianConfidence | 2 つの中央帯の和集合のうち、共通する割合（|A∩B| / |A∪B|） |

BandMembershipStability と MedianConfidence は、どちらかの選択が未完了の候補を含むと算出しません（未確定の帯は比べません）。閾値は実測後に定めます。

## 退けた案

| 論点 | 採用 | 退けた案と理由 |
| --- | --- | --- |
| 偶数個の中心 | 下側の中央 | 上側の中央は非対称さが逆になるだけで利点が無い。両側の窓を交互に選ぶ案は、抽選の段数が増え、seed による再現の説明が難しくなる |
| 同点の決め方 | 生成順 | 乱数で同点を決める案は、乱数の使う場所を最後の抽選だけにするという仕様に反する |
| 未完了の補完 | 完了した候補だけで帯を取る | 静的評価で補う案は、探索の評価値と静的評価の尺度が違うため順位が混ざる。先頭の手を返す案は中央値の意味を失う |
| 詰み点 | 手数で正規化しない（±kMateScore） | 詰み手数で減点する案は、深さが違う候補間の比較を複雑にする。v1 は詰みの有無だけを使う |
| 千日手・終局 | Core の判定のみ | 探索器独自の千日手判定は、合法手・終局の判定を Core に一本化する仕様に反する |
| 評価器 | `KingSafetyEvaluator`（既存の評価関数） | 強い NNUE 評価器（#305）は未実装のため、既存の評価関数を使う。強い評価器の導入後に差し替える（依存: #305） |
| SAFE_MEDIAN の詰み扱い | 勝ちの手すべてから一様 | 勝ちの手から最善 1 手を取る案は、公式の中央帯の意味を消すため比較用の定義と合わない |

## 状態

| 完了条件 | 状態 | 補足 |
| --- | --- | --- |
| strong root evaluator/search | 部分 | αβ 探索と既存の評価関数で実装。強い NNUE 評価器（#305）は未実装 |
| full legal move ranking | 達成 | Core の合法手を全件評価して順位付け |
| rank median | 達成 | `BandCenter::Rank` が既定 |
| score median research preset | 達成 | `BandCenter::Score`。Registry ID は pure_median_score_random_v1 |
| K=5 median band | 達成 | 既定 `band_width = 5`。K が候補数を超えれば全手 |
| uniform final sampling | 達成 | 拒否サンプリングによる一様抽選 |
| deterministic seed/replay | 達成 | 同じ入力と seed で同じ手。Engine は手数から seed を決める |
| root evaluation fairness | 部分 | 同じ深さ・同じ 1 手ノード上限。詰み正規化、再探索、最小ノード保証は未実装 |
| MedianRegret | 達成 | 分布と指標として記録 |
| BandSpread | 達成 | 中央帯の評価値の幅 |
| MedianConfidence | 部分 | 定義と算出は実装。閾値は実測後に定める |
| BandMembershipStability | 部分 | 算出は実装。深さを変えた実測は未実施 |
| SAFE_MEDIAN preset | 達成 | `safe_median = true`。Registry ID は pure_median_band_safe_v1 |
| search-budget sweep | 部分 | `run_depth_sweep` を実装。実測による棋力の比較は未実施 |
| Random Family comparison | 未達 | Uniform・RandomAvoid・Softmax・Top-K・猫の手との対局比較は未実施（依存: 対局評価の実測と各方式の Registry 登録） |
| Pure/Reference | 部分 | pure_median_band_k5_v1（公式）、pure_median_score_random_v1、pure_median_band_safe_v1 を登録。pure_median_rank_random_v1 と pure_strong_judge_median_band_v1 は、公式と同一の仕様になるため登録していない |
| #323 visualization | 未達 | 未実装（依存: #323 の GUI）。`trace_to_json` が JSON の契約を提供する |
| 終局・空候補・先後反転 | 達成 | 合法手 0 の詰み局面は `no_legal_move`。白番の局面も白の視点で合法手を返す（`test_terminal_and_side`） |
| minimum_root_nodes_per_move | 未実装 | 候補ごとの最小ノード保証。実測の予算を見て決める（依存: 対局評価による予算の実測） |

## 関連

- 設計の入口: [doc/README.md](../README.md)
- ノットマイナス（候補順の seed と評価の打ち切り）: [NOT_MINUS_V1.md](tree/NOT_MINUS_V1.md)
- αβ 探索: [ALPHA_BETA_SEARCH_V1.md](tree/ALPHA_BETA_SEARCH_V1.md)
- 参加者 Registry: [PARTICIPANT_REGISTRY_V1.md](PARTICIPANT_REGISTRY_V1.md)
- 関連 Issue: #354（本体）、#305（強い NNUE 評価器）、#323（GUI）、#16
