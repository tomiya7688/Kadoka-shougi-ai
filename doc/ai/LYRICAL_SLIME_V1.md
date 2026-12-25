# リリカルスライム v1

- 目的: Issue #400 のリリカルスライム（軽量な Policy/Value 推論を大量の探索へ変換する公式AI）の設計を定め、今回実装した部品と未実装の範囲を明記します。
- 状態: 設計（一部実装済み。達成状況は後述）
- 最終確認日: 2026-12-25

## 要約

リリカルスライムは、MobileNet 系の超軽量な Policy/Value モデルで 1 回の推論を極端に安くし、同じ時間で探索回数・候補幅・反復深さを増やす公式AIです。目標は、Raw の棋力ではなく、軽量推論で増やした探索を含む Full の棋力（固定時間の Full Rating）です。

今回は、Issue #400 の「実装着手仕様 v2」の最初の段（単体 fixture）を実装しました。具体的には、Board-MobileNet の inverted residual（1x1 拡張・3x3 depthwise・1x1 射影・残差）と、共通の Policy/Value Head を、Core に依存せず特徴面の配列を入力として順伝播させる部品です。規模（XS / S / M / L）の幅と段数、拡張倍率、Head の大きさは仮の値で、Issue #400 に紐づけています。

未実装は、Core adapter（局面・履歴からの入力特徴の作成）、Registry 登録、固定条件の対局、固定時間・固定ノード数の比較、CPU・GTX1080 のベンチマーク、蒸留、量子化、ダイナミック・ワイドニング、GUI です。理由と次の段は「完了条件の達成状況」に書きます。

承認: 未承認（主担当の判断待ち）

## 目的と非目標

- 目的: 1 回の推論を安くし、同じ時間から探索量を増やして、Full の棋力を上げること。
- 非目標: 推論の大型化。Raw の棋力を単独で最大化すること。Raw が弱くても、Full で勝てれば目的を満たします。
- 採用条件（Issue #428 の判定）: 同一条件・未学習の評価で固有の目的（同時間の探索量と Full の棋力）が改善し、既存の制約を満たすこと。勝率だけで設計変更を正当化しません。学習機構がない場合は学習を追加せず、実装比較で評価します。数値の閾値は実測後に定めます。

## 位置づけ（他の AI との違い）

- 泉（#397）・ウィード（#398）・プロペラ（#399）は、表現力と効率の frontier を探ります。リリカルスライムは、Full の探索量を増やすことを最優先にし、Raw の精度を犠牲にしてもよいとします。
- ボウケンシャ A（#394）は、一局の中で計算資源をいつ使うかを決めます。リリカルスライムは、1 回の推論を安くして同じ予算から探索量を増やします。ボウケンシャ A の既定の軽量脳として使える相性があります。
- 賢者メリースライム（#16）では、多くの安い評価が有利な局面で振り分けの候補になります。
- 単体手法の参照実装（#317）では、`pure_mobilenet_policy_v1`、`pure_mobilenet_value_v1`、`pure_board_mobilenet_v1`、`pure_mobilenet_search_first_v1`、`pure_mobilenet_distilled_v1` を Pure / Reference として登録します（未実装）。

## モデル構造

### 系統

MobileNet V2 / V3 を主軸にします。v0 の block は、1x1 拡張、depthwise k×k、任意の SE、射影、逆残差です。V3 風の SE と h-swish は ablation として切り替えられます（部品は実装済み。既定は ReLU6 かつ SE なしの V2 baseline で、比較実験は未実施）。

9x9 の盤面に画像用の downsampling は持ち込みません。

### Board-MobileNet

公式 v0 は、9x9 の特徴面を入力にし、stem、inverted residual の段、Policy Head、Value Head を通します。trunk 中は 9x9 の解像度を保ちます。

今回の実装（`tools/lyrical_slime`）:

- stem: 3x3 畳み込みと活性化（既定 ReLU6）
- 各段: 1x1 拡張（活性化）→ 3x3 depthwise（活性化）→ 任意で SE → 1x1 射影（線形）→ 入力と同じ形なら残差加算
- 活性化: `BlockActivation` で ReLU6 と h-swish（x × ReLU6(x + 3) / 6）を選ぶ。既定は ReLU6
- SE（`use_se`、既定は OFF）: チャンネルごとの平均 → 全結合（中間幅は拡張後のチャンネル数 ÷ 縮小率 4。縮小率は仮の値 #400）→ ReLU → 全結合 → hard-sigmoid（ReLU6(x + 3) / 6）の倍率を掛ける。SE を使わない時は乱数の列が変わらず、既定の初期値は従来と同じ
- Policy Head: 1x1 畳み込み（線形）を平坦化し、81 × policy_channels の logit を出す
- Value Head: 全マスの平均 → 全結合 → ReLU → 全結合 → tanh
- 重みは seed から決定的に作ります（同じ seed と設定なら同じ出力）。学習は含みません。

### 規模（Model scales）

| 規模         | 幅（仮の値 #400） | 段数（仮の値 #400） | 位置づけ      |
| ---------- | ----------- | ------------ | --------- |
| Lyrical-XS | 16          | 2            | 極端に安い     |
| Lyrical-S  | 24          | 3            | 探索優先の既定候補 |
| Lyrical-M  | 32          | 4            | 均衡        |
| Lyrical-L  | 40          | 5            | 軽量の上限     |

幅は基準幅 32 に 0.5 / 0.75 / 1.0 / 1.25 を掛けた値です。段数と幅はすべて仮の値で、実測後に定めます（#400）。拡張倍率 4、Policy の出力チャンネル 8、Value の中間幅 32、入力特徴面 32 も仮の値です（#400）。

## 探索

### 探索優先の最重要 Champion

通常のモデル選択は best Raw rating です。リリカルスライムは best Full rating under fixed wall-clock を最重要の Champion にします。同じ 1 秒で、大きいモデルが 500 評価、リリカルスライムが 5000 評価できるなら、後者が探索で逆転できるかを測ります。

### Exploration Capacity

新しい指標は次のとおりです。

- SearchCapacity = neural_evals_per_second
- ExplorationGain = FullRating − RawRating

あわせて、root の候補評価数、平均の完了深さ、PUCT のシミュレーション数、unique node 数、戦術的な分岐のカバー数を記録します。

### Raw / Integrated / Full

- Raw: Policy/Value 単体。弱くてもよく、基準として保存します。
- Integrated: 共通の浅い統合。
- Full: 本命。軽量推論を最大限探索へ変換します。

### 探索方式の比較

policy-guided AlphaBeta、PUCT / MCTS、hybrid candidate widening を比較し、MobileNet の安さがどの探索方式で最も効くかを測ります（未実装）。

### Dynamic widening

Full の preset 候補です。余った評価予算を、1 depth、2 root width、3 不確かな分岐の順に動的に配分します。軽いネットワークなのに root 候補を固定少数にして利点を殺さないようにします（未実装）。

## 共通契約

泉・ウィード・プロペラと、feature schema、action encoding、Policy/Value head の契約、WDL target、dataset snapshot、training protocol、search 実装、hardware を共有します。

## 公平な比較

比較は最低でも次の条件で行います。same params、same latency、same 1s wall-clock、same 10s wall-clock、same node / eval cap。特に固定 wall-clock を重視します（未実装）。

## 実装の依存と前提

- Core の履歴・合法手・終局判定は、`SearchRequest` と `SearchHistoryView`（#217）を使う想定です。main には履歴付きの入口が既にあります。
- 今回の部品は Core に依存しません。入力は CHW 順の特徴面の配列です。Core adapter（局面から特徴面、Policy の logit から着手への変換）は次の段です。

## ハードウェア

### GTX1080

depthwise convolution が GTX1080 で速いとは仮定しません。batch 1 の遅延、depthwise / pointwise の kernel 遅延、SE の追加コスト、eval/s、search eval/s を実測します。必要なら、MobileNet 風より単純な dense convolution が速い場合も受け入れます（未実装）。

### CPU

CPU の Full Engine でも、小さいネットワークに多くの探索を組み合わせて成立するかを測ります（未実装）。

## 蒸留（Distillation）

teacher は泉・ウィード・プロペラ・ensemble / reanalysis とし、student をリリカルスライムにします。architecture の純粋比較では蒸留を OFF にし、公式の最強 preset では ON にできます（未実装）。

## 量子化（Quantization）

優先度は中から高です。FP32、対応する環境の FP16、INT8 の研究を比べ、量子化で得た速度を追加の探索へ還元して Full rating で評価します（未実装）。

## 失敗モード

- TinyBrain: leaf の value 精度が低く、探索で救えない。
- PriorCollapse: policy が弱く、分岐の順序が悪い。
- SearchWaste: eval/s の増加が価値の低い分岐へ流れる。
- DepthwiseSlowPath: FLOPs は低いが、実機で遅い。
- DistillationCeiling: teacher の情報を小さい容量へ保持できない。

## 数値の調整

数値は設定化します（`BoardMobileNetConfig` と `preset_config`）。リーグを繰り返して自動で調整する仕組みは、Issue #400 がその作業を求める段で入れます。今回は入れません（未実装）。

## 完了条件の達成状況

| 完了条件（Issue #400）              | 状態   | 内容・理由                                            |
| ----------------------------- | ---- | ------------------------------------------------ |
| Board-MobileNet               | 一部実装 | 単体の順伝播（stem・段・Policy・Value）を実装。Core adapter は未実装 |
| V2 inverted residual baseline | 一部実装 | 1x1 拡張・3x3 depthwise・1x1 射影・残差を実装。比較実験は未実施       |
| V3 SE / activation ablation   | 一部実装 | SE（既定 OFF、縮小率は仮 #400）と h-swish（既定 ReLU6）を部品に実装。比較実験は未実施 |
| XS / S / M / L                | 一部実装 | 規模の preset と、パラメータ数の単調増加を試験。値は仮（#400）            |
| Raw / Integrated / Full       | 未実装  | 探索との接続が必要                                        |
| ExplorationGain metrics       | 未実装  | 探索の計測が必要                                         |
| dynamic widening              | 未実装  | 探索の実装が必要                                         |
| AlphaBeta / PUCT comparison   | 未実装  | 探索の実装が必要                                         |
| GTX1080 benchmark             | 未実装  | 実機の測定が必要                                         |
| CPU benchmark                 | 未実装  | 実機の測定が必要                                         |
| distillation                  | 未実装  | teacher の用意が必要                                   |
| quantization research         | 未実装  | 研究段階                                             |
| Pure / Reference              | 未実装  | #317 の登録が必要                                      |
| Lyrical Dashboard             | 未実装  | #323 の GUI が必要                                   |

## 試験と検証

- 試験: `tests/lyrical_slime_board_mobilenet_test.cpp`（CTest 名 `lyrical_slime_board_mobilenet_test`）
- 内容: depthwise の単一インパルス（手計算）、盤端のパディング、1x1 畳み込みの手計算値、大きさと kernel の検証、順伝播の形状と値域（tanh）、同じ seed の決定性と違う seed での差、不正な設定と入力の拒否、規模 preset の単調増加、ReLU6 と h-swish の既知の値、SE を入れた時のパラメータ数（式どおりの増加）と決定性、h-swish の選択で出力が変わること、SE の縮小率 0 の拒否。
- 未検証: 先後反転、取消、空候補、同点、終局の扱い（探索と Core adapter の段で試験します）。

## 仕様不足（#400）

Issue #400 の完了条件のうち、他の Issue や実機・探索の実装を待つ項目です。推測の値は置かず、待つ先を書きます。

- Core adapter（局面・履歴から特徴面を作り、Policy の logit を合法手へ対応づける）: 依存: #217 の `SearchHistoryView` の使い方、着手変換の仕様
- Raw / Integrated / Full: 依存: 探索実装と Core adapter
- ExplorationGain metrics（SearchCapacity、root 候補数、完了深さ、PUCT の simulation 数、unique node 数）: 依存: 探索の計測の実装
- dynamic widening: 依存: 探索の実装（AlphaBeta / PUCT）
- AlphaBeta / PUCT comparison: 依存: 探索実装と Core adapter
- GTX1080 benchmark / CPU benchmark: 依存: 実機の測定環境と、探索を含む eval/s の計測
- distillation: 依存: teacher（#397・#398・#399 の学習済み重み）と学習の仕組み
- quantization research: 依存: FP16 / INT8 の対応環境と、本層の推論の安定化
- Pure / Reference: 依存: #317 の登録口
- Lyrical Dashboard: 依存: #323 の GUI
- 規模・段数・幅・拡張倍率・SE の縮小率・Head の大きさ: 依存: 上記の実測（仮の値 #400）

## 次の段（未実装の範囲）

1. Core adapter: 局面と履歴（`SearchHistoryView`）から特徴面を作り、Policy の logit を合法手へ対応づける。取消・空候補・同点・終局・先後反転を試験する。
1. Registry 登録と固定条件の対局（同じ時間、同じノード数）。
1. 探索方式（AlphaBeta / PUCT）と計測（SearchCapacity、ExplorationGain）。
1. CPU と GTX1080 の測定。測定の結果で規模と段数を決める。
1. Pure / Reference、蒸留、量子化、ダイナミック・ワイドニング、GUI。

次の段の作業は Issue #400 の本文を正本とし、この文書の表で状態を更新します。
