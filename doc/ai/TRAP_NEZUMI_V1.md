# トラップネズミ v1 設計と実装範囲

- 目的: 公式 AI「トラップネズミ」（Issue #307）の v1 の設計、実装した範囲、未達の範囲を記録します。
- 状態: v1 実装と v1.1 接続（盤面アダプタ・USI エンジン・実対局の一部。仮値は未決定）
- 最終確認日: 2026-12-18（Issue #307 の接続作業の追記）

## 要約

トラップネズミは、基準評価（minimax 値）の安全範囲の中で、相手の応手分布の推定に基づく期待利益が最大の手を選ぶ AI です。相手の観測が無ければ基準手を返し、観測が増えて信頼度が上がるほど搾取を強めます。実装は `tools/trap_nezumi`（C++ 純粋ロジック）、公式の構成は `official/trap_nezumi/manifest.json` にあります。閾値はすべて仮値で、Issue #307 の番号を付けています。強さの実測（対局による勝率と exploit gain）は未実施です。

## 中核原則

1. 強い手を先に読む。その中から「この相手に最も嫌な手」を選ぶ。弱い罠は張らない。
2. 基準評価（robust 値）は相手の最善応手を想定した守りの値で、搾取の利益は信頼度でだけ加える。
3. 未知の相手、または信頼度が低い時は基準手へ戻す（exploit 補正をほぼ 0 に戻す）。
4. 強制負けを誘発する手は搾取の候補にしない。許容損失を超えて悪化する手も除外する。
5. 利益の上限（gain_cap）を置く。無制限の搾取は非目標。

## 入力と出力

| 項目                  | 内容                                                                          |
| ------------------- | --------------------------------------------------------------------------- |
| 候補手 `MoveCandidate` | 手ID、基準評価 `base_value_cp`（minimax）、強制負けフラグ、応手一覧                              |
| 応手 `ReplyCandidate` | 応手ID、応手キー（取り・成り・王手などの種類）、その後の自分側評価                                          |
| 文脈                  | 局面の文脈（例: 静かな局面）。思考時間を有効にした時は `\|fast` `\|slow` `\|none` を加える                |
| 出力 `Decision`       | 選んだ手、基準手、搾取の有無、選択理由、効用、期待評価、最悪応手の評価、利益、信頼度、観測数、相手ID、モデル版、文脈キー、評価した候補数、除外した手 |

値はすべて自分側の評価（cp）で与えます。盤面・Engine への依存は持ちません（Core adapter は未実装。下の「未達」を参照）。

## 相手モデル（General Model と Opponent Adapter）

### 一般 prior

応手ごとの評価 v から、相手にとって有利な応手（自分側の評価が低い応手）ほど指されやすいと仮定します。

```
prior(r) = exp((min_v - v(r)) / T) / Σ exp((min_v - v) / T)     T = temperature_cp（仮値 100）
```

### 相手別の縮約推定（Opponent Adapter）

応手キー k ごとに、一般 prior の質量 q_k = Σ prior(r) を求め、相手別の観測件数 c_k と縮約します。

```
a_k = c_k + κ · q_k          κ = prior_strength（仮値 8）
m_k = a_k / Σ_j a_j          （候補の応手キーに限って正規化）
p(r) = m_{key(r)} · prior(r) / q_{key(r)}
```

観測が無い（n = 0）時は a_k = κ q_k となり、一般 prior と一致します。標本不足の時は prior へ戻る性質がここで得られます。

### 信頼度

```
confidence = n / (n + C0) · 校正係数
校正係数 = max(0, 1 - ECE / ECE上限)     （校正データが無ければ calibration_no_data）
```

C0 = confidence_scale（仮値 10）、ECE 上限 = calibration_ece_limit（仮値 0.2）、校正データが無い時の係数 = calibration_no_data（仮値 0.5）。校正は、予測確率と実際に指された応手の一致を 10 分割のビンで集計した ECE で測ります。

### ミスと弱点

観測した応手が最善応手より `mistake_gap_cp`（仮値 50）以上悪ければ、ミスとして数えます。文脈ごとに、ミス確率、ミスの平均幅、件数の多い応手（上位3件）を `OpponentWeakness` として返します。これは「攻撃的・守備的」のラベルではなく、局面条件付きの弱点です。

### 思考時間

思考時間は任意の特徴です。`use_timing` が false（既定）なら無視します。true なら、閾値 `timing_slow_ms`（仮値 3000ms）で fast と slow に分け、時間が無い観測は none に分けます。`use_timing` の有無は `config_hash` に含めます。

## 選択アルゴリズム（`TrapNezumi::decide`）

1. 候補が空なら例外。数値の有限性と、手の ID の重複を検査します。
2. 強制負けの手を除外します。残りが無ければ `all_forced_loss` として基準評価最大の手を返します。
3. robust = min(基準評価, 最悪応手の評価) を求めます。robust の最大から `max_loss_cp`（仮値 50）以上悪い手を除外します。
4. 基準手は、残った手の中で robust が最大の手です（同点は手 ID の昇順）。
5. 停止要求があれば、基準手を `cancelled` で返します。
6. 文脈キーと信頼度を求めます。観測が無ければ `unknown_opponent`、信頼度が `min_confidence`（仮値 0.3）未満なら `low_confidence` として基準手を返します。
7. 安全な各手について、期待評価 E = Σ p(r) v(r) を求め、`gain_cap_cp`（仮値 100）で抑えます。効用は次の式です。

```
utility = (1 - c) · robust + c · min(E, robust + gain_cap)      c = 信頼度
```

8. 効用が最大の手を選びます（同点は手 ID の昇順）。基準手と異なれば `exploit_selected` です。

`E ≥ robust` なので、信頼度が 0 なら効用は robust に一致し、信頼度を上げるほど罠手の期待利益が効きます。「失敗時の下振れ」は、robust の守りと信頼度による混合で抑えます。

## 方針の適応（`adapt_risk`）

| 条件                | 調整                        |
| ----------------- | ------------------------- |
| 形勢が +300cp 以上（優勢） | 許容損失と利益上限を半分にする（堅さ優先）     |
| 形勢が -300cp 以下（劣勢） | 許容損失と利益上限を 1.5 倍にする       |
| 持ち時間の残りが 0.1 未満   | 利益上限を 0 にして搾取を止める（計算量の抑制） |

閾値 300cp、0.1、倍率は仮値です。設定は変えず、調整後の値を返します。

## 永続化（checkpoint / versioning）

`OpponentProfile::serialize` は、版番号付きのタブ区切りテキスト（`trap_nezumi_profile v1`）を返します。`parse` は未知の版と壊れた形式を拒否します。モデル版（`model_version`、例: `trap-nezumi-om-v1`）と相手 ID は別に記録します。`config_hash` は FNV-1a 64bit の 16 進で、manifest に記録します。

## 上位 AI との接続（Expert I/F）

`ExpertTelemetry` は、選んだ手、搾取候補、信頼度、利益、追加遅延、局面の弱点、推定応手を返します。`accept_expert_budget` は、上位 Meta-AI（賢者メリースライム）の予算（`ExpertBudget`）に対して、信頼度・利益・追加遅延の3条件で採用を判定します。メリースライム側の呼び出しは未接続です（#16 / #443 の正本が未確定のため）。

## 評価（`summarize`）

対局記録（`MatchRecord`）から次を集計します。

- 系統ごとの ON/OFF の平均得点、差（exploit gain）、差の 95% 区間（正規近似）
- 比較できる系統の中の最悪の差（回帰の監視）
- 全体の差
- 搾取手を指した局のうち搾取が外れた割合（trap failure rate）
- held-out の相手 ID が学習側の ID と重ならないか（`heldout_split_ok`）

集計の関数だけを実装しています。実際の対局を回した結果はまだありません。

## 完了条件の状態

| 完了条件（Issue #307）                        | 状態          | 根拠                                                 |
| --------------------------------------- | ----------- | -------------------------------------------------- |
| 公式 AI manifest                          | 達成（形式）      | `official/trap_nezumi/manifest.json`。実測値は未記録       |
| Opponent Modeling なしでも強い Base Engine    | 未達          | Base Engine 本体の接続と強さの測定は未実施                        |
| unknown opponent fallback               | 達成          | `unknown_opponent` の理由、テスト済み                       |
| General Opponent Model                  | 達成（仮実装）     | 温度つき softmax の一般 prior。学習はしていない                    |
| fast opponent adaptation                | 達成（仮実装）     | 縮約推定。観測1件ごとに即時反映                                   |
| response distribution prediction        | 達成          | `predict`。合計 1 をテスト                                |
| Safe Exploitation                       | 達成          | 強制負け除外、許容損失、利益上限、信頼度の混合                            |
| confidence calibration                  | 達成（仮実装）     | ECE による校正係数。閾値は仮値                                  |
| matchup matrix 評価                       | 達成（集計のみ）    | `summarize`。実対局の結果は無い                              |
| held-out opponent test                  | 達成（分離の検査のみ） | `heldout_split_ok`。実 held-out 相手は未用意               |
| baseline 比の exploit gain 測定             | 未達          | 集計関数はある。ON/OFF の実対局は未実施                            |
| trap failure / worst-case regression 監視 | 達成（集計のみ）    | `trap_failure_rate`、`worst_regression`             |
| checkpoint / versioning                 | 達成（形式）      | `trap_nezumi_profile v1`、`config_hash`             |
| AI Pool / League 登録                     | 未達          | リーグ登録の仕組みへの接続は未実施                                  |
| 賢者メリースライム Expert I/F                    | 達成（I/F のみ）  | `ExpertTelemetry`、`accept_expert_budget`。呼び出し側は未接続 |
| 汎用 Opponent Modeling preset との分離        | 達成（設計上）     | 汎用 preset とは別の型・名前空間（`kadoka::trap`）               |

## 未達と残件

- Base Engine（既存の強い探索器）との接続、盤面からの候補・応手の生成（Core adapter）が未実装です。
- 対局による勝率・exploit gain の測定、held-out 相手の用意、AI Pool 規模の学習は未実施です。
- 閾値（`max_loss_cp` など）はすべて仮値で、Issue #307 の番号を付けています。実測後に決めます。
- 相手の観測を棋譜から取り出す処理（observation schema の抽出）は未実装です。
- 次手予測の学習（Learning）は未実施で、一般 prior は手作りの温度つき softmax です。


## 追補 v1.1: 接続と実対局（#307）

### 実装した接続

| 項目 | 実装 |
| --- | --- |
| 盤面からの候補・応手（Core adapter） | `tools/trap_nezumi/src/board_adapter.cpp`。合法手ごとに αβ 探索（既定深さ 2、#307 仮値）で基準評価、相手の合法手ごとに応手の評価を作る |
| 応手キー | 取り（capture）・成り（promote）・打ち（drop）・王手（check）の組み合わせ。静かな手は quiet |
| 棋譜からの observation 抽出 | `extract_observations`。トラップ側の手の後の相手の実応手から、予測確率・ミス幅・観測を作り、プロファイルへ時系列に反映する |
| Base Engine の USI 接続 | `tools/trap_nezumi/usi/main.cpp`（`kadoka_trap_nezumi_usi`）。Exploit=False で搾取を止める（A/B の OFF）。ProfilePath を指定すると相手プロファイルを保存する |
| AI Pool / League 登録 | `tools/trap_nezumi/src/league_registration.cpp`。`ParticipantRegistry` へ登録でき、ID は検証を通る。対局予定への接続は未実施 |
| 賢者メリースライム Expert I/F | `accept_expert_budget` は既存。呼び出し側（#16）が未実装のため、呼び出しは未接続（#307） |

### 判断の記録（矛盾・未確定の選択）

- 既存の D-50 は残し、新しい指示は D-51、D-52 として追記した。退けた案は D-50 の書き換え（既存番号の変更禁止のため）。
- 強制負けの判定は、基準探索の評価が詰みの範囲（kMateScore の半分以上）かどうかで行う。退けた案は即詰みの 1 手だけの判定（精度が低い）。
- 基準評価の深さは 2（#307 仮値）。深さ 3 は 1 手約 1.4 秒（深さ 2 は約 0.2 秒）で、対局数を確保できないため今回は退けた。精度を上げる候補として欠落リストに残す。
- 応手キーは駒種別ではなく動き方の種類にした。退けた案は駒種別（観測が疎になり縮約の効果が弱くなる）。
- 登録の種別は classical（古典的な αβ 探索に統計の補正を重ねた個体）、層は raw（学習済みモデルを使わない）。

### 実対局の結果（深さ 2、各 20 局）

対局は `tools/usi_match/usi_match.py`、集計は `tools/trap_nezumi/summarize_matrix.py`。開始局面は 8 手、最大 200 手、per_move 200ms。

| 対局 | 局数 | 得点 | 95% 区間 | 搾取を使った局 |
| --- | --- | --- | --- | --- |
| trap（Exploit=False）対 kadoka 深さ 2 | 20 | 0.250（0 勝 10 敗 10 分） | [0.112, 0.469] | 0 |
| trap（Exploit=True、対局内学習）対 kadoka 深さ 2 | 20 | 0.250（0 勝 10 敗 10 分） | 同上 | 0 |

- exploit gain（ON − OFF）は +0.000、95% 区間は [−0.159, +0.159]。搾取は一度も選ばれなかったため、gain は 0 と読む。
- 搾取が選ばれない理由: 信頼度は n/(n+C0)×校正係数で、校正データが無い時の係数は 0.5 のため、信頼度 0.3 に届くには約 15 件の観測が同じ文脈に必要になる。1 局あたりの観測数がこれに届かない（仮値 C0=10、min_confidence=0.3）。
- Base Engine は、同じ深さ 2 の kadoka に 0 勝 10 敗で負け越した。基準評価は駒得のみ（MaterialEvaluator）のため、強いとは言えない。強化（評価関数の接続）は未実施。
- 深さ 1 と深さ 3 の対局、held-out 相手（学習に使わない相手）での測定、棋譜ファイルを使う学習、クロスゲーム学習（ProfilePath 付きで 1 件ずつ）は未実施。
- trap failure rate は、搾取の判定が 0 だったため定義できる値が無い（`summarize_matrix.py` は判定の内訳を標準エラーから数える）。

## 関連

- [欠落リスト](../development/gap_lists/torappu-nezumi.md)
- Issue #307 のほか、#205（親）、#16、#302、#217、#428、#498、#500 を参照します。
