# 欠落リスト: yuki

- 目的: 対象 AI の設計にあって未実装の項目を、完了条件ごとに一覧にします。

- 最終確認日: 2026-12-18

- AI 本体: 未作成（キュー未着手のため、このリストの「未実装」が実装の全体になります）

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

| 項目                            | Issue                     | 設計書                                                                               | 実装                                                                                                                            | 状態                |
| ----------------------------- | ------------------------- | --------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------- | ----------------- |
| 公式AI manifest                 | #305                      | なし（#302 の設計案 `doc/ai/PRESET_CONTRACT_V1.md` は親方針のみ）                               | なし。`ai_package/include/kadoka/ai_package/preset_manifest.hpp` は汎用の Preset manifest で、ユキムラ個体ではない                               | 未実装               |
| 学習可能なNNUE系モデル                 | #305、関連 #244（NNUE 研究。未実装） | なし。`doc/ai/tree/ALPHA_BETA_SEARCH_V1.md` は手作り評価の仕様のみ                              | なし。`models/examples/model_manifest_v1.json` は例、`tools/engine_installer/engines_manifest.json` の NNUE は外部 USI エンジン（aobannue 等） | 未実装               |
| incremental update            | #305、#244                 | なし                                                                                | なし（make/unmake 差分更新の実装は未見つけ）                                                                                                  | 未実装               |
| CPU高速推論                       | #305                      | なし                                                                                | なし                                                                                                                            | 未実装               |
| 実戦Alpha-Beta系探索               | #305、基盤 #16 #217          | `doc/ai/tree/ALPHA_BETA_SEARCH_V1.md`（v1。汎用 αβ 探索の仕様）                             | `tools/alpha_beta/src/alpha_beta_search.cpp`（汎用。反復深化・手の順序付け・ノード上限・deadline）。ユキムラ用の実戦個体は無し                                     | 部分（汎用のみ）          |
| time-aware search             | #305                      | `ALPHA_BETA_SEARCH_V1.md`（時間配分は `go` 側。探索は `time_limit_ms` で止めるだけ）                | `alpha_beta_search.cpp:331` の deadline。cancel・soft budget・途中結果の返却は rg で該当なし                                                   | 部分                |
| checkpoint/versioning         | #305、#302                 | `PRESET_CONTRACT_V1.md`（設計案）                                                      | 汎用の `tools/checkpoint_store/`、`tools/checkpoint_manager/`。ユキムラ向けの版管理は無し                                                       | 未実装（ユキムラ向け）       |
| fixed-position benchmark      | #305                      | なし                                                                                | rg（`fixed.position`）で該当なし。`tools/usi_match/` は対局基盤のみ                                                                          | 未実装               |
| same-compute A/B              | #305、#428                 | `doc/training/LEAGUE_LEARNING_ADOPTION_V1.md`（#428 の採用判定。ユキムラ固有の A/B 設計ではない）      | `tools/usi_match/` は対局基盤。同一 compute 条件の制御は未確認                                                                                 | 未実装（ユキムラ向けの比較は無し） |
| AI Pool / League登録            | #305、#317、#323            | `doc/development/AI_BUILD_QUEUE.md` 行 10（未着手）、`FIRST_LEAGUE_ROSTER.md` 行 24（名前のみ） | なし                                                                                                                            | 未実装               |
| 賢者メリースライムExpertとして利用可能        | #305、#16、#443             | なし（本文は #16 の Meta-AI 設計を参照）                                                       | なし。#16 の Expert 統合は `doc/ai_catalog/ISSUES_356-302.md` で未実装と棚卸し済み                                                             | 未実装               |
| NNUE / Alpha-Beta汎用Presetとの分離 | #305、#302                 | `PRESET_CONTRACT_V1.md`（設計案、実装未着手）                                                | 汎用の `tools/alpha_beta/` は存在。分離の対象となるユキムラ側が無いため検証できない                                                                          | 未実装               |

## 2. 本文の要求のうち、設計にあるが未実装のもの

| 要求（本文）                                                              | Issue                                         | 設計・根拠                                                              | 実装                                                                                                                                                                                   | 状態              |
| ------------------------------------------------------------------- | --------------------------------------------- | ------------------------------------------------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | --------------- |
| 超短時間/通常/長時間で探索構成を切り替える                                              | #305                                          | 本文「応答時間」節のみ。設計書なし                                                  | なし                                                                                                                                                                                   | 未実装             |
| cancel・soft budget・途中結果の返却                                          | #305                                          | 本文「停止制御」。`ALPHA_BETA_SEARCH_V1.md` は deadline のみ                   | cancel 無し（`alpha_beta_search.cpp`）                                                                                                                                                   | 未実装             |
| 置換表（TT）・静止探索・PVS・Aspiration・LMR/pruning/extensions                  | #305                                          | 本文の探索要素。`ALPHA_BETA_SEARCH_V1.md` の「対象外（後の段階）」に置換表と静止探索が明記         | rg で該当なし                                                                                                                                                                             | 未実装             |
| 評価指標（SIMD 適性、memory footprint、latency distribution、completed depth） | #305                                          | 本文「評価対象」                                                           | なし                                                                                                                                                                                   | 未実装             |
| Teacher Committee / Multi-engine Relabeling を教師に使う                  | #305                                          | `doc/ai/MULTI_ENGINE_RELABELING_V1.md`、`RELABEL_BATCH_V1.md` は設計あり | `tools/priority_sampler/`、relabel テストあり。ユキムラの教師としての接続は無し                                                                                                                             | 部分（接続は未実装）      |
| old Yukimura checkpoints を教師にする                                     | #305                                          | 本文「教師候補」のみ                                                         | なし（checkpoint 版管理自体が未実装）                                                                                                                                                             | 未実装             |
| 対局結果・league rating による昇格判定                                          | #305、#428                                     | `doc/training/LEAGUE_LEARNING_*_V1.md`（#428）                       | 実装済み（汎用のみ: `tools/league_learning/adoption_gate.py`、`tools/kadoka_best/include/kadoka/best/champion_gate.hpp`、`tools/ai_league/include/kadoka/league/rating_store.hpp`。ユキムラ向けの接続は無し） | 読了（Issue 本文を確認） |
| AIごとの学習思想（外部棋譜の過学習防止など）                                             | 本文に記載なし（#305 の教師節では「observed move を絶対正解にしない」） | 設計書なし                                                              | なし                                                                                                                                                                                   | 未実装（方針の文書化のみ）   |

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

## 5. 実装記録（担当 yuki、2026-12-18）

本節は、利用者指示の範囲（#305 完了条件のうち公式 manifest、NNUE 学習の入口、CPU 推論、AI Pool 登録、昇格判定の接続）の結果です。表の「未実装」は、本節で実装したもの以外の項目です。

| 項目 | 状態 | 実装 | テスト・理由 |
| --- | --- | --- | --- |
| 公式AI manifest | 実装済み | `tools/yuki/yuki_manifest.py`（`kadoka.yuki_manifest` v1、build と check） | `tests/yuki/yuki_manifest_test.py`。manifest の形式は新規。既存の Preset manifest に公式 AI の節が無いため、主担当の確認が必要 |
| 学習可能なNNUE系モデル（入口） | 実装済み（入口のみ） | `tools/yuki/yuki_train_entry.py`（check と init） | `tests/yuki/yuki_train_entry_test.py`。学習の実行は下の「未実行」 |
| 学習の実行結果 | 未実行 | なし | 理由: 学習本体は本担当の範囲外。教師データが未作成で、整数化と教師の混合が未確定（矛盾 01・08） |
| incremental update | 部分 | `tools/yuki/yuki_nnue.py` の `Accumulator`（add・remove・refresh）。全再計算との一致を検査 | `tests/yuki/yuki_nnue_test.py`。make/unmake との接続は未実装（盤面表現の接続先が未確定） |
| CPU推論 | 部分 | `tools/yuki/yuki_nnue.py`（整数のみの参照実装） | SIMD と C++ の高速版は未実装。性能の数値目標が未定（矛盾 04） |
| AI Pool / League登録 | 部分 | `tools/yuki/yuki_pool.py`（登録記録の作成と登録簿への書込み） | 登録先は利用者が指定する。AI Pool の正式な保存先が origin/main に無いため（矛盾 10 と同様に未確定） |
| 対局結果による昇格判定の接続 | 実装済み | `tools/yuki/yuki_promotion.py` が `tools/league_learning/adoption_gate.py` の `main` を呼ぶ | `tests/yuki/yuki_pool_promotion_test.py`。閾値（min-gain・min-games）は必須引数で、既定値は作らない（矛盾 04） |
| 実戦Alpha-Beta系探索・time-aware search・TT・静止探索 | 未実装 | なし | 本担当の範囲外（利用者指示は入口と検査まで） |
| checkpoint/versioning（ユキムラ向け） | 未実装 | manifest の version と sha256 の記録だけ | 版管理の本体は本担当の範囲外 |
| fixed-position benchmark・same-compute A/B | 未実装 | なし | 本担当の範囲外。同一 compute の条件が未確定（矛盾 03） |
| 賢者メリースライム Expert・Preset 分離 | 未実装 | なし | 本担当の範囲外。Expert I/F の正本が未確定（矛盾 07） |

検証: `python3 -m unittest discover -s tests/yuki -p "*_test.py"`（21 件、成功）。`python3 tools/check_docs.py doc`、`python3 tools/check_shortcuts.py` を実行。

## 承認

- 承認日: （未承認）
