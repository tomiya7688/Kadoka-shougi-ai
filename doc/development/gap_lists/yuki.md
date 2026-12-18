# 欠落リスト: yuki

- 目的: 対象 AI の設計にあって未実装の項目を、完了条件ごとに一覧にします。

- 最終確認日: 2026-12-18

- AI 本体: 実装中（第5節に実装記録。第1節〜第4節は着手前の調査で、現状とは異なります）

- 読み方: 「未実装」は、実装が見つからなかったもの。「未確認」は、設計書や Issue 本文を読めなかったもの（実装の有無ではありません）。

- 状態: 未承認（承認欄は空。未確認の項目を確認してから、主担当が日付を書く）

- 位置づけ: [AI 構築キュー](../AI_BUILD_QUEUE.md) の手順3 の下書き。実装の根拠にはまだしない。

- 対象: Issue #305（親 #205、関連 #16 #302）

- 確認: origin/main `ce2282bf`（`git fetch -q origin` 後）、`gh api` REST のみ

- 子 Issue: 0 件（`sub_issues` API は空。本文にも子 Issue の記載なし。`Parent: #305` を本文に持つ Issue も検索で見つからず）

- 設計書: 専用の設計書は無い（`doc/ai_catalog/ISSUES_356-302.md` の #305 節は棚卸しのみ。「設計書: 未作成」）

- 実装: ユキムラ固有の実装・manifest・学習済みモデルは origin/main に無い

## 1. 完了条件の表（本文の 12 件）

本文の完了条件は、子 Issue が無いため、すべて #305 本文の項目として扱う。チェックは本文どおり全件 `[ ]`。

| 項目                            | Issue            | 設計書                                                                                                                                                                                                              | 実装                                                                                              | 状態          |
| ----------------------------- | ---------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------- | ----------- |
| 公式AI manifest                 | #305             | なし（#302 の設計案 `doc/ai/PRESET_CONTRACT_V1.md` は親方針のみ）                                                                                                                                                              | なし。`ai_package/include/kadoka/ai_package/preset_manifest.hpp` は汎用の Preset manifest で、ユキムラ個体ではない | 未実装         |
| 学習可能なNNUE系モデル                 | 達成               | 特徴抽出 `yuki_features.py`、教師混合・量子化・Adam（learning_core・torch、GPU 自動）の `yuki_train.py`、自己対局教師 `kadoka_yuki_cli selfplay`（探索再評価・対局結果・旧版の静的評価）、学習▶対局▶再学習の `yuki_loop.py`。周回 1 の実行で検証の平均二乗誤差 27410（設計書 §10.2、仮の結果 #305） | 第 0 世代だけ汎用 Alpha-Beta（深さ2）の初期データ。供給元は軽量リーグで、供給待ち（#305）。実戦棋力の確認はリーグ稼働後（#305）                     |             |
| incremental update            | #305、#244        | なし                                                                                                                                                                                                               | なし（make/unmake 差分更新の実装は未見つけ）                                                                    | 未実装         |
| CPU高速推論                       | 達成               | C++ の整数推論と明示的な AVX2 SIMD（実行時判定、スカラーへ戻る）。`kadoka_yuki_test` がスカラーと完全一致を検査。`evalbench`（hidden 32）: 評価 31 ns → 10 ns、差分更新 294 → 247 ns、全再計算 4.5 → 3.6 µs。Python 参照実装との一致は ctest `kadoka_yuki_feature_parity_test`   | AVX-512 版は未実装（#305）                                                                             |             |
| 実戦Alpha-Beta系探索               | #305、基盤 #16 #217 | `doc/ai/tree/ALPHA_BETA_SEARCH_V1.md`（v1。汎用 αβ 探索の仕様）                                                                                                                                                            | `tools/alpha_beta/src/alpha_beta_search.cpp`（汎用。反復深化・手の順序付け・ノード上限・deadline）。ユキムラ用の実戦個体は無し       | 部分（汎用のみ）    |
| time-aware search             | #305             | `ALPHA_BETA_SEARCH_V1.md`（時間配分は `go` 側。探索は `time_limit_ms` で止めるだけ）                                                                                                                                               | `alpha_beta_search.cpp:331` の deadline。cancel・soft budget・途中結果の返却は rg で該当なし                     | 部分          |
| checkpoint/versioning         | #305、#302        | `PRESET_CONTRACT_V1.md`（設計案）                                                                                                                                                                                     | 汎用の `tools/checkpoint_store/`、`tools/checkpoint_manager/`。ユキムラ向けの版管理は無し                         | 未実装（ユキムラ向け） |
| fixed-position benchmark      | #305             | なし                                                                                                                                                                                                               | rg（`fixed.position`）で該当なし。`tools/usi_match/` は対局基盤のみ                                            | 未実装         |
| same-compute A/B              | 達成               | `match --out-dir` と並列の `yuki_match.py` が `compute.json`・`summary.json`・`games.jsonl`・`stats.json` を書き、`yuki_stats.py` が 95% 信頼区間で判定（必要局数 386、運用 400）。ループ周回 1: 候補 225 勝 161 敗 14 分、得点率 0.58                       | 強さの判定はリーグ稼働後に行う（#305）                                                                           |             |
| AI Pool / League登録            | 部分               | 競技個体 `make_yuki_participant`、`usi` モード、`yuki_pool.py`（保存先は設計 §6）。ctest が個体 ID・USI の応答と取消を検査                                                                                                                      | 公式の学習済み重みの実登録と League での実対局は Issue #517 で実施                                                     |             |
| 賢者メリースライムExpertとして利用可能        | 部分               | Expert 境界 `YukiExpert`（`ExpertManifest`・`RootEvidence`・JSON 出力、取消・期限・終局・手なしでも例外にしない）。`kadoka_yuki_test` が検査                                                                                                      | メリースライム側の接続は Issue #518（#443）の実装                                                                |             |
| NNUE / Alpha-Beta汎用Presetとの分離 | #305、#302        | `PRESET_CONTRACT_V1.md`（設計案、実装未着手）                                                                                                                                                                               | 汎用の `tools/alpha_beta/` は存在。分離の対象となるユキムラ側が無いため検証できない                                            | 未実装         |

## 2. 本文の要求のうち、設計にあるが未実装のもの

| 要求（本文）                                                              | Issue                                         | 設計・根拠                                                                                             | 実装                                                                                                                                                                                   | 状態              |
| ------------------------------------------------------------------- | --------------------------------------------- | ------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | --------------- |
| 超短時間/通常/長時間で探索構成を切り替える                                              | #305                                          | 本文「応答時間」節のみ。設計書なし                                                                                 | なし                                                                                                                                                                                   | 未実装             |
| cancel・soft budget・途中結果の返却                                          | #305                                          | 本文「停止制御」。`ALPHA_BETA_SEARCH_V1.md` は deadline のみ                                                  | cancel 無し（`alpha_beta_search.cpp`）                                                                                                                                                   | 未実装             |
| 置換表（TT）・静止探索・PVS・Aspiration・LMR/pruning/extensions                  | #305                                          | 本文の探索要素。`ALPHA_BETA_SEARCH_V1.md` の「対象外（後の段階）」に置換表と静止探索が明記                                        | rg で該当なし                                                                                                                                                                             | 未実装             |
| 評価指標（SIMD 適性、memory footprint、latency distribution、completed depth） | #305                                          | 本文「評価対象」                                                                                          | なし                                                                                                                                                                                   | 未実装             |
| Teacher Committee / Multi-engine Relabeling を教師に使う                  | #305                                          | `doc/ai/MULTI_ENGINE_RELABELING_V1.md`、`RELABEL_BATCH_V1.md` は設計あり                                | `tools/priority_sampler/`、relabel テストあり。ユキムラの教師としての接続は無し                                                                                                                             | 部分（接続は未実装）      |
| old Yukimura checkpoints を教師にする                                     | 達成                                            | `selfplay --old-weights` が旧版の静的評価を `old_checkpoint` として出し、`yuki_loop.py` が混合（重み 1）で学習。ループ周回 1 で実行 | 混合重みの最適値はリーグ稼働後（#305）                                                                                                                                                                |                 |
| 対局結果・league rating による昇格判定                                          | #305、#428                                     | `doc/training/LEAGUE_LEARNING_*_V1.md`（#428）                                                      | 実装済み（汎用のみ: `tools/league_learning/adoption_gate.py`、`tools/kadoka_best/include/kadoka/best/champion_gate.hpp`、`tools/ai_league/include/kadoka/league/rating_store.hpp`。ユキムラ向けの接続は無し） | 読了（Issue 本文を確認） |
| AIごとの学習思想（外部棋譜の過学習防止など）                                             | 本文に記載なし（#305 の教師節では「observed move を絶対正解にしない」） | 設計書なし                                                                                             | なし                                                                                                                                                                                   | 未実装（方針の文書化のみ）   |

## 3. 本文の矛盾・未確定（Issue 番号つき）

01. **学習と整数化の方針が決まっていない（#305）**: 完了条件は「学習可能なNNUE系モデル」だが、「実装着手仕様 v2」は「整数NNUE評価」と「量子化誤差テスト」を書いている。学習は浮動小数か、学習後に量子化するかが未確定。
02. **NNUE の基準構造が決まっていない（#305）**: 「古典NNUEの固定コピーに限定しない」と書きつつ、実装フェーズ 1 は「NNUE baseline feature set」を要求する。baseline の feature 集合が未定。
03. **比較の基準語が 3 種ある（#305）**: 「同時間Elo」（改善判定）、「same-time-control勝率」（評価対象）、「same-compute A/B」（完了条件）。同一時間と同一 compute のどちらを正とするかが未確定。
04. **数値・閾値が未定（#305）**: 応答時間の境界（超短時間・通常・長時間の秒数）、NNUE サイズ、採用の閾値（「閾値は実測後に定義」）が無い。「失敗時の扱い」も本文に無い。
05. **「2倍高速で採用候補」の条件が曖昧（#305）**: 「少し精度が低くても 2 倍高速で深さが伸び」は例示であり、採用条件として数値化されていない。
06. **「未学習評価」の意味が曖昧（#305、改善判定節）**: 同一条件の未学習評価で改善を見る、とあるが、未学習とは初期重みか、学習前の前世代かが書かれていない。
07. **Meta-AI の参照先が 2 つある（#305、#16、#443）**: 本文は「#16 の Meta-AI 設計」を参照するが、現在の賢者メリースライム再設計は #443（open）。#443 の本文は「実戦expert（#305 NNUE/AB）」と書いており、Expert I/F の正本が #16 と #443 のどちらか未確定。
08. **教師の循環と上限が未定（#305、#304）**: 教師に「まだない世界」「砂漠のおてんば姫」等の他公式AIと「old Yukimura checkpoints」を含む。公式 AI 同士が互いの出力を教師にする場合の上限・循環の扱いが無い。
09. **関連 Issue の記載が不足（#305）**: 本文の Related は #16 #302 のみ。NNUE 研究の #244、改善判定で参照する #428、実装着手 v2 で使う #217 が記載されていない。
10. **子 Issue が無い（#305）**: 完了条件 12 件を分割する子 Issue が無く、各完了条件の進捗を個別に追う単位が無い。

## 4. 補足

- 本文と関連 Issue の参照: #397・#356・#358・#371・#399・#402・#416・#439・#354 などは #305 を「base 候補」「比較相手」として参照するだけで、#305 の子ではない。
- `doc/ai_catalog/ISSUES_356-302.md` の #305 節（確認日 2026-12-17）の棚卸しと、本 origin/main の検索結果は一致した。

## 5. 実装記録（担当 yuki、2026-12-18、第2版）

本節は、#305 の完了条件のうち、この担当で実装・検証した結果です。設計は `doc/ai/yuki/YUKIMURA_NNUE_V1.md` にあり、矛盾 01〜10 の決定も同書に 1 行ずつ書きました（矛盾 03・04・07 と閾値は、精度が高くなる側へ決めた仮値で、実測後に定めます。#305）。第1版は Python のみでしたが、第2版でコアの判定（`GameJudge`、commit 8fb3783）を取り込み、C++ の NNUE・差分更新・探索・Expert 境界・USI・競技個体を追加しました。

判定は 達成（検証済み）・部分・未達 の 3 値です。12 件すべてが達成になるまで「完了」とは書きません。

### 5.1 完了条件 12 件

| 項目                            | 判定          | 根拠（実装・検証）                                                                                                                                                                                                                                          | 残り                                                                                         |
| ----------------------------- | ----------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------ |
| 公式AI manifest                 | 達成          | `tools/yuki/yuki_manifest.py`（schema 2。search は `kadoka.yuki_search`、特徴集合名、expert 宣言、重みの特徴数の一致を検査）。`tests/yuki/yuki_manifest_test.py`                                                                                                              | なし                                                                                         |
| 学習可能なNNUE系モデル                 | 達成          | 特徴抽出 `yuki_features.py`、教師混合・量子化・Adam/SGD の `yuki_train.py`、教師生成 `kadoka_yuki_datagen`。12000 局面（教師は汎用 Alpha-Beta の深さ2）で学習し、保持した 1000 局面の平均二乗誤差 314207 cp^2（全て 0 と予測すると約 1.15M）。深さ3の教師の固定 100 局面で、符号一致率 0.787、平均絶対誤差 549 cp（未学習の乱数重みは 0.532、992 cp） | 教師は乱数着手の局面で駒得中心です。実戦棋力の教師データでの学習は未実施（#305）                                                 |
| incremental update            | 達成          | `kadoka_yuki_test`: 乱数対局 9528 手（打ち 1577・成り 494・取り 1779・玉 3723・全再計算 1070）で、差分更新後の累積和が全再計算と完全一致。null move 用の手番反転も一致                                                                                                                                  | なし                                                                                         |
| CPU高速推論                       | 達成（SIMD は未） | C++ の整数推論。`kadoka_yuki_cli evalbench`（hidden 16、他プロセスと同居の計測）: 差分更新 328〜473 ns、評価 13〜24 ns、全再計算 5.4〜5.9 マイクロ秒。設計の目標（1 局面の評価 1 マイクロ秒以下）を、差分更新＋評価で満たす。Python 参照実装との一致は ctest `kadoka_yuki_feature_parity_test`                                        | 明示的な SIMD は未実装（コンパイラの自動ベクトル化まで）。計測は混雑した環境で、再計測が必要（#305）                                    |
| 実戦Alpha-Beta系探索               | 達成          | `yuki_search.hpp`: 反復深化の PVS αβ、置換表、静止探索、aspiration、LMR、null move、futility、王手延長、killer/history。コアの `generate_legal_moves`・`judge_history` を使用。`kadoka_yuki_test`（1手詰め・決定性・上限・全64構成の網羅）                                                             | 探索内の千日手は近似（4 回同形・連続王手の厳密判定は `GameJudge`）。入玉宣言・持将棋の探索内評価は未対応（#305）                          |
| time-aware search             | 達成          | `SearchLimits`（soft・hard・cancel・node・depth）、帯ごとの構成、途中結果（`on_iteration`・`partial_used`・`fallback`）。取消（探索中 400 ms 未満）・hard 期限・soft 予算・開始前取消を `kadoka_yuki_test` が検査。`usi` モードの `stop` も ctest `kadoka_yuki_usi_test`                                 | 帯の境界（1 秒・10 秒）は仮値（#305）                                                                    |
| checkpoint/versioning         | 達成          | `yuki_checkpoint.py`。実際に v0（1 エポック）→ v1（6 エポック、親 v0）を登録し `verify` が OK                                                                                                                                                                             | なし                                                                                         |
| fixed-position benchmark      | 達成          | 精度は `yuki_bench.py`（`yuki_features.py fixed` で固定局面を作成）、探索は `kadoka_yuki_cli bench`（NPS・完了深さ・遅延 p50/p95・メモリ）。100 局面で hidden 16: NPS 約 33.6 万、平均完了深さ 4.13（50 ms/手）                                                                                   | なし                                                                                         |
| same-compute A/B              | 達成          | `kadoka_yuki_cli match --out-dir` が `compute.json`・`summary.json`・`games.jsonl` を書き、`yuki_same_compute.py` → `yuki_promotion.py` が判定。v1 対 v0（60 局、2000 ノード/手）: 33 勝 23 敗 4 分、基準 v0 対 v0 は 0.5、改善 0.05 で `adopt`（閾値 0.05・60 局は #305 の仮値で、統計的には弱い）   | 閾値の確定と十分な局数（#305）                                                                          |
| AI Pool / League登録            | 部分          | 競技個体 Registry へ載る個体 `make_yuki_participant`（個体 ID の再現・構成変更で ID が変わる・保存復元を `kadoka_yuki_test` が検査）、`usi` モード（League の USI 対局の入口。応答と取消を ctest が検査）、Python の登録記録 `yuki_pool.py`（保存先 `official/yuki/pool_registry.json` は設計 §6 で決定済み）                  | 公式の学習済み重みが無いため、`official/yuki/pool_registry.json` の実エントリと、League での実対局は未作成（#305、#317、#323） |
| 賢者メリースライムExpertとして利用可能        | 部分          | Expert 境界 `YukiExpert`（宣言 `ExpertManifest` と `RootEvidence`、JSON 出力、取消・期限・終局・手なしでも例外にしない）。`kadoka_yuki_test` が検査                                                                                                                                   | 呼び出し側（メリースライムの ExpertRunner・予算割当）は #443 の実装で、この担当の範囲外。実際にメリースライムから呼ぶ経路は未検証（#305、#443）      |
| NNUE / Alpha-Beta汎用Presetとの分離 | 達成          | `kadoka_yuki` は `kadoka_shogi_core` だけにリンク。`yuki_separation_test`（CMake のリンクとソースの include を検査）。汎用 Alpha-Beta は教師 `kadoka_yuki_datagen` でのみ使用                                                                                                       | なし                                                                                         |

### 5.2 本文のその他の要求

| 要求                                  | 判定  | 根拠                                                                                                                                                                          | 残り                                                                                                                                                                                                                                   |
| ----------------------------------- | --- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| 超短時間/通常/長時間で構成を切り替える                | 達成  | `tier_for_budget_ms`・`options_for_tier`（境界の検査は `kadoka_yuki_test`）                                                                                                          | 境界は仮値（#305）                                                                                                                                                                                                                          |
| LMR・枝刈り・延長を個別に A/B                  | 達成  | `yuki_search_ab.py`（同一重み・同一ノード数、400 局と 95% 信頼区間の判定、8 要素）。実行機構を `tests/yuki/yuki_search_ab_test.py` が検査                                                                      | 採否の実測はリーグ稼働後（#305）。既定は変えない                                                                                                                                                                                                           |
| NNUE サイズ/構造と探索速度の joint benchmark   | 達成  | `yuki_joint_bench.py`（精度・NPS・深さ・遅延・メモリ・同一ノード数の対局、95% 信頼区間）。`tests/yuki/yuki_joint_bench_test.py` が検査                                                                        | 幅の確定はリーグ稼働後（#305）                                                                                                                                                                                                                    |
| Teacher Committee / 複数教師            | 部分  | 教師名 `search_result`・`game_result`・`old_checkpoint`・`teacher_committee` を混合して学習                                                                                              | 異種エンジンの再ラベル（まだない世界・砂漠のおてんば姫など）との接続は未実装（#305、#443）                                                                                                                                                                                    |
| old Yukimura checkpoints を教師にする     | 部分  | 混合の仕様はあるが、既定では混ぜない（設計 §2）。版管理は動作                                                                                                                                            | 実際に旧版の出力を教師にした学習は未実施（#305）                                                                                                                                                                                                           |
| mate / repetition / legality はコアの正本 | 部分  | 合法手・詰み・終局はコアを使用。探索内の千日手は 2 回目の同形を引き分けとする近似                                                                                                                                  | 4 回同形・連続王手・持将棋の探索内の厳密な扱い（#305）                                                                                                                                                                                                       |
| SIMD 適性                             | 達成  | AVX2 の実装とスカラー一致テスト（上記）                                                                                                                                                      | なし                                                                                                                                                                                                                                   |
| 学習▶対局▶再学習のループ（D-54・D-55）            | 部分  | `yuki_loop.py`（自己対局→学習→同一ノード数 A/B→採用。外部行の割合上限、リプレイ、`loop_log.json`）を実装。GUI 向けの操作口 `yuki_job.py`（開始・進捗・停止・結果、設計書 §2.6）。`yuki_loop_test.py`・`yuki_job_test.py` が検査。実行は周回 1 まで | GUI の画面（#98・#99）が無く、画面からの実行・停止・結果確認は未検証。API 仕様を両 Issue へ記載（#98、#99）。N 局ごとの学習トリガー `maybe_trigger`（D-56）は実装済みだが、リーグ棋譜の再評価の取り込みは未実装（#305）。残件: 教師を汎用 αβ（深さ 2）から設計どおりの教師へ直す（#305）、初期データは軽量リーグを供給元にする（必要な AI のみ、#305）。周回 2 以降はリーグ稼働後（#305） |

検証: 2026-12-18 に `python3 -m unittest discover -s tests/yuki -p "*_test.py"`（`KADOKA_YUKI_CLI` 指定）、ctest の yuki 7 件（`kadoka_yuki_loop_test` を追加）（`kadoka_yuki_test`・`kadoka_yuki_feature_parity_test`・`kadoka_yuki_separation_test`・`kadoka_yuki_usi_test`・`kadoka_yuki_joint_bench_test`・`kadoka_yuki_search_ab_test`）が成功。`python3 tools/check_docs.py doc`・`python3 tools/check_shortcuts.py`・`python3 tools/check_links.py AGENTS.md doc/README.md`・`python3 tools/check_directives.py` は終了コード 0。

## 承認

- 承認日: （未承認）
