# リリカルスライム v1

- 目的: Issue #400 のリリカルスライム（軽量な Policy/Value 推論を大量の探索へ変換する公式AI）の設計を定め、今回実装した部品と未実装の範囲を明記します。
- 状態: 設計（一部実装済み。達成状況は後述）
- 最終確認日: 2026-12-28

## 要約

リリカルスライムは、MobileNet 系の超軽量な Policy/Value モデルで 1 回の推論を極端に安くし、同じ時間で探索回数・候補幅・反復深さを増やす公式AIです。目標は、Raw の棋力ではなく、軽量推論で増やした探索を含む Full の棋力（固定時間の Full Rating）です。

Board-MobileNet の単体部品に加えて、Core adapter、Raw / Integrated / Full の探索（AlphaBeta と PUCT）、dynamic widening、探索量の記録、Registry 参加者情報、単体手法の参照版 5 件、Head の蒸留、重みの丸め（FP16 / INT8）、Dashboard 用の JSON、CPU の測定ツールを実装しました。数値はすべて仮の値で、Issue #400 に紐づけています。

残りは、GTX1080 の測定、教師（#397・#398・#399）の接続、整数演算の量子化推論、学習済みの重みでの Raw / Full Rating の測定、GUI（#323）の表示です。

承認: 未承認（主担当の判断待ち）

## 目的と非目標

- 目的: 1 回の推論を安くし、同じ時間から探索量を増やして、Full の棋力を上げること。
- 非目標: 推論の大型化。Raw の棋力を単独で最大化すること。Raw が弱くても、Full で勝てれば目的を満たします。
- 採用条件（Issue #428 の判定）: 同一条件・未学習の評価で固有の目的（同時間の探索量と Full の棋力）が改善し、既存の制約を満たすこと。勝率だけで設計変更を正当化しません。学習機構がない場合は学習を追加せず、実装比較で評価します。数値の閾値は実測後に定めます。

## 位置づけ（他の AI との違い）

- 泉（#397）・ウィード（#398）・プロペラ（#399）は、表現力と効率の frontier を探ります。リリカルスライムは、Full の探索量を増やすことを最優先にし、Raw の精度を犠牲にしてもよいとします。
- ボウケンシャ A（#394）は、一局の中で計算資源をいつ使うかを決めます。リリカルスライムは、1 回の推論を安くして同じ予算から探索量を増やします。ボウケンシャ A の既定の軽量脳として使える相性があります。
- 賢者メリースライム（#16）では、多くの安い評価が有利な局面で振り分けの候補になります。
- 単体手法の参照実装（#317）では、`pure_mobilenet_policy_v1`、`pure_mobilenet_value_v1`、`pure_board_mobilenet_v1`、`pure_mobilenet_search_first_v1`、`pure_mobilenet_distilled_v1` を Pure / Reference として登録します（`pure_entries` と `make_pure_engine`）。

## モデル構造

### 系統

MobileNet V2 / V3 を主軸にします。v0 の block は、1x1 拡張、depthwise k×k、任意の SE、射影、逆残差です。V3 風の SE と h-swish は ablation として切り替えられます。既定は ReLU6 かつ SE なしの V2 baseline で、遅延は測定ツールで比べます（棋力の比較は学習済みの重みが必要です）。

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

policy-guided AlphaBeta、PUCT / MCTS、hybrid candidate widening を比較し、MobileNet の安さがどの探索方式で最も効くかを測ります。

### Dynamic widening

Full の preset 候補です。余った評価予算を、1 depth、2 root width、3 不確かな分岐の順に動的に配分します。軽いネットワークなのに root 候補を固定少数にして利点を殺さないようにします。実装の挙動は「探索の仕様」に書きます。

## 共通契約

泉・ウィード・プロペラと、feature schema、action encoding、Policy/Value head の契約、WDL target、dataset snapshot、training protocol、search 実装、hardware を共有します。

## 公平な比較

比較は最低でも次の条件で行います。same params、same latency、same 1s wall-clock、same 10s wall-clock、same node / eval cap。特に固定 wall-clock を重視します。`lyrical_slime_search_bench` は固定時間と固定評価回数を分けて測ります。same params と same latency の比較は、他の AI のモデルが必要なので未測定です。

## 実装の依存と前提

- Core の合法手・千日手判定と `SearchRequest` / `SearchHistoryView`（#217）を使います。
- Board-MobileNet 本体（`kadoka_lyrical_slime`）は Core に依存しません。Core を使う部分は `kadoka_lyrical_slime_engine` に分けます。

## Core adapter の仕様

泉・ウィード・プロペラと共有する feature schema と action encoding は main にまだ無いため、次の案を仮の契約にします（#400）。

- 特徴面は 43 枚です。手番側の駒 14、相手の駒 14、持ち駒 7 × 2（枚数 ÷ 18）、反復回数 1（÷ 4）です。後手番は盤を 180 度回します。案として先後を分ける面も比べましたが、先後反転で同じ入力になる方が少ないデータで学べるので退けました。
- 着手は 139 種 × 81 マスです。(8 方向 × 8 距離 + 桂 2) × 成り / 不成と、打ち 7 です。案として移動元 × 移動先（81 × 81 × 2 + 打ち）も比べましたが、出力が約 1.2 倍になり、全結合の Head が必要になるので退けました。

## 探索の仕様

- Raw は policy が最上位の合法手、Integrated は policy 上位の候補を 1 手先の value で選びます。Full は AlphaBeta か PUCT です。
- dynamic widening（AlphaBeta）は、深さを `max_depth` まで増やし、次に根の幅を倍にして全合法手まで広げ、最後に上位 2 手の差が小さければ内側の幅を足します。PUCT は訪問回数の平方根だけ子を増やします。
- hybrid candidate widening として、駒取りと成りは policy の順位が低くても候補に入れます（`include_tactical`）。
- 予算は、評価回数（`eval_limit`）、`SearchLimits` の時間・ノード・深さ、取消フラグです。根の評価は必ず行うので、合法手があれば必ず手を返します。
- 合法手なしは負けで投了し、経路の千日手は引き分け、連続王手は王手側の負けにします。同点の順序は seed で決めます。
- 同じ局面の評価は、手数を除く SFEN と反復回数をキーに記憶します。unique nodes はこの記憶の件数です。
- 入玉宣言と合意による引き分けは扱いません（#400）。

## 蒸留と量子化の実装範囲

- 蒸留は `DistillationTeacher` が教師の接続口です。trunk を固定し、Policy Head と Value Head だけを更新します。trunk まで学習するには逆伝播の実装が必要で、共通の training protocol が無いため残しています（#400）。
- 量子化は重みを丸めて出力の誤差を調べる段階です。計算は FP32 のままなので、速度は変わりません（#400）。

## ハードウェア

### GTX1080

depthwise convolution が GTX1080 で速いとは仮定しません。batch 1 の遅延、depthwise / pointwise の kernel 遅延、SE の追加コスト、eval/s、search eval/s を実測します。必要なら、MobileNet 風より単純な dense convolution が速い場合も受け入れます（GPU の実装と実機が無いため未測定）。

### CPU

CPU の Full Engine でも、小さいネットワークに多くの探索を組み合わせて成立するかを測ります。結果は「CPU の測定結果」に書きます。

## 蒸留（Distillation）

teacher は泉・ウィード・プロペラ・ensemble / reanalysis とし、student をリリカルスライムにします。architecture の純粋比較では蒸留を OFF にし、公式の最強 preset では ON にできます（教師の接続は未実装）。

## 量子化（Quantization）

優先度は中から高です。FP32、対応する環境の FP16、INT8 の研究を比べ、量子化で得た速度を追加の探索へ還元して Full rating で評価します（速度と Full rating は未測定）。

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
| Board-MobileNet               | 達成   | 順伝播と Core adapter                                 |
| V2 inverted residual baseline | 達成   | 既定の構成                                            |
| V3 SE / activation ablation   | 一部   | SE と h-swish の切替と遅延の比較。棋力の比較は学習済みの重みが必要            |
| XS / S / M / L                | 達成   | preset。幅と段数は仮の値（#400）                             |
| Raw / Integrated / Full       | 達成   | `LyricalConfig::tier`                            |
| ExplorationGain metrics       | 一部   | 式と探索量の記録。Raw / Full Rating は学習済みの重みでの対局が必要          |
| dynamic widening              | 達成   | 「探索の仕様」を参照                                        |
| AlphaBeta / PUCT comparison   | 一部   | 同じ予算で測るツール。棋力の比較は学習済みの重みが必要                       |
| GTX1080 benchmark             | 残り   | GPU の推論実装と実機が無い                                   |
| CPU benchmark                 | 一部   | 測定ツールと参考値。負荷の無い環境での再測定が必要                         |
| distillation                  | 一部   | Head の蒸留と教師の接続口。教師の接続は #397・#398・#399             |
| quantization research         | 一部   | FP16 / INT8 の重みの丸め。整数演算の推論は未実装                     |
| Pure / Reference              | 達成   | 参照版 5 件の識別子と生成。蒸留版は蒸留済みの重みを渡す。共通の登録口は #317        |
| Lyrical Dashboard             | 一部   | 表示に渡す JSON。画面は #323 に接続する                          |

## 試験と検証

- `tests/lyrical_slime_board_mobilenet_test.cpp`: 畳み込みの手計算値、形状、決定性、不正な入力、活性化、SE。
- `tests/lyrical_slime_exploration_metrics_test.cpp`: SearchCapacity と ExplorationGain の式。
- `tests/lyrical_slime_engine_test.cpp`: 先後反転、着手の添字の重複なし、各段階と方式の合法手と決定性（同点）、評価回数の上限、widening、取消、合法手なし、1 手詰め、履歴の検査、Registry、参照版、蒸留の損失低下、量子化、JSON。

## CPU の測定結果

測定は 2026-12-28、4 コアの仮想環境で 1 コアに固定し、Release ビルドで行いました。他の作業のビルドが同時に動いていて、load average は約 15 でした。値は遅い側に大きくぶれるため、参考値です。規模の決定には使いません（#400）。負荷の無い環境での再測定が残っています。

順伝播だけの測定（入力 32 面、Policy 8 チャンネル、300 回）は次のとおりです。

| 構成           | XS 中央値 / p95 (ms) | S 中央値 / p95 (ms) | M 中央値 / p95 (ms) | L 中央値 / p95 (ms) |
| ------------ | ----------------- | ---------------- | ---------------- | ---------------- |
| V2（ReLU6、SEなし） | 1.35 / 65.1       | 66.1 / 74.2      | 72.4 / 142.1     | 139.4 / 167.6    |
| V3（h-swish、SE） | 1.32 / 65.4       | 66.4 / 74.3      | 65.2 / 129.4     | 143.6 / 149.0    |

中央値と p95 の差が 40 倍を超える行があり、時分割の待ち時間が測定値を支配しています。V2 と V3 の速度差は、この測定からは判断できません。

初期局面の探索（`lyrical_slime_search_bench 1000 200 30`、Core 接続の設定、AlphaBeta / PUCT）は次のとおりです。

| 規模 | 1 秒の評価回数（AlphaBeta / PUCT） | 200 評価の根の候補数（AlphaBeta / PUCT） |
| -- | ------------------------- | ----------------------------- |
| XS | 45 / 46                   | 8 / 22                        |
| S  | 23 / 22                   | 8 / 22                        |
| M  | 13 / 12                   | 8 / 22                        |
| L  | 7 / 8                     | 8 / 27                        |

学習していない重みでの対局（XS、30 手で打ち切り）は先後とも打ち切りでした。強さの根拠にはしません。

## 次の段

1. 自己対局の棋譜で trunk を含む学習を行い、Raw / Full Rating と ExplorationGain を測る。
1. 教師（#397・#398・#399）を `DistillationTeacher` へ接続する。
1. 整数演算の量子化推論と、GTX1080 の推論と測定。
1. Dashboard の画面（#323）と、参照版の共通登録口（#317）への接続。
