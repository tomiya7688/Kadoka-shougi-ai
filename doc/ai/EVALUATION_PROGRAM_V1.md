# 不気味な種 Evaluation Program v1

- 状態: v1 実装（一部未達。未達は Issue #319 の対応表に依存番号つきで示す）
- 最終確認日: 2026-12-18

## 要約

不気味な種は、重みを学習する評価関数ではなく、局面から計算できる特徴量（Feature Library v1）を部品にし、型付きの式（Evaluation DSL v1）として書かれた評価プログラムを変異・交叉・選択で改良する AI です。最終成果物は重み行列ではなく、正準テキスト・hash・版を持つ式です。v1 では、特徴量表・安全な式の評価器・正準形と hash・係数と構造と交叉の変異・GP の基準の探索・対局による適応度・保留検査・記号 Expert の応答形式を、`kadoka_shogi_evaluation_program` として実装しました。公式 AI としての League 登録、殿堂の永続化、メリースライムとの接続は未実装です。

## 目的と非目標

- 目的: 評価式そのものを自己合成・進化させ、全力で勝つ評価関数を育てる。式は人間が完成形を与えず、探索で得る。
- 非目標: 説明しやすさを優先して弱くすること。ブラックボックスの重み更新を核の評価手段にすること。
- 学習: v1 の探索は重みの勾配を使わず、NN を使いません。そのため `tools/learning_core`（Torch 仕様・GPU 自動）は使いません。GPU は使っておらず、GPU の有無は未確認です。

## 構成

| 層 | 実装 | 役割 |
| --- | --- | --- |
| 特徴量表 | `feature_library.hpp/.cpp` | 32 個の観測量を固定順の整数で返す（駒数・持ち駒・利き・王周り・浮き駒・合法手数・王手・手数） |
| 式の DSL | `dsl.hpp/.cpp` | 型付き AST（整数・真偽値）、制約検査、正準テキスト、読み込み、hash、有限予算の評価、記録 |
| 変異と交叉 | `mutation.hpp/.cpp` | SplitMix64 による決定的な乱数。係数変異・構造変異・部分木交叉を別の種類として記録 |
| 評価器 | `program_evaluator.hpp/.cpp` | 式を `alpha_beta::Evaluator` として使う。内訳の記録。参照式 `pure_symbolic_evaluation_v1` |
| 最適化 | `optimizer.hpp/.cpp` | 集団・トーナメント選択・重複除去・殿堂・世代要約・保留検査 |
| 対局適応度 | `match_fitness.hpp/.cpp` | 固定の開始局面で先後を入れ替えて指し、αβ探索で勝率を返す |
| Expert I/F | `symbolic_expert.hpp/.cpp` | 評価値・候補順位・寄与・確信度・版を1つの応答にまとめる |

## DSL v1 の規則

- 型は整数（Int）と真偽値（Bool）。根は Int。`if` は両枝の型を揃える。
- 演算: 定数、特徴量、`add sub mul div min max abs clamp lt le gt ge eq and or not if`。
- 整数の飽和: 結果は `kValueLimit` の範囲に収める（#319 仮の値）。積は割り算で上限を確かめ、オーバーフローを起こさない。
- 0除算は 0。整数の除算は 0 方向へ切り捨てる。NaN と Inf は整数だけなので発生しない。
- 再帰・ループ・外部入出力は持たない。深さは `max_depth` で検査する。
- 予算: 節点は高々1回しか評価されないので、`max_nodes` 以下の式は `max_ops` 以下で完了する。検査済みの式の評価は予算超過しない。
- 正準テキスト: 可換な演算（add・mul・min・max・eq・and・or）の子は辞書順に並べる。`program_hash` は `dsl_v1` の版と正準テキストの FNV-1a 64 bit で、16 桁の16進。

## Feature Library v1

手番側（own）と相手側（opp）に同じ 15 項目を置き、最後に `ply` と `non_king_pieces` を加えます（計 32）。各項目は、駒の点数のような完成した価値判断を含みません。

| 項目 | 内容 |
| --- | --- |
| `pawn` `lance` `knight` `silver` `gold` `bishop` `rook` | 盤上の基本の駒の枚数 |
| `promoted` | 盤上の成駒の枚数 |
| `board_pieces` | 盤上の玉を除く駒数 |
| `king_neighbors` | 玉の隣接8マスにある玉以外の味方の駒数 |
| `control` | その側の利きがあるマスの数 |
| `hanging` | 相手の利きを受け、自分の利きが無い玉以外の駒の数 |
| `hand_total` | 持ち駒の総数 |
| `legal_moves` | その側の合法手数。相手側は手番を反転した局面で数える。手番側が王手されている時は玉を取る手を除いた疑似合法手で近似する（`MobilityTerm` と同じ近似） |
| `in_check` | その側の玉が王手されていれば1 |

名前と順序は `feature_library_v1` の一部です。変えるときは版を上げます。

## 変異・交叉・探索

- 係数変異（`const_shift` `const_reset`）: 定数の値だけを変える。
- 構造変異（`subtree_replace` `operator_change` `branch_insert` `subexpression_reuse`）: 木の形を変える。
- 交叉（`subtree_crossover`）: 両親の整数の部分木を交換する。
- 制約を満たさない子は採用せず、`kMutationAttempts` まで作り直す（#319 仮の値）。
- 探索 `run_program_search`: 初期集団を作り、各世代でトーナメント選択して子を作り、identity で重複を捨て、適応度の高い順に集団の大きさまで残す。各世代の最良を殿堂に残し、消さない。罰則 `complexity_penalty` は既定 0。
- 系譜（provenance）: 個体ごとに、世代・種類・操作名・親 hash・子 hash を記録する。

## 対局適応度と保留検査

- `match_score`: 開始局面ごとに先後を入れ替えて2局指す。手は `AlphaBetaSearch`（深さ既定1、ノード上限 100000。#319 仮の値）で選ぶ。終局は `adjudicate_terminal_position`、手数上限（既定 40。#319 仮の値）は駒の差で判定する。引き分けは0.5点。
- `check_heldout`: 未見の開始局面（保留側）でその個体の適応度を求め、参照の値以上なら通す。差の下限 0 は #319 仮の値で、実測の後に決める。

## Expert I/F

`answer_symbolic_expert` は、局面の評価値、合法手の順位（指した後の評価を手番側の視点に直したもの）、根の直下の節点の値（寄与）、確信度、式の hash と版を返します。確信度は1位と2位の差 `gap` から `gap / (gap + 100)` で求めます。100 は `CONFIDENCE_SCORER_V1` の基準値を借りた #319 仮の値です。選択肢が1つなら1、無ければ0です。

## 仮の値（#319）

以下は設計で決まらなかったため、既存の値を参考に置いた初期値です。学習や対局の成績で変えるとき、この表と代入箇所を同時に更新します。

| 値 | 置いた値 | 場所 |
| --- | --- | --- |
| 整数の飽和範囲 | 2^40 | `dsl.hpp` の `kValueLimit` |
| 定数の絶対値の上限 | 1000000 | `dsl.hpp` の `kMaxConstant` |
| 式の上限（深さ・節点数・演算数） | 12・64・64 | `dsl.hpp` の `ProgramLimits` |
| 評価値の飽和 | 100000 | `program_evaluator.hpp` の `kMaxEvalScore`（詰み点より小さい） |
| 変異の再試行 | 8 回、初期の生成 64 回/個体 | `mutation.hpp` と `optimizer.cpp` |
| 探索の集団・世代・子の数 | 6・3・12 | `optimizer.hpp` の `SearchConfig` |
| 対局の手数・深さ・ノード | 40・1・100000 | `match_fitness.hpp` の `MatchSettings` |
| 確信度の基準の差 | 100 cp | `symbolic_expert.cpp` |
| 保留検査の差の下限 | 0 | `optimizer.cpp` の `check_heldout` |

## Issue #319 の完了条件と対応

状態の凡例: 達成＝実装とテストが揃う。部分＝一部のみ。未達＝未実装。依存は残りの作業の前提です。

| 完了条件 | 状態 | 実装箇所 | 依存・残り |
| --- | --- | --- | --- |
| 公式AI manifest | 未達 | （正準の identity と版は `program_hash` と `kDslVersion` `kFeatureLibraryVersion`） | manifest ファイルの形式を AI Pool の登録形式に合わせる。依存: #302 と `PARTICIPANT_REGISTRY_V1` |
| Feature Library | 達成 | `feature_library.hpp/.cpp` | — |
| Evaluation DSL | 部分 | `dsl.hpp/.cpp` | 対数・平方根などの安全な変換、正規化比、フェーズ条件の特徴量、有界ループは未実装 |
| sandboxed execution | 達成 | `dsl.cpp` の `evaluate_program`（入出力なし、再帰は深さで制限、予算、0除算と飽和） | コンパイル型の制限 IR は未実装（インタプリタのみ） |
| Evaluation Program serialization/hash | 達成 | `to_canonical_text` `parse_program` `program_hash` | hash は FNV-1a 64 bit。同じ hash の別式を完全比較する処理は未実装 |
| no-black-box-weight Pure evaluator | 達成 | `program_evaluator.hpp/.cpp` | — |
| program mutation/crossover | 達成 | `mutation.hpp/.cpp` | 定数の最適化は係数変異のみ（CMA-ES 等は未実装） |
| program optimizer baseline | 達成 | `optimizer.hpp/.cpp` の `run_program_search` | GP の基準のみ。MAP-Elites・Bayesian 等は未実装 |
| search integration | 達成 | `ProgramEvaluator`（`alpha_beta::Evaluator`）、テストで `AlphaBetaSearch` と接続 | 探索自体の合成は別段階 |
| match/League fitness | 部分 | `match_fitness.hpp/.cpp`（ローカルの固定対局のみ） | League の対局と評価は未実装。依存: #302 |
| population + Hall of Fame | 部分 | `optimizer.cpp`（メモリ上の集団と世代の殿堂） | 殿堂の保存と読み込みは未実装。Quality-Diversity は未実装 |
| traceable contribution output | 部分 | `EvaluationTrace`（節点の経路・演算・値）と Expert の寄与 | 候補間の比較の詳細表示と、保存された対局データへの記録は未実装 |
| anti-overfit benchmark | 部分 | `check_heldout`（参照と比べる保留検査） | 複数の相手・複数の持ち時間・未見の定跡の集合は未実装 |
| generation/provenance管理 | 部分 | `Individual::generation` と `lineage`、`GenerationRecord` | 永続化と系譜の検索は未実装 |
| AI Pool / League登録 | 未達 | — | 依存: #302 と `PARTICIPANT_REGISTRY_V1` |
| pure_symbolic_evaluation reference | 部分 | `make_pure_symbolic_reference`（名前は `kPureSymbolicReferenceName`） | League への Reference 登録は未実装。依存: #317 と AI Pool 登録 |
| 賢者メリースライム Expert I/F | 部分 | `symbolic_expert.hpp/.cpp` の `answer_symbolic_expert` | #16 の Expert との接続は未実装。依存: #16 |

## 実装フェーズ（Issue の 1〜20）の対応

1〜4（Feature Library、DSL、安全な評価器、手で作る最小の基準）と 5〜9（ランダム生成、変異と選択、GP の基準、探索への接続、対局による適応度）は実装済みです。10（集団と殿堂）と 13（内訳の記録）は部分的、11（定数の最適化）は係数変異のみ、12（フェーズで分ける式）は If で書けるが、フェーズの特徴量は未実装です。14（保留検査）と 15（AI Pool 登録）は部分または未達です。16（失敗からの書き換え）は、トレーニングセンターとの連携に依存するため未実装です。17（別の合成器）、18（他ゲームへの展開）、19（メリースライムとの接続）、20（継続的な進化）は未実装です。

## テスト

`kadoka_evaluation_program_test`（`tests/evaluation_program_test.cpp`）は次を検査します。

- 特徴量: 個数、名前から番号への往復、startpos の値（盤上の玉以外の駒 19、合法手 30）、乱数対局の王手の局面での計算（以前の不具合の回帰）。
- DSL: 型の拒否、個数・未知の名前・構文の拒否、深さと節点数の上限、予算超過、0除算、飽和、clamp、if、論理演算。
- 正準形と hash: 可換な並べ替えで同じ hash、読み戻しで正準テキストが一致、異なる式で hash が異なる。
- 変異と交叉: 同じ seed で同じ結果、300 回の変異・交叉で制約違反が無い、交叉を変異として受け付けない。
- 参照式と探索: startpos の参照評価が0、内訳の記録と演算数の一致、`AlphaBetaSearch` の決定性。
- Expert: 候補順位の降順、寄与の数、確信度の範囲、版と hash。
- GP: 同じ seed で同じ最良、殿堂と世代の数、初期より悪くならない、集団1の拒否、保留検査の通過と不通過。
- 対局: 同一評価器の対局が0.5、結果が[0,1]、開始局面が空の拒否。

検査コマンド: `cmake --build` の後に `ctest -R kadoka_evaluation_program_test`。

## 未解決点

- 公式 AI manifest、AI Pool・League 登録、殿堂の永続化、メリースライムとの接続（#302・#317・#16 に依存）。
- 仮の値の実測による調整（上の表の #319 の値）。
- hash の衝突に対する完全比較。
- 学習・評価の成績による採否は League が無いため未評価。
