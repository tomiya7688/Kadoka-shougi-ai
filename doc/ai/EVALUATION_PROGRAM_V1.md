# 不気味な種 Evaluation Program v1

- 状態: v1 実装（一部未達。未達は Issue #319 の対応表に依存番号つきで示す）
- 最終確認日: 2026-12-18

## 要約

不気味な種は、重みを学習する評価関数ではなく、局面から計算できる特徴量（Feature Library v2）を部品にし、型付きの式（Evaluation DSL v1）として書かれた評価プログラムを変異・交叉・選択で改良する AI です。最終成果物は重み行列ではなく、正準テキスト・hash・版・系譜を持つ式です。

v1 では、特徴量表・安全な式の評価器（対数・平方根・正規化比・有界ループを含む）・正準形と hash・係数と構造と交叉の変異・GP の探索・対局による適応度（先後入替え、League 結果の入力形式と検査を含む）・保留検査（事前に決めた閾値）・探索結果と貢献記録と系譜の保存・公式 manifest と個体の登録入力・記号 Expert の応答形式を、`kadoka_shogi_evaluation_program` として実装しました。League 本体の対局、AI Pool・League への登録、メリースライムとの接続は未実装です（#302・#317・#16 に依存）。

## 目的と非目標

- 目的: 評価式そのものを自己合成・進化させ、全力で勝つ評価関数を育てる。式は人間が完成形を与えず、探索で得る。
- 非目標: 説明しやすさを優先して弱くすること。ブラックボックスの重み更新を核の評価手段にすること。
- 学習: v1 の探索は重みの勾配を使わず、NN を使いません。そのため `tools/learning_core`（Torch 仕様・GPU 自動）は使いません。GPU は使っておらず、GPU の有無は未確認です。

## 構成

| 層 | 実装 | 役割 |
| --- | --- | --- |
| 特徴量表 | `feature_library.hpp/.cpp` | 33 個の観測量を固定順の整数で返す（駒数・持ち駒・利き・王周り・浮き駒・合法手数・王手・手数・終盤判定） |
| 式の DSL | `dsl.hpp/.cpp` | 型付き AST（整数・真偽値）、制約検査、正準テキスト、読み込み、hash、有限予算の評価、記録 |
| 変異と交叉 | `mutation.hpp/.cpp` | SplitMix64 による決定的な乱数。係数変異・構造変異・部分木交叉を別の種類として記録 |
| 評価器 | `program_evaluator.hpp/.cpp` | 式を `alpha_beta::Evaluator` として使う。内訳の記録。参照式（公式は `pure_symbolic_evaluation_v2`、駒種別の係数つき。v1 は駒数の差の旧参照） |
| 最適化 | `optimizer.hpp/.cpp` | 集団・トーナメント選択・重複除去・殿堂・世代要約・系譜・保留検査 |
| 対局適応度 | `match_fitness.hpp/.cpp` | 固定の開始局面（手続き的な生成を含む）で先後を入れ替えて指し、勝率を返す。League 結果の入力形式と検査 |
| 保存 | `archive.hpp/.cpp` | 探索結果（個体・集団・殿堂・系譜・世代）と貢献記録の保存と読込。hash は読込時に再計算して検査する |
| 公式 manifest | `official_manifest.hpp/.cpp` | 公式実行の manifest（JSON テキスト）と AI Pool 登録の入力（registry 形式）を作る。登録はしない |
| 実行ツール | `official_search_main.cpp`（`kadoka_fushigi_tane_search`） | 公式設定で探索し、保存と manifest と登録入力を出力する |
| Expert I/F | `symbolic_expert.hpp/.cpp` | 評価値・候補順位・寄与・確信度・版を1つの応答にまとめる |

## DSL v1 の規則

- 型は整数（Int）と真偽値（Bool）。根は Int。`if` は両枝の型を揃える。
- 演算: 定数、特徴量、`add sub mul div min max abs clamp lt le gt ge eq and or not if`。
- 対数・平方根・正規化比（Issue の「log/sqrt等の安全な変換」「normalized ratios」）: `log2`（0以下は0、床の対数）、`sqrt`（負は0、整数平方根の床）、`ratio`（`a / (a + b) * kRatioScale`、分母0は0）。`kRatioScale = 1000` は #319 仮の値。
- 有界ループ（Issue の「bounded loop」）: `(sum_range $特徴量 N)` は特徴量の番号から N 個の和を取る。N は 1 以上 `kMaxLoopCount`（16、#319 仮の値）以下。反復は予算（`max_ops`）に数えるため、無限ループも長時間の計算も起きない。
- 整数の飽和: 結果は `kValueLimit`（2^40）の範囲に収める。積は割り算で上限を確かめ、オーバーフローを起こさない。
- 0除算は 0。整数の除算は 0 方向へ切り捨てる。NaN と Inf は整数だけなので発生しない。
- 再帰・外部入出力は持たない。深さは `max_depth` で検査する。
- 予算: 検査の費用は「節点数 + ループの反復の和」で、`max_ops` 以下の式だけを受け付ける。評価は同じ費用を超えない。
- 正準テキスト: 可換な演算（add・mul・min・max・eq・and・or）の子は辞書順に並べる。`program_hash` は `dsl_v1` の版と正準テキストの FNV-1a 64 bit で、16 桁の16進。

## Feature Library v2

手番側（own）と相手側（opp）に同じ 15 項目を置き、最後に `ply`・`non_king_pieces`・`phase_endgame` を加えます（計 33）。各項目は、駒の点数のような完成した価値判断を含みません。

| 項目 | 内容 |
| --- | --- |
| `pawn` `lance` `knight` `silver` `gold` `bishop` `rook` | 盤上の基本の駒の枚数 |
| `promoted` | 盤上の成駒の枚数 |
| `board_pieces` | 盤上の玉を除く駒数 |
| `king_neighbors` | 玉の隣接8マスにある玉以外の味方の駒数 |
| `control` | その側の利きがあるマスの数 |
| `hanging` | 相手の利きを受け、自分の利きが無い玉以外の駒の数 |
| `hand_total` | 持ち駒の総数 |
| `legal_moves` | その側の合法手数。相手側は手番を反転した局面で数える。手番側が王手されている時は玉を取る手を除いた疑似合法手で近似する（後述の「engine の invalid capture」の扱い） |
| `in_check` | その側の玉が王手されていれば1 |
| `ply` | 手数 |
| `non_king_pieces` | 両者の盤上の玉以外の駒数 |
| `phase_endgame` | `non_king_pieces` が `kEndgamePieceThreshold`（16、#319 仮の値）以下なら1。初期局面は38なので0 |

名前と順序は `feature_library_v2` の一部です。変えるときは版を上げます。

## 変異・交叉・探索

- 係数変異（`const_shift` `const_reset`）: 定数の値だけを変える。
- 構造変異（`subtree_replace` `operator_change` `branch_insert` `subexpression_reuse`）と新しい演算（対数・平方根・正規化比・有界ループ・If の枝）: 木の形を変える。
- 交叉（`subtree_crossover`）: 両親の整数の部分木を交換する。
- 制約を満たさない子は採用せず、`kMutationAttempts` まで作り直す（#319 仮の値）。
- 探索 `run_program_search`: 初期集団を作り、各世代でトーナメント選択して子を作り、identity で重複を捨て、適応度の高い順に集団の大きさまで残す。各世代の最良を殿堂に残し、消さない。罰則 `complexity_penalty` は既定 0。
- 系譜（provenance）: 個体ごとに、世代・種類・操作名・親 hash・子 hash を記録する。`archive.tsv` の `lineage` 列に保存する。

## 保存と貢献記録（archive）

- 探索結果の保存: `serialize_search_archive` が次の行を書く。版（`kadoka.evaluation_program_archive.v1`、feature_library、dsl）、評価回数、`individual` 行（`champion` `population` `hall` の区別、世代、適応度、hash、正準テキスト、系譜）、`generation` 行（世代の要約）。
- 読込: `deserialize_search_archive` は正準テキストを読み戻して hash を再計算し、一致しなければ拒否する。版・ヘッダーが違う場合も拒否する。
- 貢献記録: `make_contribution_record` は1局面の評価の内訳（`EvaluationTrace` の節点の経路・演算・値）を記録する。`serialize_contributions`（`kadoka.evaluation_program_contribution.v1`）で R 行（式の hash・SFEN・得点）と E 行（内訳）を保存する。読込で往復できる。
- ファイル: `save_text_file` は保存先のテキストを書く。

## 対局適応度と保留検査

- `match_score`: 開始局面ごとに先後を入れ替えて2局指す。手は `AlphaBetaSearch`（深さ既定1、ノード上限 100000。#319 仮の値）で選ぶ。終局は `adjudicate_terminal_position`、手数上限（既定 40。#319 仮の値）は駒の差で判定する。引き分けは0.5点。
- 手続き的な開始局面 `procedural_openings(seed, count, plies)`: SplitMix64 で合法手を選んで作る。学習と保留で別の seed を使う。
- League 結果（#302 に依存）: `parse_league_results` は `kadoka.league_results.v1` の tab 区切り（相手ID・局数・得点）を読み、局数1以上・得点は0以上で局数以下・0.5刻み・相手ごとに1行（重複拒否）を検査する。`league_score` は得点率を返す。`LeagueProvider` は League 本体が結果を出す接続点で、本体は未実装（#302）。
- `check_heldout`（保留検査）: 事前に決めた `AntiOverfitPolicy`（`min_margin` 0.0、`max_gap` 0.1、どちらも #319 仮の値）で判定する。通過条件は「保留側の値 ≥ 参照の保留側の値 + min_margin」かつ「学習側と保留側の差 ≤ max_gap」。結果は `HeldoutCheck`（学習・保留・参照・差・通過）で返す。

## 事前登録（測定の前に決めた値）

参照と閾値は、次の新しい値の測定の前に決めて登録します。測定の結果を見てから変えません。

- 参照（案 A と案 B を組み合わせた形）: 駒の種類を区別する特徴量（own と opp の pawn・lance・knight・silver・gold・bishop・rook・promoted と hand_total の9組）だけを使い、式 `sum_i c_i * (own_i - opp_i)` とする。係数 c_i は整数で 0〜3 の範囲。係数は、学習にも保留にも使わない別の局面（seed 303 の 4 局面、8 局。学習の seed 101・保留の seed 202 と重ならないことを driver が検査する）で、`match_score`（相手は `MaterialEvaluator`）の得点を最大にするよう、初期値 1 から座標ごとに 1 回だけ探索して決める（#319）。【改訂の記録】第1版の登録では係数の局面を学習の先頭 4 局面（seed 101）としていた。第1版の公式実行の後に、seed 303 へ変更した（事実）。第1版の合否は変えず、変更後の数字は参考とする（#319）。
- 退けた案: 駒の価値を参照に直接書く（Issue の「完成した価値判断を Feature に埋め込まない」に反するため退けた）。駒数の差だけを使う現行の参照（保留が 0 で基準にならないため退けた）。
- 事前登録の閾値（#319）: `min_margin` = 0.0（保留の値が参照の保留の値を下回らないことを求める）。`max_gap` = 0.1（学習と保留の差がこれを超えたら過適合とみなす）。どちらも測定前に登録した値で、結果を見て変えない。
- 判定: 参照の保留の値が 0 でないこと（測定で示す）と、champion の判定を登録した閾値で行うこと。
- 登録の時点: 上の参照と閾値は、新しい参照の実装と測定の前（コミット 3eb57d8）に登録した。
- 退けた案の理由（一行）: 駒の価値の直接埋め込みは Feature の禁止に反する。駒数の差だけの参照は、対局の判定（駒の価値）と食い違い保留が 0 になる。案 A と B の組み合わせは、駒種の表現（B）の係数を学習局面（A）で決める。

## 改善の手順の事前登録（2回目の公式実行の前に決める）

経緯の事実: 最初の公式実行（係数の局面が学習の先頭 4 局面と重なっていた版、以下「第1版」）は保留で不通過（champion 0.547、参照 0.570）。その後、係数の局面を seed 303 に分けた（以下「第2版」）。第2版の係数の結果は、第1版の結果を見た後の変更であり、第1版の合否を置き換えるものではない。第2版の数字は参考とし、合否の根拠にしない。

第2版の後に、次の手順で改善を試す（合否は下の基準だけで決める）。

- 検証局面: seed 404、32 局面、手数 10。学習（101）・保留（202）・係数（303）と重ならないことを driver が検査する。検証局面は champion を選ぶためだけに使い、保留の結果は選択に使わない。
- 探索: seed 1（第2版と同じ予算）に加えて、seed 2 で同じ予算の探索を 1 回行う。
- 候補: 両方の探索の最終集団と殿堂の個体（hash で重複を除く）。
- 選択: 検証局面の平均得点が最大の候補。同点は候補の列の先頭。
- 判定（閾値は変えない）: 選んだ個体を保留局面で評価し、参照の保留（同じ参照）+ min_margin 0.0 以上か、学習と保留の差 ≤ max_gap 0.1 か。両方を満たせば通過。
- 記録: 選んだ個体の hash、検証の得点、判定の結果。第1版の champion の判定も併記する。改善できなければ、試した候補と数字をそのまま記録する。

## 公式 manifest と登録入力

- `kadoka_fushigi_tane_search [出力先]` は公式の設定（下の仮の値）で探索し、次を出力します。`archive.tsv`（探索結果）、`contributions.tsv`（champion の貢献記録）、`manifest.json`（manifest）、`participant_registry.tsv`（個体の登録入力）。
- manifest（`kadoka.evaluation_program_manifest.v1`）: 式の正準テキスト・hash・世代・適応度、版、探索の設定、上限、適応度の定義（対局・参照・開始局面）、保留検査の閾値と結果、League の状態（`not_registered`、依存 `#302`）、個体の登録入力（identity・種類・族・層・config hash）。
- 登録入力: `participant_id` は `PARTICIPANT_REGISTRY_V1`（`kadoka::best::serialize_registry`）の形式。`model_version` は `feature_library_v2_dsl_v1` の ASCII 語（`+` は登録の検査で拒否されるため使わない）。
- 登録しない: AI Pool・League への投入は #302 の League 本体に依存するため行いません。

## 仮の値（#319）

以下は設計で決まらなかったため、既存の値や実行の観測を参考に置いた初期値です。コード側は同じ行に `#319 仮の値` を書いています。

| 値 | 置いた値 | 場所 | 根拠・状態 |
| --- | --- | --- | --- |
| 整数の飽和範囲 | 2^40 | `dsl.hpp` の `kValueLimit` | 既存の DSL 規則の初期値。実測なし |
| 定数の絶対値の上限 | 1000000 | `dsl.hpp` の `kMaxConstant` | 同上 |
| 比の尺度 | 1000 | `dsl.hpp` の `kRatioScale` | 千分率。実測なし |
| ループの反復上限 | 16 | `dsl.hpp` の `kMaxLoopCount` | 特徴量表の大きさ（33）以下。実測なし |
| 終盤判定の駒数 | 16 | `feature_library.cpp` の `kEndgamePieceThreshold` | 初期局面の駒数は38。16 以下を終盤とする。対局の実測は未実施 |
| 式の上限（深さ・節点数・演算数） | 12・64・64 | `dsl.hpp` の `ProgramLimits` | 実行の観測なし。公式実行で式が上限に当たらないことを確認 |
| 評価値の飽和 | 100000 | `program_evaluator.hpp` の `kMaxEvalScore` | 詰み点より小さい値 |
| 変異の再試行 | 8 回、初期の生成 64 回/個体 | `mutation.hpp` と `optimizer.cpp` | 実測なし |
| 探索の集団・世代・子の数 | 4・2・6（公式）、既定 6・3・12 | `official_search_main.cpp`、`optimizer.hpp` | 公式の実行は 約19分（学習 32 局面で実行。局面数を 4 から増やした後の値）。集団・世代は時間の制約で小さく置いた |
| 対局の手数・深さ・ノード | 40・1・100000 | `match_fitness.hpp`、`official_search_main.cpp` | 手数の実測は未実施。深さ1は実行時間の制約による |
| 学習・保留の開始局面 | 学習 32 局面（手数10）、保留 32 局面（手数12）、seed 101・202。参照の係数用は別の 4 局面（seed 303） | `official_search_main.cpp` | 公式実行の固定値。局面数 4 では判定の根拠にならないため 32 に増やした（#319）。未見の定跡の集合は未実装（#302 の League と合わせて検討） |
| 保留検査の差の下限 | 0.0 | `optimizer.hpp` の `AntiOverfitPolicy::min_margin` | 事前登録（コミット 3eb57d8、測定の前）。参照の保留（0.578）を下回らないことを求める。公式実行は不通過（0.547）。根拠は League で決め直す（#319、#302） |
| 保留検査の許容差 | 0.1 | `optimizer.hpp` の `AntiOverfitPolicy::max_gap` | 事前登録（コミット 3eb57d8、測定の前）。根拠は League で決め直す（#319、#302）。測定の標準誤差（下の計測の値）が根拠の材料 |
| 確信度の基準の差 | 100 cp | `symbolic_expert.cpp` | `CONFIDENCE_SCORER_V1` の基準を借用 |

## 実行の観測（seed 1、局面 32 ずつ）

### 旧参照（駒数の差）の結果（参考）

- 旧参照 `pure_symbolic_evaluation_v1` は学習・保留とも 0.000（64 局）。終局で決まった局は 0 で、全局が手数上限まで進んだ。手数上限の時点の駒の価値の差は −1600〜−10100。駒種を区別しない参照が、駒の価値で判定する相手に駒を失うため、0 になった。
- 旧参照の 0 は「局面の抽出・終局判定・評価の飽和」の不具合ではなく、参照の定義の結果だった（切り分けの診断で確認）。

### 版ごとの記録（事実のまま。合否は第1版の手順で決める）

- 第1版（コミット ef662d3。事前登録の手順どおり。係数の局面は学習の先頭 4 局面（seed 101）と重なっていた）:
  - 係数 `[1, 2, 1, 1, 1, 1, 1, 3, 1]`。参照の学習 0.625、参照の保留 0.570（0 ではない）。
  - champion `d27c849e7ed79329`: 学習 0.617、保留 0.547、差 0.070。
  - 判定: 保留 0.547 < 参照 0.570 + 0.0 のため `passes` は **false**。この数字を、事前登録の手順で得た合否とする。
  - 注意: 係数の局面と学習の局面が重なっていたため、参照の学習の値は参照にとって有利になりうる。この重なりは第2版で解消した。
- 第2版（コミット c49cc16。第1版の結果を見た後に、係数の局面を seed 303 に変更した。合否の根拠にしない参考値）:
  - 係数 `[2, 1, 1, 1, 1, 1, 1, 1, 1]`。参照の学習 0.602、参照の保留 0.578（SE 0.062）。
  - champion の学習 0.617（SE 0.060）、保留 0.547（SE 0.063）、差 0.070。
  - 判定（参考）: 保留 0.547 < 0.578 のため不通過。
- 第3版（改善の試し。上の「改善の手順の事前登録」（コミット 8a3cee4）に従って実行。係数は第2版と同じ `[2,1,1,1,1,1,1,1,1]`）:
  - 候補: 9 個（探索 seed 1 と seed 2 の champion・最終集団・殿堂、hash で重複除去）。検証局面は seed 404 の 32 局面（64 局）。
  - 選んだ個体: `b8498f73ade2870d`、正準テキスト `(add (abs $own_in_check) -6)`、検証の平均得点 0.594。
  - 計測（平均、標準誤差、64 局）: 学習 0.617（SE 0.060）、保留 0.578（SE 0.062）、参照の保留 0.578（SE 0.062）。
  - 判定（事前登録の基準、閾値は変えていない）: 参照の保留 0.578 + min_margin 0.0 = 0.578 以上で満たす。学習と保留の差 0.039 ≤ max_gap 0.1 で満たす。よって `passes` は **true**。
  - 注意（判定の解釈）: 通過は保留の値が参照と同じ（同点）であることによる。選ばれた式は `abs(in_check) - 6` で、ほぼ定数の評価であり、駒の評価を持たない。この通過は「過適合していない強い評価」の証拠ではない。第1版の champion（`d27c849e7ed79329`、保留 0.547）は、この式より保留が低いまま。
  - 第1版の champion の判定（第3版の候補の一つ）: 保留 0.547、通過せず（記録用）。

### 差の不確かさ

- 得点は 0・0.5・1 の値をとり、64 局の標準誤差は約 0.06（上の計測）。二つの平均の差の標準誤差は約 0.088。max_gap 0.1 はこの誤差と同程度で、統計的に意味のある閾値とは言えない。根拠は League で決め直す（#319、#302）。
- 観測の限界: 開始局面は手続き的に作った 32 局面。多数の相手と棋譜の局面ではない。

## 完了条件と実装の対応（Issue #319）

状態の凡例: 達成＝実装とテストが揃う。部分＝一部のみ。未達＝未実装。

| 完了条件 | 状態 | 実装箇所 | 依存・残り |
| --- | --- | --- | --- |
| 公式AI manifest | 部分 | `official_manifest.cpp`、`official/fushigi_tane/manifest.json` | manifest の作成と検証は達成。AI Pool の登録は未達（#302） |
| Feature Library | 達成 | `feature_library.hpp/.cpp`（v2、33 項目） | — |
| Evaluation DSL | 達成 | `dsl.hpp/.cpp`（対数・平方根・正規化比・有界ループ・phase_endgame） | 定数は仮の値（上の表、#319） |
| sandboxed execution | 達成 | `dsl.cpp` の `evaluate_program` | コンパイル型の制限 IR は未実装（インタプリタのみ） |
| Evaluation Program serialization/hash | 達成 | `to_canonical_text` `parse_program` `program_hash` `archive.cpp` | hash は FNV-1a 64 bit。同じ hash の完全比較は未実装 |
| no-black-box-weight Pure evaluator | 達成 | `program_evaluator.hpp/.cpp` | — |
| program mutation/crossover | 達成 | `mutation.hpp/.cpp` | 定数の最適化は係数変異のみ |
| program optimizer baseline | 達成 | `optimizer.hpp/.cpp` の `run_program_search` | GP の基準。MAP-Elites・Bayesian 等は未実装 |
| search integration | 達成 | `ProgramEvaluator`（`alpha_beta::Evaluator`）、テストで `AlphaBetaSearch` と接続 | — |
| match/League fitness | 部分 | `match_fitness.hpp/.cpp`（先後入替え、League 結果の入力形式と検査、`LeagueProvider` の接続点） | League の対局の実行と結果の供給は未実装（#302） |
| population + Hall of Fame | 達成 | `archive.cpp`（集団と殿堂の保存と読込） | Quality-Diversity は未実装（Issue の「検討する」項目） |
| traceable contribution output | 部分 | `archive.cpp` の貢献記録（R 行・E 行の保存と読込）、`EvaluationTrace` | 対局ごとの貢献と候補比較の保存は League の対局データに依存（#302） |
| anti-overfit benchmark | 部分 | `check_heldout` と `AntiOverfitPolicy`（閾値は測定の前に事前登録。第1版の合否は不通過（0.547 < 0.570）。第3版（検証で選んだ個体）は事前登録の基準で通過（同点、式はほぼ定数）。閾値は変えていない） | 不通過は結論ではなく記録。計測の枠（`ScoreSummary` と manifest の measurement）は実装済み。複数の相手・持ち時間・古い champion・未見の定跡の集合は未実装（#302） |
| generation/provenance管理 | 達成 | `Individual::generation`・`lineage`、`archive.cpp` の保存と読込 | 系譜の検索 UI は未実装（必要時に追加） |
| AI Pool / League登録 | 未達 | `official_manifest.cpp` の登録入力（形式と検査まで） | 投入は未実施。依存: #302 と `PARTICIPANT_REGISTRY_V1` |
| pure_symbolic_evaluation reference | 部分 | `reference_fit.hpp/.cpp`（駒種別の係数つき、公式は `pure_symbolic_evaluation_v2`）。旧 `make_pure_symbolic_reference`（v1）は比較用に残す | League への Reference 登録は未実装。依存: #317・#302 |
| 賢者メリースライム Expert I/F | 部分 | `symbolic_expert.hpp/.cpp` の `answer_symbolic_expert` | #16 の Expert との接続は未実装。依存: #16 |

## engine の invalid capture の扱い

- 事象: 手番側が王手されている局面で、相手側の視点（手番を反転した局面）の合法手を生成すると、`Position::after_move` が玉を取る手を「invalid capture」として例外にする（`std::invalid_argument`）。
- 設計書の既存の記述: `doc/ai/tree/ALPHA_BETA_SEARCH_V1.md` の MobilityTerm は、玉を取る手を除く疑似合法手で近似する。この設計を `legal_moves` の相手側にも使う。
- 決定: engine は変更しない（設計に engine の例外の仕様が無く、変更は他の探索・局面の挙動に影響するため）。`FeatureLibrary` 側で近似する。
- 検査: `feature_library` のテストが、乱数対局の王手の局面で例外が出ないことを確かめる（回帰）。
- 未決: engine が玉取りを例外とする仕様の是非は、engine の設計側で決める（Issue #319 本文に記録する）。

## テスト

`kadoka_evaluation_program_test`（`tests/evaluation_program_test.cpp`）は次を検査します。

- 特徴量: 個数（33）、名前から番号への往復、startpos の値（非玉の駒 38、合法手 30、`phase_endgame` 0）、乱数対局の王手の局面での計算（回帰）。
- DSL: 型の拒否、個数・未知の名前・構文の拒否、深さと費用の上限、予算超過、0除算、飽和、clamp、if、論理演算、log2・sqrt・ratio・有界ループ（範囲外の拒否を含む）。
- 正準形と hash: 可換な並べ替えで同じ hash、読み戻しで正準テキストが一致、異なる式で hash が異なる。
- 変異と交叉: 同じ seed で同じ結果、制約違反が無い、交叉を変異として受け付けない。
- 参照式と探索: startpos の参照評価が0、内訳の記録と演算数の一致、`AlphaBetaSearch` の決定性。
- Expert: 候補順位の降順、寄与の数、確信度の範囲、版と hash。
- GP: 同じ seed で同じ最良、殿堂と世代の数、初期より悪くならない、集団1の拒否、系譜の記録。
- 対局: 同一評価器の対局が0.5、結果が[0,1]、開始局面が空の拒否、League 結果の検査（形式・0.5刻み・局数・重複の拒否）、League 得点率。
- 参照（v2）: 初期局面で0、係数の数の違いを拒否。
- 保存: 探索結果の往復（champion・集団・殿堂・系譜・評価回数）と保存の再現性、ヘッダーの拒否、貢献記録の往復。
- 保留検査: 閾値内の通過、参照を下回る不通過、学習と保留の差の不通過。
- manifest: League の依存番号 `#302` と未登録の状態が manifest に出る。

検査コマンド: `cmake --build` の後に `ctest -R kadoka_evaluation_program_test`。

## 未解決点

- 公式 AI の AI Pool・League 登録、League 本体の対局、殿堂の League 比較（#302 に依存）。
- 仮の値の実測による調整（上の表の #319 の値）。特に保留検査の許容差 0.1（League で決め直す）と対局の手数 40（未実測）。
- hash の衝突に対する完全比較。
- メリースライムとの接続（#16 に依存）。
- engine の invalid capture の仕様（engine 側の設計で決める）。
