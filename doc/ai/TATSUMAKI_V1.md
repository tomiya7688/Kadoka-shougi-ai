# たつまき公式AI v1（Issue #337）

- 目的: かまいたち戦法の領域へ寄せつつ、強さの下限を守る公式AIの v1 を定めます。
- 状態: 実装途中（v1 の大部分を実装。定跡データ・対策棋譜の大規模収集・#323 の GUI は未実施）
- 最終確認日: 2026-12-24

## 要約

たつまきは「かまいたち」戦法の領域（Territory）へ寄せる公式 AI です。候補手の強さ（駒価値の αβ 探索）に、かまいたち親和度 K の加点を上限つきで足し、強さの下限（safety floor）を下回る手を拒否します。v1 では、形状 anchor による判定、Territory State、学習データの出自と bucket・混合比、逸脱と子孫の学習データの生成、形状 anchor の学習（出現率の差）、定跡の取り込み口と Pure 定跡版、対策 Engine の集団と対策棋譜の収集、Registry 登録、リーグ対局、採用ゲートの判定、1 手詰めの end-to-end 試験を実装します。定跡データ（canonical / branch）は本リポジトリに無いため、取り込み口と検証だけを作ります。#323 の GUI は未実装です。

## 判定の流れ

1. 合法手は Core の列挙だけを使います。終局と千日手も Core の判定だけを使い、勝ちが決まる手を mate_found として即決します。
1. 各合法手を指した後の局面で、駒価値の αβ 探索（深さ・ノードは #337 暫定値）により強さを求めます。時間切れ・中断の後の手は静的評価で埋め、合法手を必ず1つ返します。
1. 親和度 K（側の anchor の一致率）から加点 `min(λ * K, 上限)` を与えます。RECOVERABLE の局面では、親和度を上げる手に復帰の加点を与えます。
1. 最善の強さから安全下限（既定 200 cp）を超えて低い手は拒否します。残りの手で OpeningScore（強さ + 加点）が最大の手を選びます。

## Territory State

| 状態          | 条件（既定の区切り）                                                             |
| ----------- | ---------------------------------------------------------------------- |
| CORE        | K が 1.0 以上                                                             |
| BRANCH      | K が 0.75 以上                                                            |
| OUTSIDE     | 履歴に BRANCH 以上の局面が無い                                                    |
| DESCENDANT  | 履歴が 60 手以上で、領域から外れた後（#337 暫定）                                          |
| RECOVERABLE | K が 0.5 以上（領域から外れた後）                                                   |
| BROKEN      | K が 0.5 未満（領域から外れた後）                                                   |
| COUNTER     | 対策棋譜の bucket として使う（対策に負けた対局の CORE・BRANCH 局面。`collect_counter_samples`） |

## 学習データ（learning.hpp）

- `label_game` は対局の各局面に Territory の判定と出自を付けます。逸脱（領域から外れた手数）・崩れ形（BROKEN）・復帰（RECOVERABLE）・子孫（DESCENDANT）の bucket が付きます。
- `select_mixture` は既定の混合比（核 20・枝 20・対策 20・逸脱 15・子孫 15・領域外 10）に従って件数を選びます。データ不足は埋め合わせず、`shortfall` に報告します。
- `fit_affinity_model` は CORE の局面と OUTSIDE・BROKEN の局面の出現率の差から、側の成らない駒の（駒種・升）を anchor として学習します。`calibrate_affinity` で CORE と領域外の親和度の平均を確かめます。
- 学習の結果は生成棋譜を絶対正解としないため、採用前に別の検証データで確かめます（#337）。

## 定跡の取り込みと Pure/Reference 版（canonical_book.hpp）

- 取り込み口は TSV（名前・枝 ID・指し手の空白区切り）です。`parse_canonical_lines` と `read_canonical_file` が各手を合法手として replay し、非合法・空の項目・名前の重複を拒否します。
- `build_canonical_book` は局面ごとに候補手の信頼度（件数 / 総件数）と重み（件数）を作り、`InMemoryOpeningProvider` に入れます。
- `PureBookEngine` は定跡の合法な候補を信頼度の順に指し、無い局面は fallback の探索へ戻します（Book に依存しません）。
- Pure/Reference の名前の対応は次のとおりです（#337）。
  - `pure_kamaitachi_book_v1`: 定跡 + 領域なしの探索（`PureBookEngine` の fallback を `territory_enabled=false`）
  - `pure_opening_specialization_kamaitachi_v1`: 定跡 + 領域つきの探索（fallback を `territory_enabled=true`）
  - `pure_kamaitachi_territory_v1`: 定跡なしの領域つき探索（定跡を空にした `PureBookEngine`。同じ設定の `TatsumakiEngine` と同じ手を指すことを試験で確かめる）
- `make_pure_variant_engine` が個体名から Engine を作り、`make_pure_participant` が Registry 用の個体を作ります。個体の ID は定跡の内容と fallback 設定から決まります。
- 定跡データ（canonical / branch）は本リポジトリに無いため、現行の定跡は空です。したがって `pure_kamaitachi_book_v1` と `pure_opening_specialization_kamaitachi_v1` は、実データを取り込むまで fallback と同じ動きになります。3 版を対局で計測する作業は未実施です（#337）。

## 対策の集団（exploiter.hpp）

- `AntiKamaitachiEngine` は、領域の判定を使わずに強さを求め、強さの下限の内で「相手（たつまき）の親和度 × 減点」を引いた値が最大の手を選びます。詰みで勝つ手は優先します。
- `default_exploiter_population` は減点を 150・300・600 cp にした 3 個体です（#337 暫定）。
- `play_counter_game` と `collect_counter_samples` は、たつまきが対策に負けた対局から、領域内（CORE・BRANCH）の局面を COUNTER として集めます。大規模な収集は未実施です（#337）。

## 個体とリーグ

- `tatsumaki`（親和度あり）と `tatsumaki_generic_base`（親和度なしの同じ探索）を Registry に登録します。
- `run_tatsumaki_league` が ai_league の計画どおりに headless 対局します。
- `tatsumaki_ab`（`tools/tatsumaki/src/tatsumaki_ab_main.cpp`）は、開始局面を無作為に変えて `tatsumaki` と `tatsumaki_generic_base` を対局させ、勝敗を集計します。

## A/B 計測（generic 基準との比較）

計測条件: 開始局面を seed 7 の無作為 10 手から 12 個作り、各開始局面で先後を入れ替えた 2 局（計 24 局）。両者の 1 手のノード上限は 2000、最大 200 手。`tatsumaki_ab 12 10 2000 7` で実行しました。

| 項目                       | 件数                      |
| ------------------------ | ----------------------- |
| tatsumaki の勝ち（先手 2・後手 2） | 4                       |
| tatsumaki の負け            | 1                       |
| 千日手（replay_required）     | 19                      |
| 先手勝ち・後手勝ちの内訳（対局の結果名）     | black_win 3・white_win 2 |

- 決着した 5 局のうち 4 局が tatsumaki の勝ちで、勝率 0.8 です。ただし 5 局では統計的な有意差は言えません（片側の符号検定で p 約 0.19）。
- `tatsumaki_ab` は決着した局の勝ち数・負け数から `sign_test_p_value`（`measurement.hpp`、片側の二項検定）の p 値を出力します。有意水準の採用条件は #337 の実測後に定めます。
- 千日手が 19 局と多いのは、同じ決定的な探索どうしが繰り返すためです。千日手は勝敗に数えず件数だけを報告します。
- 結論: 現行の計測は動作確認の水準です。有意な比較には、開始局面の多様化（ランダム手数の増加）、探索の決定性を崩す仕組み、局数の増加が必要です（#337 の未了項目）。

## 採用ゲート（#428・実装詳細 v3）

- `judge_specialist_adoption`（`adoption_gate.hpp`）は、専門領域の中だけで、たつまきと同予算の汎用対照を直接対局させた結果から、採用（Adopt）・据え置き（Hold）・不採用（Reject）を決める純粋関数です。対局の実行や盤面の特徴量は含みません。
- 判定の順序は次のとおりです。
  1. 判定に領域外の局面が混ざっていれば Reject（領域外の fallback の勝率を専門領域の成績と混ぜない、#428）。
  1. 予算（ノード上限）が違えば Reject。
  1. 安全下限の違反が 1 つでもあれば Reject（戦法への忠誠が勝利より上になるのを防ぐ、#337）。
  1. 決着局数（勝ち + 負け）が `min_decided_games` 未満なら Hold。
  1. 専門側が勝ち越し、片側の符号検定の p 値が `alpha` 以下なら Adopt。
  1. 汎用対照が勝ち越し、その p 値が `alpha` 以下なら Reject（有意に劣る）。
  1. それ以外は Hold（有意差がない）。引き分け・千日手は判定に使わず、報告だけに使います。
- 既定値（いずれも #337 暫定。実測後に定めます）: `min_decided_games` = 100、`alpha` = 0.05。

| 退けた案                | 退けた理由                                                     |
| ------------------- | --------------------------------------------------------- |
| 勝率の閾値（例 55%）だけで採用する | 有意性を見ないため、少ない局数で偶然の勝ち越しを採用しうる。#428 は勝率のみで設計変更を正当化しないとしている |
| 領域外も含めた全体の勝率で比べる    | 領域外の fallback の結果が混ざり、専門領域の性能を測れない（#428）                  |
| 両側検定にする             | 採用は専門側の片側の勝ち越しで判断する。劣化は汎用対照側の片側検定（Reject の分岐）で別に検出する      |
| 多重比較の補正をする          | 採用の回数が少ない段階では過剰。複数の区切りを試す段階になってから検討する                     |

## 試験

- `tatsumaki_test`・`tatsumaki_match_test`（判定・安全下限・リーグ往復）
- `tatsumaki_learning_test`（崩れ・子孫・混合比・親和度の学習・対策の集団と対策棋譜）
- `tatsumaki_test` には `sign_test_p_value` の試験（0 勝 0 敗、5 勝 0 敗 = 1/32、4 勝 1 敗 = 6/32、0 勝 5 敗 = 1.0）を含みます。
- `tatsumaki_test` の `test_adoption_gate` は、採用・不採用・据え置きの各分岐、領域外・予算違い・安全違反の拒否、区切りの範囲外の例外を確かめます。
- `tatsumaki_book_test`（定跡の取り込み・Pure 定跡版・Pure/Reference の 3 個体の Registry 登録・1 手詰めの end-to-end。詰み手は総当たりの合法手から求め、たつまきの手がそのいずれかであることと、headless 対局が詰みで終わることを確かめる）

## 未実装（#337 の完了条件）

- canonical / branch の定跡データ：取り込み口と検証のみ。データは未作成のため、取り込みの実行はしていません。
- 逸脱・崩れ形の学習：学習データの生成と混合比は実装済み。学習器による方策の学習は未実装です。
- 親和度の学習：出現率の差による anchor の学習のみ。実データでの再推定は未実施です。
- 対策の集団：個体と棋譜の収集関数は実装済み。大規模な収集と対策の再学習は未実施です。
- Pure/Reference 版：3 版の Engine と Registry 用の個体は実装済みです。定跡データの取り込み後に、3 版を同条件で対局して計測する作業は未実施です。
- 採用ゲートの実測：`judge_specialist_adoption` は実装済みです。同条件の未学習評価で領域内の直接対局を集め、既定値（100 局・0.05）を実測後に定めるのは未実施です（#337）。
- #323 の GUI 連携：#323（League GUI / Ranking Dashboard）が未実装のため、依存先が無く未実施です。

## 暫定値

既定の anchor（先手の銀 3i・7i、飛 2h、角 8h と後手の対応する駒）、探索の深さ 2、ノード上限 20000、λ=200 cp、加点の上限 150 cp、安全下限 200 cp、復帰の係数 100 cp、上限 100 cp、区切り 1.0 / 0.75 / 0.5、子孫の手数 60、学習の条件（差 0.5・出現率 0.5・anchor 8 件）、対策の減点 150 / 300 / 600 cp、採用ゲートの決着局数 100 と有意水準 0.05 は、いずれも #337 の暫定値です。対局で測って調整します。
