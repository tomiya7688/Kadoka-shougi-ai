# 今年は不作だなあ（稲庭戦法）v1

- 目的: Issue #347 の稲庭戦法の再研究AIのうち、Core に依存しない純粋な数値指標・状態名・検査の仕様を定めます。
- 状態: v1 の純粋部分を実装（Core 接続、NN、対局は未実装）
- 最終確認日: 2026-12-23

## 要約

`kadoka_shogi_inaniwa`（`tools/inaniwa`）は、稲庭らしさ（Inaniwa Territory）、待機手の余力（WaitingReserve）、打開責任（BreakResponsibility）、強制された悪化量（ForcedCommitment）、反撃の起動（CounterattackTrigger）、稲庭形の解除判定、LossToDrawConversion、Time-Control と由来の区分の名前を提供します。入力は局面から外部で求めた数値・局面キーの列だけで、盤面・Core には依存しません。重みと閾値の既定値は仮の値で、実測後に #347 で定めます。

## 目的と非目標

- 目的: 稲庭の identity（低い陣形、待機、打開責任の押し付け）を数値で扱えるようにすること。
- 非目標: 盤面からの特徴抽出、勝率の最大化、対局による Rating の算出。これらは下の「未実装（依存部分）」に残します。

## 指標

| 指標                     | 関数                              | 内容                                                                                              |
| ---------------------- | ------------------------------- | ----------------------------------------------------------------------------------------------- |
| Inaniwa Territory      | `inaniwa_affinity`              | 6特徴（0以上1以下）の重み付き平均。小さいほど良い特徴は1から引いて使う                                                           |
| WaitingReserve         | `waiting_reserve`               | 安全な可逆手・安全な往復・手番を損なわない組み替えの和。64ビットを超えたら拒否                                                         |
| 単純な往復の検出           | `is_repetition_farming`         | 局面キーの列で、同じ局面の出現回数が `repeat_limit`（既定3）以上なら往復とみなす                                                |
| BreakResponsibility    | `estimate_break_responsibility` | 相手の負担 `(1+不可逆)/(1+不可逆+相手の待機と改善)` と、自分の負担 `(1+劣化+相手の攻撃準備)/(1+劣化+相手の攻撃準備+自分の待機)` の差 `score`（-1から1） |
| ForcedCommitment       | `forced_commitment`             | 不可逆な突き・犠牲・構造弱体化・玉の露出・伸び過ぎの重み付き和                                                                 |
| CounterattackTrigger   | `evaluate_counterattack`        | 伸び過ぎ + 露出 + 疲弊 + 利得 - 代償 が閾値（既定1.0）以上なら起動                                                       |
| Exit policy            | `decide_exit`                   | Pwin と TacticalSafety の下限を先に適用し、その後 StayValue と ExitValue を比べる（同点は維持）                              |
| LossToDrawConversion   | `loss_to_draw_conversion_rate`  | 変換数 / 負け数。負けが無ければ値を返さない（nullopt）                                                                  |
| Time-Control / Provenance / Crop State | `time_control_key` など | 分類名。Rating と由来（source_confirmed・reconstructed・ai_generated）を分けるための名前                                 |

## 仮の値

重み（AffinityWeights、ForcedCommitmentWeights）、往復の下限（3）、反撃の閾値（1.0）は仮の値です。各定義の行に #347 を書き、実測後に定めます。

## 未実装（依存部分）

- Core 接続: 盤面から各特徴（歩の線、低い段、待機手、相手の打開余地、玉の露出、遠隔侵入）と各手の数を求める処理。Core の合法手と局面履歴を使います（Issue #217）。
- Crop State の遷移規則: 状態名だけを定義しました。どの条件でどの状態へ動くかは Issue に無いため、#347 で定めます。
- Exit の identity floor、territory duration、historical structure adherence の記録。
- Modern Inaniwa optimizer、anti-Inaniwa exploiter population、repair loop、historical reconstruction dataset（NN や対局を使うため）。
- 時間制御ごとの Rating、constrained/general benchmark、#323 の表示、#16 の stress-test 連携。
