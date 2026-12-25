# だから僕は将棋をやめた（Expert Iteration 公式AI）v1

- 目的: 強いが高価な Expert / Search の改善 target を高速 Student へ蒸留し、その Student を次世代の探索へ戻す反復（Expert Iteration）を、標準ライブラリだけの純粋な層として定めます。
- 状態: v1 実装中（純粋な反復層と、その検査が対象です。盤面接続・実対局の結線は後続単位です）
- 承認: 主担当 / 承認日: 2026-12-22
- 最終確認日: 2026-12-22
- 関連: [Issue #313](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/313)（親 #205、関連 #16 #302）、[Issue カタログ 356〜302](../ai_catalog/ISSUES_356-302.md)、[AIリーグ Rating Store v1](LEAGUE_RATING_STORE_V1.md)、[Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md)

## 要約

だから僕は将棋をやめたは、Current Student が探索（Expert）を使って改善 target を作り、その target で Student を更新し、新しい Student を次世代の探索の prior / value として戻す閉ループを本体とする公式AIです。この文書は、その閉ループの各段（Teacher Router、Quality Gate、soft policy target、Active 選択、Student の更新、世代の昇格と rollback、停滞検出、checkpoint）の仕様を定めます。

実装は `tools/expert_iteration`（標準ライブラリのみ、CMake ターゲット `kadoka_shogi_expert_iteration`）にあり、試験は `tests/expert_iteration_test.cpp`（ctest 名 `expert_iteration_test`）です。盤面からの特徴量作り（Core adapter）、実対局による Rating と same-compute 勝率の計測、既存の Expert（αβ、MCTS など）の結線は後続単位です。

## 学習と数値の扱い（主担当の決定）

- 学習するのは Student の方策・価値の重みです。学習の材料は Expert の改善 target（soft policy、価値、確信度、不一致、教師の出自）で、Issue の「Distillation / Student Update」に対応します。
- 世代の昇格は、旧世代との同じ探索量の対局、held-out 相手、後退率で決めます。Issue の「Promotion Gate」に対応します。
- 閾値（昇格の勝率、浅い結果の重み、停滞の窓など）は、リーグや対局の結果から手動で更新する入口（`parse_thresholds` と `tools/expert_iteration/config/exit_thresholds_v1.txt`）だけを持ちます。自動では変えません。Issue に自動調整を求める記述は無いため、自動調整は入れません。
- 新世代が旧世代より強いとは仮定しません。弱ければ rollback し、失敗した世代も記録に残します（Issue の「Promotion Gate」の規定どおり）。

## 仕様の決定（Issue に無い部分の選択）

Issue は設計の方向を定めていますが、式や閾値は書いていません。次の案を採ります。すべて仮の値であり、数値は `#313` と同じ行に書いています。

| 項目             | 決定                                                                                                 | 理由                                                                |
| -------------- | -------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------- |
| Teacher Router | 固定式。need = 0.5×(1−Student確信度) + 0.5×不一致 + 戦術的なら0.25 を、正答率×期待情報量÷費用で割った値が最大の教師を選ぶ                   | Issue は学習するルーターを将来の目標にしている。最初は決まった式で動かす                           |
| Quality Gate   | 重み = 教師の校正値 × 確信度。浅い（節点数 < 1000 #313）なら 0.25 を掛ける。重みが 0.05 未満なら reject。forced 結果と最多訪問の手が違えば reject | 教師を truth としない。浅い結果は低重み、forced との矛盾は reject（Issue の Quality Gate） |
| soft policy    | 訪問数を温度 1 で正規化する。最終着手だけは教師にしない                                                                      | Issue の「soft policy target を優先」                                   |
| Active 選択      | 優先度 = (1−確信度) + 不一致 + 後悔 + 未見 0.5 + リーグで繰り返す敗因 0.5。予算件数だけ再解析する。予算 0 は全局面                           | Issue の「computeを学べる局面へ集中」                                         |
| Student        | 候補ごとの線形スコアの soft-max（方策）と、tanh の線形価値。soft target への交差エントロピーと価値の二乗誤差で確率的勾配降下                        | 高速な推論が要件。深い構造は後続の Preset に任せる                                     |
| 昇格             | 旧世代への勝率 ≥ 0.55（#313）、held-out 勝率 ≥ 0.5（#313）、後退率 ≤ 0.05（#313）を全て満たす時だけ昇格                           | Issue の Promotion Gate の順。数値は仮                                    |
| rollback       | 失敗した世代は RolledBack と理由つきで記録し、現行と Student の重みは変えない                                                  | Issue の「弱ければ rollback し、失敗 generation も保存」                        |
| 停滞             | 直近 5 世代（#313）の Rating の幅が 10（#313）未満で、かつ不一致の減少または KL が初期の 0.5 倍（#313）以下なら停滞。対策を一覧で返す               | Issue の「停滞検出」                                                     |
| 同じ探索量の勝率       | 勝ち + 0.5×引き分け を対局数で割る                                                                              | Issue の「same-compute」の定義に合わせる                                     |

## 世代と checkpoint

- 世代は id（1 から連番）、親（現行の公式世代）、Student checkpoint（重みの文字列）、教師の版、データの版、学習設定、評価、状態（Candidate / Promoted / RolledBack）、理由を持ちます。
- `GenerationStore::serialize` と `GenerationStore::parse` で、世代一覧と現行 id をタブ区切りのテキストに保存し、再開（resume）できます。
- 学習は親の複製に対して行い、昇格した時だけ親の Student を置き換えます。

## 賢者メリースライムとの双方向 I/F

- メリースライムを Teacher として受ける記述子（`merlin_to_student`）と、Student を cheap Expert / prior として渡す記述子（`student_to_merlin`）を、世代 id 付きで作ります。
- 実際の呼び出しは後続単位です。今回は形式だけを定めます。

## 汎用 Preset との分離

- 汎用の Expert Iteration Preset は #302 の Preset として別に公開します。本AIは Kadoka の Expert 群を使う公式個体で、識別情報は `official_identity` が返します。

## 完了条件の状態（#313）

| 完了条件                              | 状態                                                         |
| --------------------------------- | ---------------------------------------------------------- |
| 公式AI manifest                     | 識別情報（名前、Issue、Preset との分離）のみ。Registry への登録は後続              |
| Expert Iteration training loop    | `run_generation` で1世代を通す（教師は呼び出し側が渡す関数）                    |
| Student Policy/Value              | 線形 Student を実装                                             |
| improved soft-policy target       | `make_soft_policy` と `ImprovedTarget`                      |
| Teacher provenance/confidence     | `TeacherProvenance` と確信度を target に保存                       |
| multi-teacher support             | `TeacherProfile` の列と Router                                |
| Teacher Quality Gate              | `evaluate_quality`。失敗クラスタでは別教師へ再照会                         |
| generation/version管理              | `GenerationRecord` と `GenerationStore`                     |
| promotion + rollback              | `decide_promotion` と `apply_decision`。rollback は現行と重みを変えない |
| Active Expert Iteration           | `select_active_positions`                                  |
| heterogeneous AI Pool integration | 未実装（AI Pool の対局結果を入力する口は後続）                                |
| forgetting/plateau監視              | `detect_plateau`、`ReplayBuffer`（出所ごとの上限、古い件から捨てる）、`balanced_source_sample`（出所間の均等サンプリング）。Hall of Fame と old-generation 対局は後続 |
| same-compute strength benchmark   | 勝率と 1 Elo あたりの計算量の計算まで。対局の実行は後続                            |
| checkpoint/resume                 | `serialize` / `parse`、重みの往復                                |
| 賢者メリースライム双方向I/F                   | 記述子の形式のみ（呼び出しは後続）                                          |
| 汎用Expert Iteration Presetとの分離     | 識別情報と文書で分離を定める                                             |

## 検証

- 試験 `expert_iteration_test`（ctest）は、soft target の正規化、Quality Gate（浅い結果の低重み、forced との矛盾、失敗クラスタの再照会、不一致の記録）、Teacher Router と Active 選択、Student の学習と重みの往復、昇格と rollback、checkpoint の往復、停滞検出、閾値の手動更新、1世代の反復を検査します。
- 未検証: 実際の盤面、実際の Expert、実対局の結果による評価。これらは後続単位です。
- リプレイバッファ: 出所ごとの上限、同じ出所で最も古い件の削除、上限 0 の拒否、出所間の均等サンプリング（新しい件から取り出す、件数不足時は全件）を `test_replay_buffer` で検査します。

## 仕様不足（#313）

次の項目は、本単位では実装せず、依存先の完了を待ちます。推測の値は置きません。

- 依存: Core adapter（盤面・合法手・特徴量。#217 の履歴付き局面）。`run_generation` を実盤面へ接続するため。
- 依存: 実対局の実行（same-compute の Rating と勝率の計測）。`evaluate` の実値を得るため。
- 依存: AI Pool の対局結果の入力口（heterogeneous AI Pool、old-generation 対局、held-out 相手、Hall of Fame）。Replay buffer の出所に実データを入れるため。
- 依存: 公式AI manifest の Registry 登録と IterationManifest への保存（#498 #500）。
- 依存: 賢者メリースライム（#16）の実呼び出し。記述子は本単位で定義済み。
- 依存: 汎用 Preset の公開（#302）。本AIとの分離は文書で定める。
- 仮の値（#313）: Replay buffer の出所ごとの上限は呼び出し側が決め、実測で定めます。既存の閾値は本文の表のとおり #313 を付けています。
