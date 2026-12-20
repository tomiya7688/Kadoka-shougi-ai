# 名前なし手法単体AI（Reference AI）の個別設計

- 状態: 現行
- 最終確認日: 2026-12-18

## 要約

Issue #474〜#489 の16件は、標準手法（Beam Search、EXP3 など）を比較の基準として単独で動かす名前なしAIです。この文書は、各 AI の目的・着手と学習の設計・比較と完了条件を、Issue 本文から転記して一覧にします。各 AI の欠落リストは、実装の担当が作る前に書いて、主担当が承認欄に日付を書きます。承認されるまで実装しません。

親の台帳は [名前なし手法単体AIの構築キュー](PURE_TECHNIQUE_AI_QUEUE.md) です。全体の規則は [AI構築キュー](AI_BUILD_QUEUE.md) に従います。

## 対象一覧

| Issue                                                             | 識別子                         | 名前（提案）                         | 承認   |
| ----------------------------------------------------------------- | --------------------------- | ------------------------------ | ---- |
| [#474](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/474) | `pure_beam_search`          | Tomiya beam search AI          | 未承認  |
| [#475](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/475) | `pure_flat_monte_carlo`     | Tomiya flat monte carlo AI     | 未承認  |
| [#476](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/476) | `pure_decision_tree`        | Tomiya decision tree AI        | 未承認  |
| [#477](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/477) | `pure_random_forest`        | Tomiya random forest AI        | 未承認  |
| [#478](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/478) | `pure_gradient_boosting`    | Tomiya gradient boosting AI    | 未承認  |
| [#479](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/479) | `pure_svm`                  | Tomiya svm AI                  | 未承認  |
| [#480](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/480) | `pure_knn`                  | Tomiya knn AI                  | 未承認  |
| [#481](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/481) | `pure_naive_bayes`          | Tomiya naive bayes AI          | 未承認  |
| [#482](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/482) | `pure_best_first_search`    | Tomiya best first search AI    | 未承認  |
| [#483](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/483) | `pure_ssstar`               | Tomiya ssstar AI               | 未承認  |
| [#484](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/484) | `pure_simulated_annealing`  | Tomiya simulated annealing AI  | 未承認  |
| [#485](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/485) | `pure_tabu_search`          | Tomiya tabu search AI          | 未承認  |
| [#486](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/486) | `pure_cma_es`               | Tomiya cma es AI               | 承認済み |
| [#487](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/487) | `pure_cross_entropy_method` | Tomiya cross entropy method AI | 未承認  |
| [#488](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/488) | `pure_thompson_sampling`    | Tomiya thompson sampling AI    | 未承認  |
| [#489](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/489) | `pure_exp3`                 | Tomiya exp3 AI                 | 未承認  |

## pure_beam_search（#474）

### 目的

#473 の標準手法比較枠。Beam Search自体の性能を検証し、キャラクター名は付けない。関連 #210。

### 着手・学習設計（Issue 本文の転記）

各深さで評価上位B局面のみ保持し、相手層は相手側評価で選別。根の候補別に探索を保持しminimax backup。幅Bと深さを予算内で調整。
終局・合法性は共通Core。探索中断時は最後に評価完了した合法手を返す。学習型は対局中checkpoint固定、自己生成・外部棋譜を分離し、対局単位でtrain/heldoutを分割する。探索専用方式は学習不要。

### 比較・完了条件（Issue 本文の転記）

同一特徴・データ・時間予算の標準評価器および同系統baselineと比較し、勝率、悪手率、p95着手時間、メモリ、手法固有の探索数または予測誤差を記録。固定seed再現、合法手違反ゼロ、Registry ID pure_beam_search、リーグ登録・対局試験を完了条件とする。既存の同等個体が判明した場合は統合し重複登録しない。

### 欠落リスト（担当が実装前に書く）

- なし（主担当の決定: 名前なし純粋手法AIは、その手法だけを純粋に使う。手法以外の着手・学習設計や比較・完了条件を Issue に追記する必要はない。比較は #473 の共通枠に従う）

### 承認

- 承認日: 未承認

## pure_flat_monte_carlo（#475）

### 目的

#473 の標準手法比較枠。Flat Monte Carlo自体の性能を検証し、キャラクター名は付けない。関連 #210。

### 着手・学習設計（Issue 本文の転記）

合法根手に均等試行を割り当て、固定rollout方策で終局または上限まで進め、平均結果最大の手を選ぶ。木の再利用なし。
終局・合法性は共通Core。探索中断時は最後に評価完了した合法手を返す。学習型は対局中checkpoint固定、自己生成・外部棋譜を分離し、対局単位でtrain/heldoutを分割する。探索専用方式は学習不要。

### 比較・完了条件（Issue 本文の転記）

同一特徴・データ・時間予算の標準評価器および同系統baselineと比較し、勝率、悪手率、p95着手時間、メモリ、手法固有の探索数または予測誤差を記録。固定seed再現、合法手違反ゼロ、Registry ID pure_flat_monte_carlo、リーグ登録・対局試験を完了条件とする。既存の同等個体が判明した場合は統合し重複登録しない。

### 欠落リスト（担当が実装前に書く）

- なし（主担当の決定: 名前なし純粋手法AIは、その手法だけを純粋に使う。手法以外の着手・学習設計や比較・完了条件を Issue に追記する必要はない。比較は #473 の共通枠に従う）

### 承認

- 承認日: 未承認

## pure_decision_tree（#476）

### 目的

#473 の標準手法比較枠。決定木自体の性能を検証し、キャラクター名は付けない。関連 #205。

### 着手・学習設計（Issue 本文の転記）

盤面・持駒・手番の固定特徴から勝敗期待値を回帰木で学習し、合法後継を評価。深さ・葉最小件数を検証データで選ぶ。
終局・合法性は共通Core。探索中断時は最後に評価完了した合法手を返す。学習型は対局中checkpoint固定、自己生成・外部棋譜を分離し、対局単位でtrain/heldoutを分割する。探索専用方式は学習不要。

### 比較・完了条件（Issue 本文の転記）

同一特徴・データ・時間予算の標準評価器および同系統baselineと比較し、勝率、悪手率、p95着手時間、メモリ、手法固有の探索数または予測誤差を記録。固定seed再現、合法手違反ゼロ、Registry ID pure_decision_tree、リーグ登録・対局試験を完了条件とする。既存の同等個体が判明した場合は統合し重複登録しない。

### 欠落リスト（担当が実装前に書く）

- なし（主担当の決定: 名前なし純粋手法AIは、その手法だけを純粋に使う。手法以外の着手・学習設計や比較・完了条件を Issue に追記する必要はない。比較は #473 の共通枠に従う）

### 承認

- 承認日: 未承認

## pure_random_forest（#477）

### 目的

#473 の標準手法比較枠。Random Forest自体の性能を検証し、キャラクター名は付けない。関連 #205。

### 着手・学習設計（Issue 本文の転記）

bootstrap標本と特徴部分抽出で回帰木を学習し、平均valueで合法後継を選ぶ。単木と同じ特徴・データで比較。
終局・合法性は共通Core。探索中断時は最後に評価完了した合法手を返す。学習型は対局中checkpoint固定、自己生成・外部棋譜を分離し、対局単位でtrain/heldoutを分割する。探索専用方式は学習不要。

### 比較・完了条件（Issue 本文の転記）

同一特徴・データ・時間予算の標準評価器および同系統baselineと比較し、勝率、悪手率、p95着手時間、メモリ、手法固有の探索数または予測誤差を記録。固定seed再現、合法手違反ゼロ、Registry ID pure_random_forest、リーグ登録・対局試験を完了条件とする。既存の同等個体が判明した場合は統合し重複登録しない。

### 欠落リスト（担当が実装前に書く）

- なし（主担当の決定: 名前なし純粋手法AIは、その手法だけを純粋に使う。手法以外の着手・学習設計や比較・完了条件を Issue に追記する必要はない。比較は #473 の共通枠に従う）

### 承認

- 承認日: 未承認

## pure_gradient_boosting（#478）

### 目的

#473 の標準手法比較枠。Gradient Boosting自体の性能を検証し、キャラクター名は付けない。関連 #227。

### 着手・学習設計（Issue 本文の転記）

固定特徴のvalue残差を逐次木で学習し、加算予測で合法後継を選ぶ。早期停止と木数を管理。LightGBM等はpreset。
終局・合法性は共通Core。探索中断時は最後に評価完了した合法手を返す。学習型は対局中checkpoint固定、自己生成・外部棋譜を分離し、対局単位でtrain/heldoutを分割する。探索専用方式は学習不要。

### 比較・完了条件（Issue 本文の転記）

同一特徴・データ・時間予算の標準評価器および同系統baselineと比較し、勝率、悪手率、p95着手時間、メモリ、手法固有の探索数または予測誤差を記録。固定seed再現、合法手違反ゼロ、Registry ID pure_gradient_boosting、リーグ登録・対局試験を完了条件とする。既存の同等個体が判明した場合は統合し重複登録しない。

### 欠落リスト（担当が実装前に書く）

- なし（主担当の決定: 名前なし純粋手法AIは、その手法だけを純粋に使う。手法以外の着手・学習設計や比較・完了条件を Issue に追記する必要はない。比較は #473 の共通枠に従う）

### 承認

- 承認日: 未承認

## pure_svm（#479）

### 目的

#473 の標準手法比較枠。SVM自体の性能を検証し、キャラクター名は付けない。関連 #205。

### 着手・学習設計（Issue 本文の転記）

固定盤面特徴で勝敗分類またはSVRを学習。手番視点を統一し合法後継を評価。線形・kernelはpreset、推論コストも測る。
終局・合法性は共通Core。探索中断時は最後に評価完了した合法手を返す。学習型は対局中checkpoint固定、自己生成・外部棋譜を分離し、対局単位でtrain/heldoutを分割する。探索専用方式は学習不要。

### 比較・完了条件（Issue 本文の転記）

同一特徴・データ・時間予算の標準評価器および同系統baselineと比較し、勝率、悪手率、p95着手時間、メモリ、手法固有の探索数または予測誤差を記録。固定seed再現、合法手違反ゼロ、Registry ID pure_svm、リーグ登録・対局試験を完了条件とする。既存の同等個体が判明した場合は統合し重複登録しない。

### 欠落リスト（担当が実装前に書く）

- なし（主担当の決定: 名前なし純粋手法AIは、その手法だけを純粋に使う。手法以外の着手・学習設計や比較・完了条件を Issue に追記する必要はない。比較は #473 の共通枠に従う）

### 承認

- 承認日: 未承認

## pure_knn（#480）

### 目的

#473 の標準手法比較枠。k近傍法自体の性能を検証し、キャラクター名は付けない。関連 #268。

### 着手・学習設計（Issue 本文の転記）

固定特徴距離で訓練局面の近傍を検索し、距離重み付き結果平均で合法後継を評価。未知局面のfallbackを定義。
終局・合法性は共通Core。探索中断時は最後に評価完了した合法手を返す。学習型は対局中checkpoint固定、自己生成・外部棋譜を分離し、対局単位でtrain/heldoutを分割する。探索専用方式は学習不要。

### 比較・完了条件（Issue 本文の転記）

同一特徴・データ・時間予算の標準評価器および同系統baselineと比較し、勝率、悪手率、p95着手時間、メモリ、手法固有の探索数または予測誤差を記録。固定seed再現、合法手違反ゼロ、Registry ID pure_knn、リーグ登録・対局試験を完了条件とする。既存の同等個体が判明した場合は統合し重複登録しない。

### 欠落リスト（担当が実装前に書く）

- なし（主担当の決定: 名前なし純粋手法AIは、その手法だけを純粋に使う。手法以外の着手・学習設計や比較・完了条件を Issue に追記する必要はない。比較は #473 の共通枠に従う）

### 承認

- 承認日: 未承認

## pure_naive_bayes（#481）

### 目的

#473 の標準手法比較枠。Naive Bayes自体の性能を検証し、キャラクター名は付けない。関連 #205。

### 着手・学習設計（Issue 本文の転記）

離散化盤面特徴の条件付き頻度を平滑化し勝敗事後確率を計算。合法後継を評価し、特徴独立仮定の限界を測る。
終局・合法性は共通Core。探索中断時は最後に評価完了した合法手を返す。学習型は対局中checkpoint固定、自己生成・外部棋譜を分離し、対局単位でtrain/heldoutを分割する。探索専用方式は学習不要。

### 比較・完了条件（Issue 本文の転記）

同一特徴・データ・時間予算の標準評価器および同系統baselineと比較し、勝率、悪手率、p95着手時間、メモリ、手法固有の探索数または予測誤差を記録。固定seed再現、合法手違反ゼロ、Registry ID pure_naive_bayes、リーグ登録・対局試験を完了条件とする。既存の同等個体が判明した場合は統合し重複登録しない。

### 欠落リスト（担当が実装前に書く）

- なし（主担当の決定: 名前なし純粋手法AIは、その手法だけを純粋に使う。手法以外の着手・学習設計や比較・完了条件を Issue に追記する必要はない。比較は #473 の共通枠に従う）

### 承認

- 承認日: 未承認

## pure_best_first_search（#482）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。

### 着手・学習設計（Issue 本文の転記）

（Issue 本文に節なし）

### 比較・完了条件（Issue 本文の転記）

（Issue 本文に節なし）

### 欠落リスト（担当が実装前に書く）

- 着手・学習設計の節が Issue に無い。Issue への追記を主担当が依頼する
- 比較・完了条件の節が Issue に無い。Issue への追記を主担当が依頼する

### 承認

- 承認日: 未承認

## pure_ssstar（#483）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。

### 着手・学習設計（Issue 本文の転記）

（Issue 本文に節なし）

### 比較・完了条件（Issue 本文の転記）

（Issue 本文に節なし）

### 欠落リスト（担当が実装前に書く）

- 着手・学習設計の節が Issue に無い。Issue への追記を主担当が依頼する
- 比較・完了条件の節が Issue に無い。Issue への追記を主担当が依頼する

### 承認

- 承認日: 未承認

## pure_simulated_annealing（#484）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。

### 着手・学習設計（Issue 本文の転記）

（Issue 本文に節なし）

### 比較・完了条件（Issue 本文の転記）

（Issue 本文に節なし）

### 欠落リスト（担当が実装前に書く）

- 着手・学習設計の節が Issue に無い。Issue への追記を主担当が依頼する
- 比較・完了条件の節が Issue に無い。Issue への追記を主担当が依頼する

### 承認

- 承認日: 未承認

## pure_tabu_search（#485）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。

### 着手・学習設計（Issue 本文の転記）

（Issue 本文に節なし）

### 比較・完了条件（Issue 本文の転記）

（Issue 本文に節なし）

### 欠落リスト（担当が実装前に書く）

- 着手・学習設計の節が Issue に無い。Issue への追記を主担当が依頼する
- 比較・完了条件の節が Issue に無い。Issue への追記を主担当が依頼する

### 承認

- 承認日: 未承認

## pure_cma_es（#486）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。

### 着手・学習設計（Issue 本文の転記）

固定評価特徴の連続重みを共分散適応分布で最適化。対局スコアを目的に固定相手・先後ペアで評価し、学習後の標準探索器をリーグ投入。共通Coreの合法手・終局・履歴を使用。時間上限で最後の合法候補を返す。乱数seed、予算、設定を記録。学習型は対局中固定checkpoint。初期meanは基準重み、σ=.1、λ=4+floor(3ln d)。推論は固定alpha-beta。

### 比較・完了条件（Issue 本文の転記）

同一時間・評価器・データ条件で標準探索または最適化baselineと比較。勝率、悪手率、計算量、p95時間、再現性、手法固有の収束を記録。合法性違反ゼロ、Registry ID pure_cma_es、対局試験を完了条件とする。

### 実装状況（Issue #486）

要約: 標準CMA-ESの最適化器、固定重みの探索器、対局スコアによる学習、heldout昇格、同一予算のbaseline比較、リーグ登録と対局ログ、中断口、schema・version記録まで実装済みです。固定重みの仮の値は #486 です。

#### 構成

- `tools/pure_cma_es/include/kadoka/pure_cma_es/cma_es.hpp`: 標準CMA-ES（外部ライブラリを使わない自前実装。固有分解は Jacobi 法）。λ=4+floor(3ln d)、μ=floor(λ/2)、初期平均・σ=0.1・seed。平均・共分散・σ・経路・乱数・世代のチェックポイント（版1）と復元。
- `cma_engine.hpp`: 素材差・玉安全差の2特徴の線形評価と `PureCmaEsEngine`（Registry ID `pure_cma_es`）。初期重みは1の仮の値（#486）。
- `cma_training.hpp`: 学習・昇格・比較・リーグ。CMake ターゲットは `kadoka_shogi_pure_cma_es_training`。
- 試験: `tests/pure_cma_es_test.cpp`（CTest 名 `pure_cma_es_test`）。

#### 対局スコアによる評価と学習ループ

- 固定相手は素材評価だけの固定αβ（`alpha_beta_material`）です。候補と同じ予算（深さ・ノード・任意の時間・最大手数）で指します。
- 候補1つは先後ペアで評価します。ペアごとに同じ開始局面（seedから作る無作為な数手）を、候補が先手・後手の順に指します。スコアは勝1・分0.5・負0の平均で、CMA-ESの評価値（大きいほど良い）に使います。
- 評価ごとの seed は `derive_seed(基準seed, 領域, 世代)` です。同じ世代の全候補は同じ seed（同じ開始局面）で評価し、世代が進むと別の開始局面になります。
- `train` は ask・評価・tell を世代数だけ繰り返し、最終の平均を対局中に固定する重みとします。チェックポイントから続きを学習でき、1世代＋再開は2世代と同じ結果になります（試験済み）。

#### heldout による昇格判定

- seed の領域を学習（`kTrainingSeedDomain`）と分けた heldout（`kHeldoutSeedDomain`）で、候補と基準重みを同じ開始局面で固定相手に指させます。
- 候補に不正な手があれば昇格しません（`illegal_output`）。無ければ「候補スコア > 基準スコア + margin」で昇格します（`promoted` / `not_better`）。既定の margin は0（同点は昇格しない）です。

#### 同一予算の baseline 比較

- 学習後の探索器と基準重み（全て1）の探索器を、同じ予算・同じ開始局面・先後ペアで直接対戦させます（`compare_with_baseline`）。
- 勝率は直接対戦の勝1・分0.5・負0の平均です。悪手率は、固定の素材評価αβ（既定の深さ2）で見て、指した手の値が最善より 300cp 以上低い手の割合です（閾値と深さは `ComparisonConfig`）。p95時間は探索1回ごとの時間の最近順位法のp95、計算量は探索ノード数の合計です。
- 時間以外の指標（勝敗・悪手・ノード数）は同じ設定で再現します（試験済み）。手法固有の収束は `GenerationRecord`（世代ごとの最良・平均スコア、σ、平均）で記録します。

#### 同一時間の比較（Issue の「同一時間」条件）

- 定義: 学習後の `pure_cma_es` と、固定の素材評価αβ（`alpha_beta_material`）に、1手あたり同じ `time_limit_ms` を与えて直接対戦させます（`compare_with_alpha_beta_equal_time`）。同じ開始局面・先後ペア・最大手数を使います。深さとノードの上限は、時間より先に効かない大きさにします（時間だけが探索を止める）。
- 計測: 各手の探索時間を実時間（steady_clock）で測り、p95（最近順位法）と平均を出します。勝率は勝1・分0.5・負0の平均、悪手率は上記と同じ固定の素材αβ（深さ2、300cp）で判定します。計算量は探索ノード数の合計で、同じ時間でどれだけ探索できたか（速度差）の指標になります。
- 前節の「同一予算（深さ・ノード）」比較は、再現性を見る補助として残します。時間で止まる比較は実行環境で結果が揺れるため、再現性の確認は同一ノード比較で行い、同一時間比較は勝率・悪手率・p95時間の記録に使います。時間予算が無い設定は拒否します。
- 試験: `equal_time_comparison`（1手20ms、4局。不正手ゼロ・指標の整合・p95が予算近傍に収まること・時間予算なしの拒否）。時間の既定値は暫定で #486 です。

#### リーグ登録と対局ログ

- 登録先は `kadoka::best::ParticipantRegistry`（`tools/kadoka_best`）です。個体は種別 `experimental`・family `pure_cma_es`・層 `full`・model_id `pure_cma_es.trained` で、IDは重み・特徴schema・設定version・予算・学習記録から再現できる SHA-256 です。基準重みは `pure_cma_es.reference`、固定相手は種別 `classical` の `alpha-beta.material` として同じ Registry に入れます。
- 対局計画は `kadoka::league::create_schedule`（`tools/ai_league`）で作り、各局を headless 対局で指します（`run_league`）。ログは `kadoka.pure_cma_es.game_log.v1`（tab区切り: 対局ID・先手ID・後手ID・seed・結果・終局理由・手数・先後の不正手数）で、同じ設定なら同じ内容です。
- Registry の登録表: 既存コードを確認した結果、Registry はメモリ上の `ParticipantRegistry` と保存形式 `kadoka.participant_registry.v1`（`serialize_registry`）だけで、リポジトリにコミットされた登録表のファイルはありません。参加者の一覧は `doc/development/FIRST_LEAGUE_ROSTER.md` に `pure_cma_es` が載っており、追記の必要はありません。実行時の登録は `run_league` が行い、保存形式は `LeagueRun::registry_text` に出ます。

#### 中断口と終局の扱い

- `PureCmaEsEngine` は深さ1から順に反復深化し、各反復の前と評価の前に中断要求（`request_cancel`）・ノード・時間を確認します。中断・ノード・時間のいずれでも完了済みの深さの手（無ければ合法手の先頭）を返し、`info` に `pure_cma_es stop=depth|nodes|time|cancel|no_legal_moves` を書きます。反復深化はαβ探索本体を変えずに中断口を作るためで、浅い深さの探索を繰り返す分だけノードを使います（設定 version 2）。
- 終局・千日手・連続王手は Core の判定に従います。玉だけの局面・飛車の王手が続きうる局面で、不正な手が出ないこと、千日手・連続王手の終局が Core の `adjudicate_repetition` と一致することを試験しています。

#### 特徴 schema・設定 version の記録

- 特徴 schema は `pure_cma_es.features.v1`（`material_diff`, `king_safety_diff`）、探索設定の version は 2、チェックポイントの版は 1 です。`TrainingRecord` に seed・世代数・λ・σ0・ペア数・予算・重みと一緒に入れ、`serialize_training_record`（`kadoka.pure_cma_es.record.v1`）で保存します。リーグ個体の ID にも含まれます。

#### 未実装

- なし（Issue #486 の項目は全て実装済み）。Issue の「原典の厳密な再現と区別する」に従い、評価特徴・開始局面・悪手判定は本設計の提案で、原典の再現ではありません。

### 承認

- 承認日: 2026-12-19（主担当承認。理由: ユーザーの「設計にあるものは全部作る」指示）

## pure_cross_entropy_method（#487）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。

### 着手・学習設計（Issue 本文の転記）

（Issue 本文に節なし）

### 比較・完了条件（Issue 本文の転記）

（Issue 本文に節なし）

### 欠落リスト（担当が実装前に書く）

- 着手・学習設計の節が Issue に無い。Issue への追記を主担当が依頼する
- 比較・完了条件の節が Issue に無い。Issue への追記を主担当が依頼する

### 承認

- 承認日: 未承認

## pure_thompson_sampling（#488）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。

### 着手・学習設計（Issue 本文の転記）

（Issue 本文に節なし）

### 比較・完了条件（Issue 本文の転記）

（Issue 本文に節なし）

### 欠落リスト（担当が実装前に書く）

- 着手・学習設計の節が Issue に無い。Issue への追記を主担当が依頼する
- 比較・完了条件の節が Issue に無い。Issue への追記を主担当が依頼する

### 承認

- 承認日: 未承認

## pure_exp3（#489）

### 目的

#473 標準・独立手法の比較個体。名前なし。既存同等設計が判明すれば統合する。

### 着手・学習設計（Issue 本文の転記）

（Issue 本文に節なし）

### 比較・完了条件（Issue 本文の転記）

（Issue 本文に節なし）

### 欠落リスト（担当が実装前に書く）

- 着手・学習設計の節が Issue に無い。Issue への追記を主担当が依頼する
- 比較・完了条件の節が Issue に無い。Issue への追記を主担当が依頼する

### 承認

- 承認日: 未承認
