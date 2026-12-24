# 砂漠のおてんば姫 v1（段階1〜4）

- 状態: v1 段階1 仕様（承認: 主担当 / 承認日: 2026-12-22）
- 最終確認日: 2026-12-24
- 親 Issue: [#304](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/304)
- 欠落リスト: [sabaku](../development/gap_lists/sabaku.md)

## 目的

砂漠のおてんば姫の段階1の仕様（純粋ロジックと自動調整の入口）を定め、段階2以降の探索・学習・対局評価の前提を固定します。

## 要約

砂漠のおてんば姫は、Student of Games思想（guided search・self-play・league学習）を主軸に強さを追求する名前付き公式AIです。本書は段階1として、#217（履歴付き SearchRequest）に依存しない純粋ロジックの仕様を定めます。段階1は、取消・空候補・終局・同点・先後反転の判定と、リーグ結果から設定値を自動調整する入口だけを含みます。探索器・Core adapter・Registry 登録・対局ベンチマーク・checkpoint 接続は段階2以降とし、本書の未完了節に残します。

## 段階1の範囲

- 実装: `tools/sabaku/`（ライブラリ `kadoka_shogi_sabaku`）、試験 `kadoka_sabaku_core_test`。
- 依存: 標準ライブラリのみ。#217 の SearchRequest・合法手生成・終局判定は使いません。候補の合法性と終局は呼び出し側が入力として渡します。
- 含まないもの: 探索（guided search）、自己対局、Policy/Value、Registry 登録、公式AI manifest。

## 決めた仕様

| 項目    | 決定                                                                                                                                                                              | 理由                                |
| ----- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | --------------------------------- |
| 型名    | `kadoka::sabaku` 名前空間。`Side`・`StopReason`・`CandidateMove`・`SelectionRequest`・`SelectionResult`・`SelectionTrace`・`TuningParameter`・`TuningPolicy`・`AbObservation`・`TuningUpdate` | 既存の score_fusion と同じく名前空間と構造体で揃える |
| 評価の向き | 候補スコアは手番側から見た有限値                                                                                                                                                                | 先後で同じ相対値を使えば先後反転の扱いが単純になる         |
| 優先順位  | 検査 → 取消 → 終局 → 候補収集 → 空候補 → 同点決定                                                                                                                                                | 取消と終局を候補より先に判定し、手を返さない            |
| 候補の除外 | 非合法・スコア無し（nullopt）の候補は除外                                                                                                                                                        | 評価なしの手を選ばない                       |
| 同点    | 最高スコアに並んだ候補を入力順に並べ、`seed` から splitmix64 で1つ選ぶ                                                                                                                                   | 同じ seed は同じ手。seed を変えれば全同点候補に届く   |
| 先後反転  | 先手視点への変換は後手番で符号を反転。2回反転で元に戻る                                                                                                                                                    | 先後の対称性を試験で検査する                    |
| 予算    | `node_budget` は1以上。段階1では記録のみ                                                                                                                                                    | 段階2の探索で同じ入力形式を使う                  |
| 停止理由  | `Completed`・`Cancelled`・`NoCandidate`・`Terminal`                                                                                                                                | Completed 以外は手を返さない               |
| 不正入力  | 非有限スコア・予算0・空の版・非有限の値は `std::invalid_argument`                                                                                                                                   | 誤った入力で黙って選ばない                     |

## 自動調整の入口（数値の扱い）

数値は固定の推測値で済ませず、リーグ対局を繰り返すと更新される入口として実装します。

- `TuningParameter`: 設定名・現在値・下限・上限・1回の幅。
- `TuningPolicy`: 最少対局数と採用の余裕。既定値は初期値であり、#304 の実測で更新します。
  - `min_games` = 200（初期値、#304）
  - `adopt_margin` = 0.02（初期値、#304）
- `AbObservation`: 試行値（候補側）の勝ち・負け・引き分け。
- `update_parameter`: 対局集計から採否を決める。
  1. 対局数が `min_games` 未満なら Hold。
  1. 候補勝率（引き分けは0.5勝）が `0.5 + adopt_margin` 以上なら、現在値に幅を足し上限で止めて Adopt。上限で動けなければ Hold。
  1. それ以外（候補が劣る・差が小さい）は Hold し、現在値を保つ。

呼び出し側は、リーグを1回回すたびに集計を渡して結果を保存します。保存と学習の契機は段階2以降（#428 の学習ループと合わせて）で接続します。

## 試験

`kadoka_sabaku_core_test` は次を検査します。

- 取消（開始時と走査中）と終局が手を返さないこと。
- 空候補・非合法のみ・評価なしのみが NoCandidate になること。
- 同点数の集計、同じ seed の再現性、全同点候補への到達。
- 先後反転で同じ相対スコアが同じ手を選ぶこと、符号変換の往復。
- 不正入力（NaN・予算0・空の版・範囲外の設定・幅0・対局数0）の拒否。
- 自動調整の Hold（対局不足・差が小さい・劣る・上限）と Adopt、引き分けの扱い。

## 段階2: リーグ1サイクル（guided search と自己対局の交互実行）

- 承認: 主担当 / 承認日: 2026-12-22
- 実装: `tools/sabaku/include/kadoka/sabaku/sabaku_league.hpp`（`kadoka_shogi_sabaku` に含む）。対局の実行は呼び出し側の callback が行います。
- 交互実行: 第 i 局（0始まり）は、偶数局が guided search、奇数局が自己対局です（`phase_for_game`）。両方を同じ試行値の集計に加えます。
- 1サイクルの順序:
  1. 探索方策で指す局と自己対局を交互に `games` 局行う。
  1. 全体の集計（`total`）を `update_parameter` に渡し、設定を1回調整する。
  1. 更新後の設定を次サイクルの入力にする。探索方策の更新と学習更新は、サイクルの末尾で呼び出し側が保存する。
- 数値の扱い: `min_games`（200）と `adopt_margin`（0.02）は #304 の初期値です。段階2では固定の推測値として扱わず、リーグを繰り返した集計で `TuningParameter` を動かします。対局数はサイクルの `games` が `min_games` 以上でないと動かないため、`games` は `min_games` 以上にします。
- 不正入力: `games` が0、`play` が空は `std::invalid_argument` です。

## 段階2: Core adapter と Registry 登録

- 承認: 主担当 / 承認日: 2026-12-22
- Core adapter: `tools/sabaku/adapter/include/kadoka/sabaku/sabaku_engine.hpp`（`kadoka_shogi_sabaku_adapter`）の `SabakuEngine` は `kadoka::shogi::Engine` を実装します。
  - 合法手は `generate_legal_moves` で作ります。各手の評価は呼び出し側の `SabakuScoreFunction`（手番側から見たセンチポーン相当）で決めます。
  - 選択は `select_move` に任せます。予算は `SearchLimits::node_limit`（無ければ1）を写します。版は `sabaku_stage2_v1` です。
  - 合法手が無い局面（終局）は `EngineAction::Resign` を返します。評価が1手も無い局面は `std::runtime_error` にします。
  - #217 の `SearchRequest` は、基底の互換アダプタ（履歴末尾と局面の一致を検査してから `search(position, limits)` を呼ぶ）で受けます。`history_aware()` は `false` のままです（履歴は使いません）。
- Registry 登録: `tools/sabaku/adapter/include/kadoka/sabaku/sabaku_participant.hpp`。
  - 種別は `experimental`（学習で動く実験的な個体のため）、family は `sabaku`、層は `integrated`（探索と評価を統合する層のため）とします。
  - 設定 hash は探索・orchestrator・時間制御の各 map から `compute_config_hash` で作ります。ID は `participant_id` で作ります。
- 検証: `kadoka_sabaku_adapter_test`（最良手の選択、同点の合法性、履歴つき要求、不正入力、Registry の登録と重複拒否）。

## 段階3: checkpoint 接続と A/B 採否

- 承認: 主担当 / 承認日: 2026-12-22
- 実装: `tools/sabaku/adapter/include/kadoka/sabaku/sabaku_checkpoint.hpp`（`kadoka_shogi_sabaku_checkpoint`）。保存先は `tools/checkpoint_manager` の `CheckpointManager` です。
- 学習状態: `TuningState`（調整する設定・完了サイクル数・現在の採否の基準・全サイクルの累積集計）を checkpoint の `weights` に UTF-8 テキストで書きます。数値は hexfloat で丸めなく保存します（版は `kadoka.sabaku.tuning.v2`）。モデル重みの保存は段階2以降の学習接続で扱います。
- 互換性: `training_config_hash` は呼び出し側が渡す互換性の基準（初期値の `TuningPolicy`）の hash、`dataset_version` は `sabaku_league_v1` です。基準が違う checkpoint は読みません。実測で変わる採否の基準は学習状態の中に保存するため、互換性の hash には入れません（段階3追補を参照）。
- 1サイクルの保存（`run_and_save_cycle`）:
  1. 対局数が現在の最少対局数（`TuningState::policy.min_games`）以上か検査する。未満なら例外にし、保存しない。
  1. `run_league_cycle` で guided search と自己対局を交互に行い、`update_parameter` で採否を決める。
  1. 累積集計に今サイクルの集計を足し、`calibrate_policy` で次の採否の基準を決める。
  1. 次の学習状態を `save_latest` で保存する。metrics は対局数・候補勝率・採否・設定値・更新後の最少対局数と採用の余裕を入れる。
  1. 採用（Adopt）のときだけ、候補勝率を指標に `consider_best` で best を更新する（`lower_is_better` は false）。保留（Hold）では best を更新しない。
- 再開: `resume_from_latest` は latest があればそこから `TuningState` を読みます。無ければ空を返します。
- 検証: `kadoka_sabaku_checkpoint_test`（符号化の丸めなし往復と基準・累積集計の往復、採用時の latest・best、保留時に best を作らないこと、基準違いの拒否、最少対局数未満の拒否、空からの再開、不正な符号化の拒否）。

## 段階3追補: 採否の基準の実測更新（min_games・adopt_margin）

- 承認: 主担当 / 承認日: 2026-12-22
- 実装: `tools/sabaku/include/kadoka/sabaku/sabaku_core.hpp` の `calibrate_policy`。checkpoint 側は `run_and_save_cycle` が累積集計から呼びます。
- 初期値: `min_games` = 200、`adopt_margin` = 0.02（#304）。初期値は最初のサイクルの前だけ使い、実測が1サイクル分たまった時点から更新します。
- 更新式（#304）:
  - 累積対局数を N、候補勝率が0.5のときの標準誤差を 0.5/√N とする。
  - 採用の余裕 = 標準誤差を下限 0.005・上限 0.1 に収めた値。
  - 最少対局数 = 0.25/余裕² を四捨五入し、下限 50・上限 1000 に収めた値。余裕が1標準誤差になる対局数に対応します。
- 境界の理由: 対局数が増えても基準が暴走しないように、余裕と最少対局数に上下限を置きます。境界の値（0.005・0.1・50・1000）も #304 の初期値で、実測の結果を見て主担当が見直します。
- 順序: 1サイクルの採否は、その時点の基準で決めます。更新後の基準は次のサイクルから使います。
- 検証: `kadoka_sabaku_core_test`（対局なしの据え置き、200局での余裕と最少対局数、境界、不正な基準の拒否）、`kadoka_sabaku_checkpoint_test`（更新後の基準の保存と符号化の往復）。
- 未完了: 境界の値（0.005・0.1・50・1000）の見直しは、実測が十分たまった後に主担当が行います。モデル重みとの同時保存は段階4以降です。

## 段階3追補: 対局 callback の接続（Runtime）

- 承認: 主担当 / 承認日: 2026-12-22
- 実装: `tools/sabaku/adapter/include/kadoka/sabaku/sabaku_match.hpp`（`kadoka_shogi_sabaku_match`）。`make_match_play` が、Runtime の `run_headless_match` で1局行い、結果を候補側の勝ち・負け・引き分けに直して `LeagueCycleRequest::play` へ返します。
- 対局の組み方: 呼び出し側の `LeaguePairingFunction` が、局番号と局の種類（`GamePhase`）から先手・後手のエンジンと候補側の手番を決めます。候補側の手番は、結果の先後反転に使います。
- 決着の扱い: `BlackWin`・`WhiteWin` は候補側の手番と照らして勝ち・負けにし、`Draw` は引き分けにします。千日手（段階4で引き分けに決定）以外の決着していない結果（手数上限・入玉宣言など）は例外にし、勝敗に数えません。
- USI: USI 経由の対局の接続は本節の範囲外です。リーグの対局は Runtime の headless 経路で行います。
- 検証: `kadoka_sabaku_match_test` は先後と結果の対応、pair・エンジンの不正入力、投了エンジンと SabakuEngine による Runtime 経由のリーグ1サイクル、手数上限による未決着の拒否を検査します。

## 段階4: 千日手の扱い（#304 暫定）

- 承認: 主担当 / 承認日: 2026-12-23
- 実装: `tools/sabaku/adapter/src/sabaku_match.cpp` の `to_candidate_outcome`。入力は Runtime の結果と終局理由（`GameOutcome`）です。
- 決定: 千日手（`ReplayRequired` かつ `Repetition`）は引き分けとして候補側の Draw に数えます（#304 暫定。千日手は将棋の標準的な引き分けに合わせる）。
- 据え置き: 連続王手の千日手（`PerpetualCheckViolation`）は Runtime が反則の勝敗を決めるため、本節の対象外です。
- 据え置き: 入玉宣言（`ReplayRequired` かつ `Impasse`）と手数上限（`Unresolved` かつ `PlyLimit`）は、勝敗にも引き分けにも数えず例外にします。評価の分け方を決めてから段階4の残りで扱います。
- 検証: `kadoka_sabaku_match_test` が千日手の先後両方の引き分け、入玉宣言と手数上限の拒否を検査します。

## 段階4追補: 相手層別の退行 gate（純粋ロジック）

- 承認: 未承認（本作業で提案。閾値は #304 の実測後に主担当が見直します）
- 実装: `tools/league_learning/population_gate.py`。試験は `tests/league_learning/population_gate_test.py`（`python3 -I` で実行）。
- 範囲: 対局・学習は起動しない純粋関数です。依存（対局基盤・checkpoint 接続）は持ちません。
- 局数配分（`allocate_quota`）: 全体の局数を相手（自己対局・旧世代・異種対戦など）の重みの比で整数に分けます（最大剰余法、同点は名前順）。
- 勝率（`population_rate`）: 相手層ごとの勝ち数・局数を有理数で求めます。
- 退行判定（`judge_population_gate`）: 学習前後で、両方とも `min_games` 以上の相手層について勝率の低下を求めます。低下が `max_drop` を超える相手層があれば reject、局数不足があれば undetermined、それ以外は pass です。採用の改善判定とは別の拒否権として使います。
- 初期値（#304 提案値）: `min_games` と `max_drop` は既存の判定規模に合わせた提案値です。実測後に見直します。

## 段階4追補: 固定条件の benchmark 集計（純粋ロジック）

- 承認: 未承認（本作業で提案。最少局数 `min_games` の値は #304 の実測後に主担当が見直します）
- 実装: `tools/league_learning/benchmark_matrix.py` の `build_benchmark`。試験は `tests/league_learning/benchmark_matrix_test.py`（`python3 -I` で実行）。
- 範囲: 対局を起動しない集計関数です。対局結果（候補・相手層・局数・勝ち数・固定条件）を入力に、matchup matrix と最悪相手層の勝率を作ります。
- 固定条件: 全件の `condition`（予算・seed・版など）が一致しないと拒否します。条件の違う結果を同じ表に並べないためです。
- matrix: 候補ごと・相手層ごとの局数、勝ち数、勝率（有理数）。
- robustness: 候補ごとに、局数が `min_games` 以上の相手層の中で最も低い勝率を `worst_rate` とします。判定できる相手層が無ければ None にします。局数不足の相手層と、組が無い相手層を一覧に出します。
- 注意: `worst_rate` は robustness の指標であり、厳密な exploitability とは呼びません（#304）。
- 未実装: 対局の実行（固定 compute 条件での実際の対局の起動）と、結果の保存は段階4の残りで扱います。

## 段階4追補: 採用判定（純粋ロジック）

- 承認: 未承認（本作業で提案。`min_gain` の値は #304 の実測後に主担当が見直します）
- 実装: `tools/league_learning/sabaku_adoption.py` の `judge_sabaku_adoption`。試験は `tests/league_learning/sabaku_adoption_test.py`（`python3 -I` で実行）。
- 範囲: 対局・学習は起動しない純粋関数です。入力は `build_benchmark` の結果（学習前後、候補 1 件ずつ）と `judge_population_gate` の結果だけです。
- 判定の順序（上から優先）:
  1. 退行 gate が reject なら戻す（reject）。
  2. 最悪相手層の勝率を判定できない、局数不足の相手層がある、相手層の組が前後で一致しない、または gate が undetermined なら判定保留（undetermined）。
  3. 最悪相手層の勝率の改善（after − before）が `min_gain` 以上なら採用（adopt）、未満なら戻す（reject）。
- 勝率のみで採用しない: 判定に使うのは最悪相手層の勝率（robustness）だけです。全体の平均勝率は見ません。平均が上がっても最悪相手層が変わらなければ採用しません。
- 固定条件: `condition` と `min_games` が前後で一致しないと拒否します。
- 初期値（仮、#304）: `DEFAULT_MIN_GAIN` = 1/100。実測後に主担当が見直します。
- 退けた案: 平均勝率の改善を採用条件に含める案は、勝率のみで設計変更を正当化しないという #304 の採用条件に反するため退けました。探索学習寄与の指標は定義が未決のため、判定に含めません。
- 未実装: 学習の実行と、採用・戻しの結果を checkpoint へ保存する接続は、#428 の学習ループと合わせて後で扱います。「未学習評価」であることは、この関数では検査できません（呼び出し側の責任）。

## 未完了（段階4以降）

- 連続王手・入玉宣言・手数上限の評価の分け方（段階4の据え置き分）。
- 千日手・連続王手の判定を探索の中で使う統合（段階2は #217 の互換アダプタで受けるだけで、履歴は使わない）。
- 固定条件の対局ベンチマークの実行（同一 compute 条件での対局の起動）。matchup matrix と最悪相手層の集計、相手層別の退行 gate の判定関数は段階4追補で作成済み。
- 強さの候補10項目の A/B による採否（順序は段階4で決める）。
- periodic checkpoint の保持（retention）と、モデル重みの checkpoint 接続。
- 採用条件の既存制約一覧と、exploitability 系指標の定義（厳密な exploitability とは呼ばない）。
