# トラップネズミ（#307）罠の候補生成・評価・安全フィルタ・重み更新 v1

- 目的: 強い手の候補から「この相手に最も嫌な手」を選ぶ罠の仕組みを、純粋ロジックの段階1として定義します。
- 状態: v1 仕様（段階1を実装済み。段階2は相手応手分布の予測まで実装済み。League 登録と基礎エンジン接続は未完了）
- 最終確認日: 2026-12-22
- 承認: 主担当 / 承認日: 2026-12-22
- 関連: [AI 手法カタログ #205](../ai_catalog/ISSUES_356-302.md)、[汎用 Preset #302](../ai_catalog/ISSUES_356-302.md)、[賢者メリースライム #16](../ai_catalog/ISSUES_251-203.md)、[危険度を重視する探索戦略](../training/RISK_SEARCH_STRATEGY_V1.md)、[逃げ恥（#376）の Fear Lab](FEAR_LAB_V1.md)

## 要約

トラップネズミは、まず基礎エンジンで強い手を読み、その中から相手の応手分布に対して期待値が高い手を罠として選ぶ公式 AI の親設計です。罠は次の条件を満たす時だけ採用します。

- 詰み誘発・深い探索で否定された候補は選ばない。
- 基礎評価の最悪の低下が許容上限を超える候補は除外する。
- 相手予測の信頼度が低い時は罠を取り消し、基礎評価最大の手（baseline）へ戻す。

効用は `基礎評価 + 信頼度つきの利得 - 悪化の罰則` とします。評価の重み・閾値は固定の推測値ではなく、リーグ対局の成績から `update_trap_weights` で更新する入口として持ちます。段階1で実装したのは、候補生成・効用・安全フィルタ・先後反転・重み更新の純粋ロジックと、その試験です。

## 対象と対象外

| 項目                                 | 扱い                                            | 根拠                                 |
| ---------------------------------- | --------------------------------------------- | ---------------------------------- |
| 罠の候補生成（窓・上限・除外）                    | 実装（段階1）                                       | Issue #307 の Trap / Exploit Search |
| 効用・安全フィルタ・baseline への取消            | 実装（段階1）                                       | Issue #307 の Safe Exploitation     |
| 先後反転・終局・空候補・同点の扱い                  | 実装（段階1）                                       | 段階1の試験観点                           |
| 重みの更新関数（リーグ成績による入口）                | 実装（段階1）。学習の実行は未実装                             | 数値を自動調整可能にする方針                     |
| 強い手の読み（探索本体）との接続                   | 段階2で純粋な接続処理（`trap_pipeline`）まで実装。探索本体の呼び出しは後続 | 純粋ロジックに限定する                        |
| 相手の応手分布の予測（General Opponent Model） | 段階2で実装（`opponent_model`）。段階1の入力も同じ形           | 学習基盤が要る                            |
| 学習基盤・League 登録・Expert I/F          | 未完了（下の未完了節）                                   | 依頼の段階1の範囲外                         |

## 構成

- `tools/trap_mouse/include/kadoka/trap_mouse/trap_mouse.hpp` と `src/trap_mouse.cpp`: 候補・重み・選択結果の型、候補生成、先後反転、罠の選択、重み更新。
- `tests/trap_mouse_test.cpp`: 段階1の試験（CTest 名 `kadoka_trap_mouse_test`）。
- `CMakeLists.txt`: ライブラリ `kadoka_shogi_trap_mouse` とテストの追記のみ。

## 入力と評価の定義

値はすべて手番側から見て高いほど良い評価とします。保存時の視点が後手番の時は `orient_candidates` で符号を揃えてから渡します。

| 用語                    | 定義                                                        |
| --------------------- | --------------------------------------------------------- |
| 基礎評価（robust_value）    | 基礎エンジンが相手最善で応じた時の評価                                       |
| 応手分布（replies）         | 相手の応手ごとの評価と予測確率。確率の合計は 1（応手が無い候補は終局または応手なし）               |
| 利得（exploit_gain）      | 応手分布の期待値 - 基礎評価。応手が無い候補は 0                                |
| 最悪評価（worst_value）     | 応手の中で最も悪い評価。応手が無い候補は基礎評価                                  |
| 悪化幅（failure_downside） | max(0, 基礎評価 - 最悪評価)                                       |
| 信頼度ゲート（gate）          | 信頼度が低い閾値未満なら 0、高い閾値以上なら 1、間は線形                            |
| 効用（utility）           | 基礎評価 + gate × exploit_weight × 利得 - downside_weight × 悪化幅 |

## 選択の手順

1. 入力と信頼度と重みを検証する。不正な値は invalid_argument にする。
1. 詰み誘発（induces_forced_loss）または深い探索で否定（refuted_by_deep_search）の候補を対象外にする。
1. 対象の中で基礎評価が最大の候補を baseline とする。同点は入力の順で先に出た候補。
1. 最悪評価の低下（baseline の基礎評価 - 候補の最悪評価）が許容上限（max_robust_drop）を超える候補を除外する。baseline は除外しない。
1. gate が 0 なら baseline を選ぶ（罠の取消）。
1. 残りの候補で効用を求め、最大の候補を選ぶ。同点は入力の順で先に出た候補。
1. 候補が無い、または全て対象外なら、選べる手が無いことを返す。

## 段階1の仮の値と更新

段階1の既定値（`TrapWeights`・`TrapGenerationConfig`・`TrapTuningConfig`）は仮の値で、各フィールドの行に Issue 番号 #307 を書いています。これらの値はリーグ対局の結果で更新する対象です。固定の推測値を最終仕様とはしません。

重みの更新（`update_trap_weights`）は次の規則です。対局数が `min_samples` 未満なら変えません。以上なら、次の式で動かし、範囲内に収めます。

- exploit_weight += learning_rate × ((平均利得 - 目標利得) - (失敗率 - 目標失敗率))
- downside_weight += learning_rate × (失敗率 - 目標失敗率)

利得が目標に届かないと相手利用を強め、失敗率が目標を超えると相手利用を弱めて罰則を強めます。段階2では、同じ失敗率から最悪評価の低下の許容上限（max_robust_drop）と信頼度の閾値（confidence_low・confidence_high）も更新します（下の段階2の節）。

## 段階2: 相手応手分布の予測（General Opponent Model）

- 目的: 局面ごとの相手の応手の観測を学習し、合法応手の確率と信頼度を予測します。段階1の `ReplyEvaluation::probability` へ渡す値を作ります。
- 実装: `tools/trap_mouse/include/kadoka/trap_mouse/opponent_model.hpp` の `OpponentModel`、`serialize_opponent_model`、`deserialize_opponent_model`。
- 承認: 主担当 / 承認日: 2026-12-22

予測は二段の平滑化です。全体の応手ごとの観測数に +1 のラプラス平滑化をかけた分布を事前分布とし、局面の観測数を `prior_strength` 件分の仮の観測として事前分布へ加えて正規化します。合法応手だけで正規化するので確率の合計は 1 になり、合法手に無い応手の観測は予測に入りません。信頼度は `局面の観測数 / (局面の観測数 + confidence_scale)` とし、観測が無い局面は 0 になります。

- 決定: 局面キーは呼び出し側が与える文字列とし、空・タブ・改行・非ASCIIは拒否する（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 学習の入力は `observe(局面, 応手, 件数)` の観測件数とし、件数 0 は拒否する（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 既定値 `prior_strength = 2.0`、`confidence_scale = 20.0` は仮の値（#307）で、リーグ対局の評価で調整する（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: checkpoint は `kadoka.trap_mouse.opponent_model.v1` のタブ区切りテキストで、`C`（設定）と `O`（局面・応手・件数）の行を持つ。LF 改行を必須とし、同じ学習状態からは同じ文書を作る（承認: 主担当 / 承認日: 2026-12-22）。

## 段階2: 公式個体の登録とリーグ集計

- 目的: リーグ対局の罠の結果を `TrapLeagueStats` に集計し、公式トラップネズミを共通 AI Pool（`ParticipantRegistry`）へ登録します。
- 実装: `tools/trap_mouse/include/kadoka/trap_mouse/trap_league.hpp` の `aggregate_trap_league_stats`、`TrapMouseManifest`、`trap_config_hash`、`make_trap_mouse_participant`、`register_trap_mouse`（ライブラリ `kadoka_shogi_trap_mouse_league`）。
- 承認: 主担当 / 承認日: 2026-12-22

集計の決定:

- 決定: 罠を採用しなかった対局は成績に入れない。`sample_count` は罠を採用した対局数とする（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: `mean_exploit_gain` は罠の手の実現評価から同局面の baseline の評価を引いた値の平均、`trap_failure_rate` は罠が裏目に出た割合とする（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 採用0件の成績は 0 とし、重み更新は対局数の下限で動かない（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 1局の記録は `collect_trap_match_record` で作る。baseline は採用候補の基礎評価が最大の候補（同点は先）とし、利得は実現評価から baseline の基礎評価を引いた値、失敗は利得が負の時とする（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 棋譜から読んだ相手の応手は `ingest_kifu_observations` で予測器へ投入する。全件が通った時だけ反映し、1件でも不正なら予測器は変えない（承認: 主担当 / 承認日: 2026-12-22）。

公式個体の決定:

- 決定: 個体は種別 `experimental`、family `trap_mouse`、model_id `kadoka_trap_mouse`、層 `integrated` とする。種別と層は、リーグで確認した後に見直す（#307）（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 罠・候補・自動調整・相手予測の設定を `trap_config_hash` で hash し、個体の `search_config_hash` に入れる。設定が変われば別の個体 ID になる（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 対局運用と持ち時間の hash は呼び出し側が sha256 形式で渡す（承認: 主担当 / 承認日: 2026-12-22）。

## 段階2: 基礎エンジンとの接続

- 目的: 基礎エンジンの強い手の候補（保存時の視点）と相手応手分布の予測を、罠の選択へ渡す順序にまとめます。
- 実装: `tools/trap_mouse/include/kadoka/trap_mouse/trap_pipeline.hpp` の `make_reply_distribution`（予測と応手評価の組み合わせ）と `choose_trap_move`（先後の揃え → 詰み誘発・否定の除外と窓・上限の絞り → 罠の選択）。
- 承認: 主担当 / 承認日: 2026-12-22

決定:

- 決定: 接続処理は純粋ロジックとし、探索本体への依存を持たない（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 結果の `decision.index` は、絞った後の候補の並び（`TrapMoveResult::candidates`）の添字とする（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 根の手ごとの基礎評価と応手後の評価は `AlphaBetaSearch::evaluate_root_replies` で求める。基礎評価は相手の手番の子を深さ `max_depth - 1` で読んだ相手最善の値、応手後の評価は子の各合法応手の後を深さ `max(0, max_depth - 2)` で読んだ値とする（承認: 主担当 / 承認日: 2026-12-22）。`search` の振る舞いは変えない。
- 未完了（#307）: 根の評価を `TrapCandidateInput` へ変換し、相手予測と組み合わせて `choose_trap_move` へ渡す接続は後続。

## 段階2: 許容上限と信頼度の閾値の自動調整

- 目的: 段階1で固定だった `max_robust_drop` と信頼度の閾値（`confidence_low`・`confidence_high`）を、リーグ対局の失敗率で `update_trap_weights` が更新できるようにします。
- 実装: `TrapTuningConfig` に `max_robust_drop_min/max` と `confidence_min/max` を追加し、`update_trap_weights` の処理を拡張しました。
- 承認: 主担当 / 承認日: 2026-12-22

更新式（`learning_rate` は重みと閾値で共通。`failure_error = 失敗率 - 目標失敗率`）:

- max_robust_drop += learning_rate × (-failure_error)。失敗率が目標より高ければ狭め、低ければ広げる。
- confidence_low と confidence_high は、それぞれ += learning_rate × failure_error。失敗率が目標を超えると閾値が上がり、罰則の代わりに罠の取消が増える。

決定:

- 決定: 利得（mean_exploit_gain）は閾値の更新に使わず、失敗率だけで許容上限と閾値を動かす。利得は相手利用の重みだけに効かせる（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 両閾値は同じ量だけ動かし、同じ範囲へ収める。これで confidence_low \<= confidence_high は更新で崩れない（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 範囲（`max_robust_drop_min/max`・`confidence_min/max`）と刻み幅は仮の値（#307）で、リーグ対局の結果で見直す（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 対局数が `min_samples` 未満なら、許容上限と閾値も変えない（承認: 主担当 / 承認日: 2026-12-22）。

## 段階2: 予測精度の held-out 評価と事前強さの調整の入口

- 目的: 相手応手分布の予測が未知の棋譜でどれだけ当たるかを held-out の標本で測り、リーグ対局の観測を増やすたびに事前強さ（`prior_strength`）を自動で選び直せる入口を作ります。
- 実装: `tools/trap_mouse/include/kadoka/trap_mouse/trap_league.hpp` の `is_holdout_sample`、`evaluate_holdout_prediction`、`select_prior_strength`、`HeldoutReply`、`HoldoutScore`、`kHoldoutProbabilityFloor`（ライブラリ `kadoka_shogi_trap_mouse_league`）。
- 承認: 主担当 / 承認日: 2026-12-22

決定:

- 決定: held-out の分割は番号の決定的な分割（`sample_index % holdout_every == 0` を held-out）とする。乱数を使わないので、同じ棋譜からは同じ分割になる（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 予測精度の指標は、実際の応手の予測確率の負の対数の平均（`mean_log_loss`、小さいほど良い）、最大確率の応手の一致率（`top1_accuracy`）、信頼度の平均とする（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 実際の応手の確率が0に近い時の対数の発散を防ぐため、確率を `kHoldoutProbabilityFloor`（1e-6、仮の値 #307）で下から切る（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: `select_prior_strength` は候補の事前強さごとに学習し直し、held-out の平均負対数尤度が最小の候補を選ぶ（同点は先）。候補の値は呼び出し側が渡す仮の値とし、リーグ対局の観測の増加に合わせて選び直す（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 不正な標本（合法応手が空、実際の応手が合法応手に無い）と空の held-out は拒否する（承認: 主担当 / 承認日: 2026-12-22）。

未完了（#307）: held-out の相手での実測、対局結果による自動調整の定期実行、`select_prior_strength` の候補範囲の見直し。

## 欠落リスト（段階1の決定事項と未決の項目）

段階1で主担当の承認のもと決めた仕様は次のとおりです。承認日は 2026-12-22 です。

- 決定: 効用の式は `基礎評価 + 信頼度つき利得 - 悪化の罰則` の線形式とする。固定の式を最終仕様とはせず、重みは更新関数で調整する（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 詰み誘発と深い探索の否定は、効用に関係なく必ず除外する。信頼度が低い時は罠を取り消し baseline へ戻す（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 悪化の許容は baseline の基礎評価との差で測り、baseline 自身は除外しない（承認: 主担当 / 承認日: 2026-12-22）。
- 決定: 段階1の数値は仮の値として #307 を付ける。更新は対局数の下限を設けてばらつきで動かさない（承認: 主担当 / 承認日: 2026-12-22）。

未決（段階2以降で扱う）:

- 段階2で実装済み: 相手の応手分布を予測する General Opponent Model と checkpoint（上の段階2の節）。棋譜からの観測の投入は段階2で入口を実装済み。予測精度の評価の入口は実装済み（下の held-out の節）。未完了: 実際の相手での実測。
- 段階2で実装済み: 公式個体の AI Pool 登録と、リーグ対局から `TrapLeagueStats` を集計する関数（上の段階2の節）。段階2で入口を実装済み（`collect_trap_match_record` と `ingest_kifu_observations`、試験は固定の結果）。未完了: 対局を実行して結果を渡すループへの組み込み（#307）。
- 段階2で純粋な接続処理を実装済み（上の段階2の節）。段階2で実装済み: 探索側で根の手ごとの基礎評価と応手後の評価を求める `evaluate_root_replies`（上の接続の節）。未完了: その評価を候補へ変換する部分（#307）。
- 段階2で実装済み: max_robust_drop と信頼度の閾値の自動調整（上の段階2の節）。未完了: 対局結果による目標値（`target_failure_rate`）の見直しと、Adaptive risk（優勢・劣勢・時間切迫による許容量の変更）。
- 未完了: Adaptive risk（優勢・劣勢・時間切迫による許容量の変更）。
- 未完了: 賢者メリースライム向け Expert I/F と、汎用 Opponent Modeling preset との分離の実装。
- 未完了: trap failure と worst-case regression の監視、held-out 相手での検証、baseline 比の exploit gain の対局測定。

## 試験

`kadoka_trap_mouse_test` は次を検証します。

- 候補生成: 窓の外・詰み誘発・否定済みの除外、上限件数、同点の順、空入力、不正な窓と上限。
- 選択: 高信頼で罠を採用、低信頼で取消、中間信頼で重み付け、許容低下の超過で除外、詰み誘発と否定済みが選ばれないこと、同点は先の候補、終局（応手なし）は罠にならないこと、空候補と全除外、不正な入力の拒否。
- 先後反転: 後手番で基礎評価と応手評価の符号が反転し、2回で元に戻ること。
- 重み更新: 対局数不足で不変、刻みの値、失敗率超過で相手利用が下がること、上限での頭打ち、不正な入力の拒否。
