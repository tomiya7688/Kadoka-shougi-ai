# たつまき公式AI v1（Issue #337）

- 目的: かまいたち戦法の領域へ寄せつつ、強さの下限を守る公式AIの v1 を定めます。
- 状態: 実装途中（v1 の大部分を実装。#337 の完了条件の部品は実装済み。定跡の実データ・大規模な収集と学習・#323 の GUI 接続は未実施）
- 最終確認日: 2026-12-28

## 要約

たつまきは「かまいたち」戦法の領域（Territory）へ寄せる公式 AI です。候補手の強さ（駒価値の αβ 探索）に、かまいたち親和度 K の加点を上限つきで足し、強さの下限（safety floor）を下回る手を拒否します。v1 では、形状 anchor による判定、Territory State、学習データの出自と bucket・混合比、逸脱と子孫の学習データの生成、形状 anchor の学習（出現率の差）、定跡の取り込み口と Pure 定跡版、対策 Engine の集団と対策棋譜の収集、Registry 登録、リーグ対局、1 手詰めの end-to-end 試験を実装します。学習済みの分岐方策、Pure/Reference の 3 版の個体、#323 向けの詳細指標も実装します。定跡データ（canonical / branch）は本リポジトリに無いため、取り込み口と検証だけを作ります。#323 の GUI への接続は未接続です。

## 判定の流れ

1. 合法手は Core の列挙だけを使います。終局と千日手も Core の判定だけを使い、勝ちが決まる手を mate_found として即決します。
2. 各合法手を指した後の局面で、駒価値の αβ 探索（深さ・ノードは #337 暫定値）により強さを求めます。時間切れ・中断の後の手は静的評価で埋め、合法手を必ず1つ返します。
3. 親和度 K（側の anchor の一致率）から加点 `min(λ * K, 上限)` を与えます。RECOVERABLE の局面では、親和度を上げる手に復帰の加点を与えます。
4. 最善の強さから安全下限（既定 200 cp）を超えて低い手は拒否します。残りの手で OpeningScore（強さ + 加点）が最大の手を選びます。

## Territory State

| 状態 | 条件（既定の区切り） |
| --- | --- |
| CORE | K が 1.0 以上 |
| BRANCH | K が 0.75 以上 |
| OUTSIDE | 履歴に BRANCH 以上の局面が無い |
| DESCENDANT | 履歴が 60 手以上で、領域から外れた後（#337 暫定） |
| RECOVERABLE | K が 0.5 以上（領域から外れた後） |
| BROKEN | K が 0.5 未満（領域から外れた後） |
| COUNTER | 対策棋譜の bucket として使う（対策に負けた対局の CORE・BRANCH 局面。`collect_counter_samples`） |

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
  - `pure_kamaitachi_territory_v1`: 定跡なしの領域つき探索（`TatsumakiEngine`）
- 3 版の個体は `make_pure_participant` で作り、定義に合わない設定（領域の有無・定跡の指定）は拒否します。定跡の内容は config hash に入ります。定跡版の Engine は、定跡が無い局面で実対局の履歴を fallback の探索へ渡します。
- 定跡データ（canonical / branch）は本リポジトリに無いため、現行の定跡は空です。したがって `pure_kamaitachi_book_v1` と `pure_opening_specialization_kamaitachi_v1` は、実データを取り込むまで fallback と同じ動きになります（#337）。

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

| 項目 | 件数 |
| --- | --- |
| tatsumaki の勝ち（先手 2・後手 2） | 4 |
| tatsumaki の負け | 1 |
| 千日手（replay_required） | 19 |
| 先手勝ち・後手勝ちの内訳（対局の結果名） | black_win 3・white_win 2 |

- 決着した 5 局のうち 4 局が tatsumaki の勝ちで、勝率 0.8 です。ただし 5 局では統計的な有意差は言えません（片側の符号検定で p 約 0.19）。
- 千日手が 19 局と多いのは、同じ決定的な探索どうしが繰り返すためです。千日手は勝敗に数えず件数だけを報告します。
- 結論: 現行の計測は動作確認の水準です。有意な比較には、開始局面の多様化（ランダム手数の増加）、探索の決定性を崩す仕組み、局数の増加が必要です（#337 の未了項目）。

## 試験

- `tatsumaki_test`・`tatsumaki_match_test`（判定・安全下限・リーグ往復）
- `tatsumaki_learning_test`（崩れ・子孫・混合比・親和度の学習・対策の集団と対策棋譜）
- `tatsumaki_policy_test`（分岐方策の学習・保存・加点、Pure 版の個体、詳細指標）
- `tatsumaki_book_test`（定跡の取り込み・Pure 定跡版・1 手詰めの end-to-end。詰み手は総当たりの合法手から求め、たつまきの手がそのいずれかであることと、headless 対局が詰みで終わることを確かめる）

## 分岐方策の学習（逸脱・崩れ形）

- `fit_branch_policy` は、勝敗のある対局から、領域を外れた後の自分の手番の指し手を勝敗つきで数えます。対象は崩れ形・復帰・子孫の局面です。引分と未決着の対局は使いません。
- `BranchPolicy` の値は、平滑化勝率 (勝ち+1)/(対局数+2) の 0.5 からの超過を 2 倍した値です。対局数が 2 未満の手と勝率が半分以下の手は 0 です。
- Engine は `branch_policy` を設定した時だけ、逸脱後の局面で `値 × 80 cp` を加点します。安全下限は強さで判定するため、方策は下限を超えられません。
- `serialize` と `parse` で世代を保存し、旧世代へ続けて学習できます。方策の内容は個体の config hash に入ります。
- 案の比較: ニューラル方策は実データが無く検証できないため退けました。親和度の重みの再学習は指し手の良否を表せないため退けました。局面と指し手の勝敗の表は、出自を追え、少ないデータで安全側（加点 0）になるため採用しました。

## 詳細指標（#323 の入力）

- `summarize_games` は対局ログから、状態の時系列、逸脱手数の分布、復帰の成否、子孫の成績、状態ごとの重複なし局面数を集計し、`to_json` で JSON にします。
- 成績は、領域を保った対局・外れた対局・入らなかった対局に分けます。領域外の成績を専門領域の成績と混ぜません。
- 既定の anchor は平手の初期配置のため、平手開始の対局は必ず「領域に入った」扱いになります。採用率は anchor を実データで見直すまで参考値です（#337）。
- `tatsumaki_ab` は集計の最後に `detail` の行を出します。

## 完了条件の状況（#337）

| 完了条件 | 状況 |
| --- | --- |
| Territory schema・affinity model・opening attraction・safety floor・recovery | 実装済み |
| canonical / branch の取り込み | 取り込み口と検証は実装済み。実データは未作成（#337） |
| 逸脱・崩れ形の学習 | データ生成・混合比・分岐方策の学習を実装済み。実データでの学習は未実施（#337） |
| 子孫データ・対策の集団 | 実装済み。大規模な収集は未実施（#337） |
| Pure/Reference 版 | 3 版の個体を実装済み。実定跡での計測は未実施（#337） |
| League / #323 | 対局と詳細指標の出力は実装済み。GUI への接続は #323 が未実装のため未接続 |
| generic 基準との A/B | 実装と動作確認の計測まで。有意差は未確認（#337） |

## 暫定値

既定の anchor（先手の銀 3i・7i、飛 2h、角 8h と後手の対応する駒）、探索の深さ 2、ノード上限 20000、λ=200 cp、加点の上限 150 cp、安全下限 200 cp、復帰の係数 100 cp、上限 100 cp、区切り 1.0 / 0.75 / 0.5、子孫の手数 60、学習の条件（差 0.5・出現率 0.5・anchor 8 件）、対策の減点 150 / 300 / 600 cp、分岐方策の加点 80 cp と必要な対局数 2 は、いずれも #337 の暫定値です。対局で測って調整します。
