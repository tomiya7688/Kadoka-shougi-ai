# 不気味な種 Evaluation Program v1

- 状態: v1 実装（一部未達。未達は Issue #319 の完了条件対応表に依存 Issue 番号つきで示す）
- 最終確認日: 2026-12-20

## 要約

不気味な種は、重みを学習する評価関数ではなく、局面から計算できる特徴量（Feature Library v2）を部品にし、型付きの式（Evaluation DSL v1）として書かれた評価プログラムを、変異・交叉・選択で改良する AI です。最終成果物は重み行列ではなく、正準テキストと hash と系譜を持つ式です。

v1 では、特徴量表・安全な式の評価器（保護演算・飽和・有界ループ・予算）・正準形と hash・係数変異、構造変異、部分木交叉・遺伝的計画法の基準実装・固定の開始局面による対局適応度（先後入替え、手続き的な開始局面、別の種による検査）・殿堂・trace（根の直下の項、if の枝、木の全節点）・アーカイブ（保存と読込時の hash 検査）・公式 manifest の JSON・記号 Expert の応答形式を、`kadoka_shogi_evaluation_program` として実装しました。League 本体、AI Pool への登録、賢者メリースライムとの接続、公式設定の実行は未達です（#302・#317・#16 に依存。公式の実行は計算量が大きく、この作業では未実行）。

## 目的と非目標

- 目的: 評価式そのものを自己合成・進化させ、全力で勝つ評価関数を育てる。式は人間が完成形を与えず、探索で得る。
- 非目標: 説明しやすさを優先して弱くすること。ブラックボックスの重み更新を核の評価手段にすること。
- 学習: v1 の探索は重みの勾配を使わず、NN を使いません。式の中の定数は NN の重みとは別の、式の明示的な parameter として保存します。

## 構成

| 層 | ファイル | 役割 |
| --- | --- | --- |
| 特徴量表 | `tools/evaluation_program/src/feature_library.cpp` | 33 個の観測量を固定順で返す |
| 式の DSL | `tools/evaluation_program/src/dsl.cpp` | 型付き AST、検査、正準テキスト、読込、hash、評価 |
| 変異と交叉 | `tools/evaluation_program/src/mutation.cpp` | SplitMix64、型を保つ生成、係数変異・構造変異・交叉 |
| 評価器 | `tools/evaluation_program/src/program_evaluator.cpp` | 式を `alpha_beta::Evaluator` として使う。trace |
| 対局適応度 | `tools/evaluation_program/src/match_fitness.cpp` | 手続き的な開始局面、先後入替え、勝率、検査用の種 |
| 進化 | `tools/evaluation_program/src/optimizer.cpp` | 集団、トーナメント選択、重複除去、殿堂、係数の山登り |
| 保存 | `tools/evaluation_program/src/archive.cpp` | 集団・殿堂・世代・系譜のテキスト保存と読込時の検査 |
| manifest と Expert | `tools/evaluation_program/src/official_manifest.cpp` | 公式 manifest の JSON、記号 Expert の応答形式、USI 文字列 |
| 公式実行 | `tools/evaluation_program/official_search_main.cpp`（`kadoka_fushigi_tane_search`） | 公式設定で進化し、アーカイブと manifest を出力する |
| 検査 | `tests/evaluation_program_test.cpp`（`kadoka_evaluation_program_test`） | 検査 397 件 |

中核ループ（Issue の図どおり）: Feature Library → DSL → 生成・変異・交叉 → 対局と探索による適応度 → 選択 → 次の式。

## Feature Library v2

手番側（`own_`）と相手側（`opp_`）に同じ 15 項目、局面全体に 3 項目を置く（計 33）。完成した価値判断（駒の点数など）は含めない。

| 項目 | 内容 |
| --- | --- |
| `pawn` `lance` `knight` `silver` `gold` `bishop` `rook` | 盤上の基本の駒の枚数 |
| `promoted` | 盤上の成駒の枚数 |
| `board_pieces` | 盤上の玉以外の駒数 |
| `king_neighbors` | 玉の隣接8マスにある玉以外の味方の駒数 |
| `control` | その側の利きがあるマスの数 |
| `hanging` | 相手の利きを受け、自分の利きが無い玉以外の駒の数 |
| `hand_total` | 持ち駒の総数 |
| `legal_moves` | その側の合法手数。相手側は手番を反転した局面の疑似合法手で数える（玉取りの例外を避ける近似。engine の仕様は変更しない。#319） |
| `in_check` | その側が王手されているか |
| `ply` `non_king_pieces` `phase_endgame` | 手数、盤上の玉以外の駒数、終盤判定（駒数が仮の値以下なら1） |

## Evaluation DSL v1

- 型は整数（Int）と真偽値（Bool）。根は Int。`if` は両枝の型を揃える。
- 演算: 定数、特徴量 `$名前`、`add sub mul div min max abs clamp log2 sqrt ratio`、比較 `lt le gt ge eq`、論理 `and or not`、`if`、有界ループ `(sum_range $名前 N)`。
- 保護: 0除算は0、整数除算は0方向へ切り捨て、結果は ±2^40 に飽和させる。`log2` は0以下を0、`sqrt` は負を0、`ratio` は `a / (a + b) * 1000`（分母0は0）。NaN と Inf は整数だけなので起きない。
- 有界ループは反復数が 1 から 16 まで。再帰と外部入出力は無い。
- 検査（`check_program`）: 特徴量の添字、演算子の引数の個数と型、深さ、費用（節点数と反復の和）、根が Int であること。
- 評価は if の両枝を必ず評価する。そのため評価の費用は検査の費用と一致し、予算を超える計算は起きない。
- 正準テキスト: 可換な演算（add・mul・min・max・eq・and・or）の子は辞書順。`program_hash` は `dsl_v1` の版と正準テキストの FNV-1a 64bit を 16 桁の16進にしたもの。
- 例: `(add (sub $own_board_pieces $opp_board_pieces) (sum_range $own_lance 2))`

## 変異・交叉・進化

- 乱数は SplitMix64（種から決定的）。同じ種と同じ条件なら、同じ式の列と殿堂になる。
- 係数変異: 定数の1つを ±8 の範囲で変える。構造変異: 節点を1つ選び、同じ型の部分木を差し替える。交叉: 同じ型の部分木を2つの式の間で交換する。
- すべての子は検査を通すまで採用しない。落とした数は `invalid_rejected` に記録する。
- 同じ hash の式は1世代の中で重複させない（`duplicates_skipped`）。評価済みの式は hash で再利用する（`cache_hits`）。
- 系譜（provenance）: 変異の種類（generation・coefficient・structure・crossover）、親の hash、交叉の相手の hash、生まれた世代を保存する。
- 殿堂: 歴代の上位を hash の重複なしで残す。世代ごとに要約（最良・平均・評価数）を残す。
- 定数の最適化: `tune_constants` が係数変異の山登りを行い、適応度が厳密に上がった候補だけを採用する（格子探索・CMA-ES は未達。#319 の後続）。
- 選択の順序: 適応度、次に式の費用（小さい方）、次に hash。

## 対局適応度と過適合の検査

- 開始局面: 平手から、種から決めた乱順の合法手で `opening_plies` 手進める。終局した局面は捨てる。
- 相手: 駒の価値の差（`MaterialEvaluator`）と玉安全点の差（`KingSafetyEvaluator`）を使う αβ 探索の2つ。
- 1局: 先後を入れ替えて2局。勝ち1、引き分け0.5、負け0。`max_plies` で引き分け。終局判定は `adjudicate_terminal_position` を使う。
- 適応度: 相手ごとの平均勝率の平均（0以上1以下）。式の評価は `alpha_beta::AlphaBetaSearch` の葉の評価として使う。
- 検査用: `held_out_rate` は学習と別の種で作った開始局面で勝率を求める（未見の開始局面）。同じ種は拒否する。
- 未達: 戦型の多様な相手（AI Pool）・複数の持ち時間・過去の殿堂との League 対局は #302 に依存。

## 公式 manifest と記号 Expert

- `build_official_manifest` は JSON テキストを作る。式の hash・正準形・世代・系譜、版（`dsl_v1`・`feature_library_v2`）、進化の条件、探索の条件（固定の深さとノード数）、検査用の勝率と種、登録の状態（`not_registered`）を含む。
- 登録は行わない。AI Pool / League 登録は #302 に、Pure/Reference の登録は #317 に依存する。
- 参照式（比較用の最小式）: `kReferenceProgramText`（駒数と持ち駒の差）。
- 記号 Expert（`answer_symbolic_expert`）: 評価値、候補手の順位（手番側の視点、評価の大きい順）、根の直下の寄与、式の hash、DSL の版を1つの応答にする。賢者メリースライムとの接続は #16 に依存する。確信度（安定性）は #16 の定義に依存する。

## 完了条件の対応（Issue #319）

| 完了条件 | 状態 |
| --- | --- |
| 公式AI manifest | 一部達成（JSON の生成は実装済み。登録は未達 #302 #317） |
| Feature Library | 達成 |
| Evaluation DSL | 達成 |
| sandboxed execution | 達成（無限ループ・再帰・外部入出力なし、保護演算、費用の予算、決定的） |
| Evaluation Program serialization/hash | 達成（正準テキスト、FNV-1a、読込時の再検査） |
| no-black-box-weight Pure evaluator | 達成（式の評価だけで、NN を含まない） |
| program mutation/crossover | 達成 |
| program optimizer baseline | 達成（遺伝的計画法の基準実装と係数の山登り） |
| search integration | 達成（`alpha_beta::Evaluator` として探索の葉に使う） |
| match/League fitness | 一部達成（固定の開始局面と2種の相手による対局適応度。League 本体は未達 #302） |
| population + Hall of Fame | 一部達成（同じ探索の中の殿堂。過去世代との League は未達 #302） |
| traceable contribution output | 達成（根の直下の項、if の枝、特徴量、木の全節点の内訳。`ProgramTrace::nodes`） |
| anti-overfit benchmark | 一部達成（未見の開始局面の検査、2種の相手。持ち時間の違う検査と戦型の多様な相手は未達 #302） |
| generation/provenance管理 | 達成（世代、系譜、変異の種類、アーカイブ） |
| AI Pool / League登録 | 未達（#302） |
| pure_symbolic_evaluation reference | 一部達成（参照式は作成。登録は未達 #317） |
| 賢者メリースライム Expert I/F | 一部達成（応答形式を実装。接続と確信度は未達 #16） |

本文の後続項目（Issue の実装フェーズ 17〜20 相当）: 別の式の生成器、failure-driven rewrite（失敗局面の診断。#16 と #319 の後続）、cross-game adapter、継続的な進化は未達（#319 の後続。依存の番号は本文に無い）。

## 仕様不足（#319）

未達の項目と、その依存を示します。依存が番号で示されていない項目は、仕様が足りないため実装しません。

- 依存: #302 — AI Pool / League 本体、公式 manifest の登録、持ち時間の違う検査、戦型の多様な相手、過去の殿堂との League 対局。
- 依存: #317 — Pure/Reference の参照式の登録（参照式の作成は達成済み）。
- 依存: #16 — 賢者メリースライムへの接続、確信度（安定性）の定義、failure-driven rewrite の診断（失敗局面の分類）。
- 仕様不足: 公式設定の実行と実測（計算量が大きく、この作業では未実行。依存先の番号は無い。結果は仮の値の表へ追記する）。
- 仕様不足: 定数最適化の格子探索・CMA-ES（係数の山登りは達成済み。手法の選択と評価の条件を決める必要がある）。
- 仕様不足: 別の式の生成器、cross-game adapter、継続的な進化（本文に依存先の番号が無い）。

## 仮の値（#319）

| 値 | 既定 | 根拠と版 |
| --- | --- | --- |
| `kValueLimit`（式の飽和上限） | 2^40 | 積の桁あふれを避ける上限。#319 |
| `kRatioScale`（比率の尺度） | 1000 | 千分率。#319 |
| `kMaxLoopCount`（有界ループの上限） | 16 | 予算に数えても小さい値。#319 |
| `kMaxConstant`（定数の絶対値） | 100000 | 検査用の上限。#319 |
| `DslLimits::max_depth` `max_ops` | 8・512 | 木の深さと費用の上限。#319 |
| `kEndgameNonKingPieceLimit`（終盤判定） | 12 | 盤上の玉以外の駒数の閾値。#319 |
| `kProgramScoreLimit`（評価値の上限） | 500000 | 詰みの点（1000000）と区別する半分。#319 |
| `kRandomConstantLimit` `kCoefficientStep` | 64・8 | 生成と係数変異の幅。#319 |
| `MatchConfig`（開始局面4、手数6、手数上限160、深さ2、ノード2000、種1） | 上記 | 対局の条件。公式の実測後に版を上げる。#319 |
| `OptimizerConfig`（集団8、世代3、エリート2、選択2、殿堂4、種1） | 上記 | 進化の条件。公式の実測後に版を上げる。#319 |
| 公式実行の設定（`kadoka_fushigi_tane_search`、集団16、世代10、種319、検査の種3190319） | 上記 | 公式実行の既定。実測後に版を上げる。#319 |

## 検証

- `cmake -S . -B <build> -DBUILD_TESTING=ON` の後、`cmake --build <build> --target kadoka_evaluation_program_test kadoka_fushigi_tane_search` が警告なしで通る。
- `ctest -R kadoka_evaluation_program_test`: 通過（検査 397 件）。
- `python3 tools/check_json_comments.py --files <変更ファイル>`: 件数 150、無効 0。
- `python3 tools/check_shortcuts.py`: 成功。
- 公式実行（`kadoka_fushigi_tane_search`）は未実行。対局を多数回指すため計算量が大きい。実測は別の作業で行い、結果は本書の仮の値の表に追記する。

## 判断記録

- engine の変更はしない。玉取りの局面で相手側の合法手を生成すると `Position::after_move` が例外を投げる。設計に例外の仕様が無いため、特徴量 `legal_moves` の相手側は疑似合法手で近似する（`MobilityTerm` と同じ近似）。engine の仕様の是非は engine 側の設計で決める。
- 既存の参照ブランチの実装は読むだけにし、取り込まない。main の最新から新規に実装した。
- 生成された式を任意に実行しない。式は検査を通したものだけを評価する。
- 対局の終局: 詰みは相手の勝ち。`NoLegalMoves`（勝者なし）は engine の方針に合わせて引き分け（0.5）にする。探索が手を返さない場合だけ、手番側の負けとする。
