# おばけ まる（obake-maru）v1 の設計と実装範囲

- 目的: 公式 Obake AI「まる」の1手の決定（局所評価・Fruit Thought・Core 拒否後の再試行・発話の分離）、USI エンジンの入口、比較用の基準 AI、由来つきの記録の仕様と、実装した範囲と未達を定めます。
- 状態: 実装中（draft-2）。Issue #203 の完了条件 22 項目のうち、達成・部分・未達の内訳は「完了条件の照合」に書きます。
- 最終確認日: 2026-12-18
- 関連: [Issue #203](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/203)、[欠落リスト](../development/gap_lists/obake-maru.md)、[利用者の指示](../development/USER_DIRECTIVES.md)（D-50）

## 要約

まるは、観測局面から自前の不完全な知識で候補を作り、駒種の価値表なしの局所評価で選び、Core の判定器に提出します。拒否されたら同じ決定サイクル中はその候補を避けて再試行します。Fruit Thought は有限の予算を実際に消費し、発話は理由符号を文言へ変える presentation 側に置きます。すべての値は版・設定・局面・seed から再現できます。Core の合法性判定は、C++ の判定器 `obake_maru_core_judge`（Core の `move_from_usi` と `generate_legal_moves`）だけが行います。USI エンジン `tools/obake_maru/usi_engine.py` と、比較用の基準 AI（合法手からの一様ランダム）を用意し、同じ対局ランナーで対局できます。

## 配置と責務（完了条件 1）

| ファイル                                              | 責務                                  | 主な公開要素                                                                    |
| ------------------------------------------------- | ----------------------------------- | ------------------------------------------------------------------------- |
| `tools/obake_maru/maru_model.py`                  | 局面、手、まるの不完全な移動知識、候補生成、設定            | `MaruPosition`、`Move`、`MaruConfig`、`generate_candidates`、`apply_move`     |
| `tools/obake_maru/maru_brain.py`                  | 特徴の寄与、合計点、理由符号                      | `score_candidate`、`noise_for`                                             |
| `tools/obake_maru/maru_decision.py`               | 予算、Fruit Thought、提出と再試行、停止理由        | `decide`、`MaruRetryState`、`validate_config`                               |
| `tools/obake_maru/maru_presentation.py`           | 理由符号・イベント符号から発話への変換                 | `MaruPresentation`                                                        |
| `tools/obake_maru/core_bridge.py`                 | Core 判定器の子プロセス、SFEN と USI の変換、局面の観測 | `CoreJudge`、`sfen_to_maru`、`maru_move_to_usi`、`position_sfen_from_tokens` |
| `tools/obake_maru/core_judge/maru_core_judge.cpp` | Core の合法性・合法手列挙・適用（行単位の命令）          | 実行ファイル `obake_maru_core_judge`                                            |
| `tools/obake_maru/usi_engine.py`                  | USI の入口。決定、TraceLog、発話イベント          | `ObakeMaruUsiEngine`                                                      |
| `tools/obake_maru/maru_records.py`                | 由来つきの決定記録・拒否記録（JSON 行）              | `decision_record`、`rejected_records`                                      |
| `tools/obake_maru/maru_analysis.py`               | まるの信念と強いエンジンの評価の差                   | `belief_gap_report`                                                       |
| `tools/obake_maru/baseline/random_usi_engine.py`  | 比較用の基準 AI（合法手から一様ランダム）              | `RandomUsiEngine`                                                         |

- 配置の差: Issue は `engines/obake_maru/` を案としています。`engines/` はこのリポジトリに無く、配置ルールも未確定のため、既存の `tools/obake_maru/` に置きました（Issue #203 の配置決定が必要）。
- 境界: 合法性は Core 判定器だけが決めます。まるは合法手生成器を持ちません（候補は、まるの知識から作ります）。
- 境界: 発話の文言は決定に入りません。`decide` と `ObakeMaruUsiEngine.think` の着手は、発話の ON/OFF で変わりません（テストで確認）。
- 境界: Core に `if (maru)` の分岐は入れません。判定器は汎用の命令だけを持ちます。

## 候補生成と局所評価（完了条件 2〜5）

- まるの移動知識は不完全に作ります。桂馬は真っすぐ2マス跳ぶと誤って持つため、意図的な違法手が出ます（テスト `test_maru_proposes_intentional_illegal_knight_jump`）。
- 持ち駒は空いている全マスへの打ちを作ります（打ち歩の制限は知りません）。
- 特徴: `capture_bonus`、`promotion_bonus`、`attack_bonus`、`forward_bonus`、`abundance_bias`、`scarcity_bias`、`king_pressure_bonus`、`self_loss_penalty`、`maru_intuition`（seed 付きの揺らぎ）。
- 駒種の価値表は持ちません。取る手は駒種に依らず `capture_bonus` を得ます（テスト `test_captured_piece_kind_does_not_change_capture_bonus`）。
- 盤上の同種の駒の個数が「歩はたくさんいるのだ」などの理由になります（個数は価値ではありません）。
- 実際の USI 対局で `歩はたくさんいるのだ！` が出ることを、USI の出力で確認しています。

## Thought Trace と理由符号（完了条件 6・11）

`decide` の結果の `traces` に、候補ごとの `move`、`features`、`total`、`reason`、`order` を入れます。理由符号は `capture`、`promotion`、`attack`、`forward`、`abundance.駒種`、`scarcity.駒種`、`king_pressure`、`self_loss`、`intuition`、`fallback` のいずれかです。TraceLog を指定すると、決定記録が JSON 行で残ります（`maru_records.decision_record`）。

## Fruit Thought と予算（完了条件 7〜10）

- 1手の予算は `budget_steps`（単位は step）。単位と既定値は Issue #203 の未確定事項のため、仮値として `MaruConfig` に置きました。
- seed と局面から、発火するかを決めます。発火すれば、りんご、なし、比較の順に予算から消費します。
- 予算の残りで候補を生成順に評価します。途中で切れれば `decision_status` は `partial` になります。
- 同じ版・設定・局面・seed なら、発火・消費・結果が同じになります。
- 思考の文言は消費に影響しません（テスト `test_distraction_text_does_not_change_budget_or_moves`）。

## 再試行と拒否（完了条件 14〜16）

- 評価の高い順（同点は生成順）に判定へ提出します。拒否された手は `MaruRetryState` に入り、同じ局面・手番の間は再び提出しません。
- 再試行の上限は `max_retries`（仮値 30。3 では上限到達が約 5% になり対局が resign で終わったため上げました。実測後に定めます）。
- 判定が拒否しても局面は変わりません。合法と判定された手だけを複製した局面へ適用します（`apply_move`）。
- 実 Core での確認: 桂馬の違法手 `7i7g` は Core が `illegal` と判定し、局面・手番は変わりません（テスト `test_core_rejects_maru_illegal_proposal_and_keeps_state`）。
- 採用が無いときの扱いは、match/runtime 共通方針が未確定です（Issue #203 の未確定事項。下記「未確定」）。USI では暫定で `bestmove resign` を返し、理由を `info string` に出します。

## 停止理由

`stop_reason` は `accepted`、`terminal`、`no_candidate`、`cancelled`、`budget_exhausted`、`retry_limit`、`no_legal_proposal` のいずれかです。

## 発話とイベント（完了条件 17〜19）

- `MaruPresentation` が理由符号と、`win`・`loss`・`own_piece_captured` のイベント符号を文言へ変換します。
- USI エンジンは、次の情報からイベントを作ります。
  - 自駒の枚数の減少（前回の `go` からの減少）: `own_piece_captured`（「ひどいのだ！」）。駒種に依らず同じイベントです。
  - GUI や対局ランナーの `gameover win` / `gameover lose`（拡張命令）: `win`（「勝ったのだ！まるつよいのだ！」）、`loss`（「負けたのだ！しょんぼりなのだ...」）。
- `Presentation` を false にすると、発話は出ません。決定の結果は発話の有無に依りません（テスト `test_presentation_does_not_change_bestmove`）。
- 発話の画面表示（UI）は Issue #87 の範囲で、このリポジトリに UI は無く未実装です。

## 由来の記録（完了条件 20）

- 決定記録（`obake_maru.decision_record.v1`）に、エンジン名、アルゴリズムの版、設定の版、seed、局面 SFEN、手数、提案と拒否、Thought Trace、停止理由を入れます。
- 拒否記録（`obake_maru.rejected_action.v1`）は、`accepted` が偽で `category` が `illegal` の提案です。canonical な合法棋譜には入れません。
- 両方とも `stream` が `maru_raw` です。relabel 後の派生データは別の流れとして扱います（#8 で決める）。
- 共通の TrainingRecord（Issue #6）への統合は未実装です（#6 は open）。現行は暫定の JSON 行です。

## 強いエンジンとの差（完了条件 12）

`maru_analysis.belief_gap_report` は、まるの total の順位と、評価 cp の順位を手ごとに並べ、まるの最上位の手が評価の最善より `cp_gap` 以上悪ければ `hard_negative` にします。`cp_gap` の既定値 300 は仮値です（Issue #8 の relabel 基準が決まるまで）。実際の relabel 出力は未接続のため、テストは合成データで検査しています。

## USI と基準 AI（リーグ登録と基準）

- USI の入口: `tools/obake_maru/usi_engine.py`。`usi`、`isready`、`setoption`（Seed・Budget・Presentation・TraceLog）、`usinewgame`、`position`、`go`、`gameover`、`quit` に対応します。応答の名前は「おばけ まる」です。
- 基準 AI: `tools/obake_maru/baseline/random_usi_engine.py`（表示名 `random-baseline`）。合法手から seed 付きの乱数で1手を選びます。
- 対局の設定例: `tools/usi_match/configs/obake_maru_vs_random.example.json`（既存の対局ランナー `tools/usi_match/usi_match.py` を使います）。
- 対局の実測（seed 1、20 局、先後は対局ランナーの既定、Presentation 無効）: まる 10 勝 0 敗 10 分（10 局は max_plies の 320 手で引き分け）。まるの決定は 3110 件、すべて採用。違法提案は 4800 件あり、すべて Core が拒否しました。`summary.json` の判定は「判定保留」（勝率 0.75、95% 区間 [0.53, 0.89]、合格の基準 0.55）。
- リーグへの正式な登録（名簿）: 名簿 `doc/development/FIRST_LEAGUE_ROSTER.md` には既に載っています。ただし名簿は未承認の作業用の一覧で、リーグ本体の登録手続きは未確定のため、設定例の登録までを達成としています（部分）。

## 完了条件の照合（#203 の 22 項目）

凡例: 達成＝実装と検証（テストまたは実行ログ）がある。部分＝一部のみ。未達＝未実装。

| #   | 完了条件                                  | 状態  | 根拠・未達の理由                                                                                                          |
| --- | ------------------------------------- | --- | ----------------------------------------------------------------------------------------------------------------- |
| 1   | `engines/obake_maru/` の責務と境界の文書化      | 部分  | 本書で責務と境界を文書化。配置は `tools/obake_maru/`（`engines/` は未作成。配置決定が必要）                                                     |
| 2   | 不完全候補生成と naive scorer v1              | 達成  | `maru_model.py`、`maru_brain.py`。テスト `test_candidates_are_deterministic` ほか                                        |
| 3   | feature contribution と total score    | 達成  | テスト `test_features_sum_to_total_and_all_present`                                                                  |
| 4   | 駒価値表なし・abundance/scarcity             | 達成  | テスト `test_capture_wins_without_piece_value_table`、`test_scarcity_for_single_piece`                                |
| 5   | 「歩はたくさんいるのだ！」                         | 達成  | テスト `test_abundance_pawn_line`。USI 出力で確認                                                                          |
| 6   | Thought Trace の記録                     | 達成  | `traces`、TraceLog の決定記録                                                                                           |
| 7   | Fruit Thought が予算を消費                  | 達成  | テスト `test_fruit_thought_consumes_budget_and_can_cut_scoring`                                                      |
| 8   | 予算不足で評価が途中終了し得る                       | 達成  | テスト `test_budget_too_small_for_any_score`                                                                         |
| 9   | 固定 seed で発火・消費・結果が再現                  | 達成  | テスト `test_same_seed_gives_same_result`                                                                            |
| 10  | 発話文の変更が予算・着手に影響しない                    | 達成  | テスト `test_distraction_text_does_not_change_budget_or_moves`                                                       |
| 11  | reason code から発話、文言変更が決定に影響しない        | 達成  | テスト `test_three_required_lines`、`test_presentation_does_not_change_bestmove`                                      |
| 12  | strong-engine relabel 後の gap 分析       | 部分  | `belief_gap_report` と合成データのテスト。実 relabel 出力は未接続（Issue #8 が open）                                                  |
| 13  | 固定 seed で候補列が再現                       | 達成  | テスト `test_candidates_are_deterministic`、`test_same_seed_gives_same_result`                                        |
| 14  | 意図的な違法手の提案                            | 達成  | テスト `test_maru_proposes_intentional_illegal_knight_jump`。対局で違法提案 4800 件                                           |
| 15  | Core が拒否し canonical 状態を維持             | 部分  | Core 判定器で拒否と状態不変を確認（テスト `test_core_rejects_maru_illegal_proposal_and_keeps_state`）。Runtime の `turn_runner` 経路は未接続 |
| 16  | retry で同一候補の反復を防ぐ                     | 達成  | テスト `test_rejected_candidate_is_not_repeated_in_same_cycle`、`test_retry_limit_stops_and_leaves_position`          |
| 17  | 勝敗・駒損の character event hook           | 達成  | USI の `gameover` と駒数の減少（テスト `test_own_piece_captured_event`、`test_win_loss_events`）                               |
| 18  | 指定 3 セリフの表現                           | 達成  | `EVENT_UTTERANCES`、テスト `test_three_required_lines`                                                                |
| 19  | presentation ON/OFF が decision に影響しない | 達成  | テスト `test_presentation_does_not_change_bestmove`                                                                  |
| 20  | 由来つきの game・rejected action のデータ化の設計   | 部分  | 決定記録と拒否記録（`maru_records.py`）。TrainingRecord（Issue #6）は未実装                                                         |
| 21  | tests                                 | 達成  | `tests/obake_maru/` の 43 件（Core 判定器を起動する検査を含む）                                                                    |
| 22  | docs                                  | 達成  | 本書と目次                                                                                                             |

### 実装着手仕様 v2 の試験項目

- 取消（`cancel_check`）、空候補（`no_candidate`）、終局（`terminal`）、同点（生成順。テスト `test_equal_scores_pick_generation_order`）、先後反転（`test_side_flip_mirrors_the_proposal`）を検査しています。
- 「Registry」（設定の登録）は、名簿とリーグ設定の例で扱います（上記）。

## 未確定（Issue #203 の決定が必要な事項）

1. 合法手の扱い: 候補生成に合法手を使ってよいかの字面の衝突。現行は使わず、Core は判定だけに使います。
2. 採用が無いときの扱い（上限到達・候補枯渇）: 「違法手だけで敗北させない」と「共通方針に従う」が未確定。USI では暫定の `resign` です。実対局で 0 件でしたが、`max_retries` を下げると起きます。
3. 係数・閾値（`MaruConfig` の全値、`HARD_NEGATIVE_CP_GAP`）: すべて仮値です。
4. Fruit Thought の予算単位と既定値。
5. 名称: 概念図の `strong_piece_bias` と、特徴の `abundance_bias`・`scarcity_bias` の不一致。現行は後者です。
6. 成駒: 観測局面の成駒は元の駒として見せます（まるは成駒を知らない設定）。Core の成駒の扱いは Core に従います。

## 未達の依存（他の Issue）

- #6（TrainingRecord）: 統合は未実装。
- #8（Multi-engine Relabeling）: 実 relabel 出力との接続は未実装。
- #87（UI）: 発話の画面表示は未実装。
- #84・#85（Player API・Game History）: 本実装は Core 判定器と USI の経路です。Player API と Runtime の経路（`turn_runner`）は使っていません。
- #22（共通メタデータ）: 版と設定の値は記録していますが、共通スキーマへの接続は未実装。
- 学習・強化: Issue #203 は学習で強くしない設計です。学習の項目はありません。
