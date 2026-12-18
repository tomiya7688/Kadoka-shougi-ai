# 砂漠のおてんば姫 v1

- 状態: 実装中（区切り1〜5 を実装。リーグとの接続は #428 に依存）
- 最終確認日: 2026-12-18
- 対象 Issue: [#304](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/304)
- 欠落リスト: [sabaku.md](../development/gap_lists/sabaku.md)

## 要約

砂漠のおてんば姫は、Student of Games 思想（guided search、self-play、game-theoretic reasoning）を主軸に、Kadoka が継続的に学習・探索・調整する公式 AI です。v1 の区切り1では、構成 manifest（raw 層）と、既存の αβ 反復深化探索と玉安全度評価を使う最小の実行可能 AI を実装します。学習、自己対局、checkpoint、AI Pool 登録、benchmark、継続改善 loop は後続の区切りです。

## 完了条件と実装場所

| 完了条件（#304） | 区切り | 実装場所 | 状態 |
| --- | --- | --- | --- |
| 公式 AI manifest | 1 | tools/sabaku_otenba/src/sabaku_otenba.cpp（build_manifest） | 実装済み（テスト: kadoka_sabaku_otenba_test） |
| baseline model/search/training 構成 | 1（search と evaluation）、学習は後続 | tools/sabaku_otenba/src/sabaku_otenba.cpp（choose_move） | 探索・評価は実装済み。training は未実装（依存: #428） |
| checkpoint pipeline | 2 | tools/sabaku_otenba/src/sabaku_otenba.cpp（save_sabaku_checkpoint / load_sabaku_weights） | 保存・読込と互換性検査は実装済み（テスト: kadoka_sabaku_otenba_test）。重みを評価に使う接続は未実装（依存: #428） |
| AI Pool 登録 | 3 | tools/sabaku_otenba/src/sabaku_otenba.cpp（build_participant / register_sabaku_otenba） | 実装済み（テスト: kadoka_sabaku_otenba_test）。ai_league には登録表が無いため、kadoka_best の ParticipantRegistry に登録する |
| benchmark | 4 | tools/sabaku_otenba/src/sabaku_otenba.cpp（run_fixed_benchmark） | 固定条件（手数上限・探索深さ・ノード上限、時間制限なし）の対局で実装済み（テスト: kadoka_sabaku_otenba_test）。時間切れ依存は「依存: リーグ対局の時間切れ（番号未確認）」。exploitability 系指標は未実装 |
| 継続改善 loop | 5 | tools/sabaku_otenba/loop.py（run_loop、select_training_games、LoopSettings） | N局ごとの学習、学習データの元の選択（リーグ全体・自分の対局・自動・ランダム混合）を実装済み（テスト: sabaku_otenba_loop_test）。対局の接続と符号化・learning_core の呼び出しは依存: #428 |

## 区切り1の仕様

- 探索: `kadoka::alpha_beta::AlphaBetaSearch` の反復深化αβ探索。葉の評価は `KingSafetyEvaluator`（駒の価値と玉安全点）。
- 予算: 深さ（既定3）、ノード上限（既定1000000）、時間上限（任意）。0 以下は invalid_argument。
- 出力: 着手（合法手が無ければ空）、trace（完了深さ、ノード数、評価値、seed、停止理由）。
- 停止理由: `no_legal_move`（合法手なし）、`depth_completed`（目標深さまで完了）、`budget_exhausted`（予算切れ。深さ1が完了しなければ着手は空）。
- seed: 探索は決定的なので結果に影響しません。trace に記録するだけです（学習の区切りで使います）。
- manifest: 層 raw、package_version `sabaku_otenba-v1`、components に search（alpha_beta_iterative_deepening）と evaluation（king_safety_v1_1）、model に評価関数の識別子（学習重みが無いため。raw 層の model 必須に合わせる）。

## 依存と未決定

- 依存: 共通部分（リーグ対局の時間切れ、番号未確認）。区切り1では時間上限を探索の内部上限としてのみ使い、リーグの時間切れ処理には接続しません。
- 依存: 共通部分（駒損と玉の安全度のコマンド、番号未確認）。区切り1は既存の KingSafetyEvaluator を使うので、新しいコマンドには依存しません。
- 依存: #217（履歴付き局面、千日手の探索統合）。区切り1では履歴を使いません。
- 依存: #428（リーグ対局からの学習ループ）。学習、checkpoint、継続改善 loop の前提です。
- 正本: 思想の重なる #219 の内容は、本書を正本とします（#219 側に「正本: #304」を書く作業は未実施）。

## 判断記録（区切り2・3）

- AI Pool の区分: 公式AIの区分は ParticipantKind に無い。精度を変えず既存区分を増やさないため、experimental（実験個体）として登録する。公式区分の追加は設計の変更なので、主担当の承認事項として残す。
- 同じ設定の再登録は Registry の重複拒否で失敗させる（個体IDは設定から決まるため。黙って上書きしない）。
- checkpoint: training_config_hash は探索予算から作った manifest の config_hash、dataset_version は呼び出し側が指定する。学習重みは評価に未接続（#428 の学習が必要）。

## 判断記録

欠落リスト節 6 のとおりです。区切り1で決めたことは次のとおりです。

- 評価関数は KingSafetyEvaluator を使う（MaterialEvaluator より玉安全度を見るため精度が高い側を選ぶ）。
- manifest の layer は raw。学習重みが無いので model は評価関数の識別子にする。
- 停止理由は合法手の有無を先に見る。予算切れで深さ1が完了しない時に no_legal_move と誤報告しないため。

## 区切り4・5 の判断記録

- benchmark の比較相手: 駒の価値のみの評価（MaterialEvaluator）を同じ探索深さで指す。精度の比較として固定条件で測る。
- benchmark の手数上限は引き分け扱い。手が無い側は詰みで負け（将棋に手詰まりは無い）。
- 継続改善 loop: 入口命令は run_loop（全 AI 共通）。学習 N 局と学習データの元は LoopSettings（AI 固有）。自動選択の閾値 AUTO_OWN_MIN_GAMES は仮値（#304）。
- 依存: #428（対局の棋譜を学習サンプルへ符号化する処理と、learning_core の train 呼び出し。train_fn と play_games として注入する）。
- 依存: リーグ対局の時間切れ（番号未確認）。区切り4・5 は時間制限を使わない。
- 依存: 駒損と玉の安全度のコマンド（番号未確認）。区切り1〜5 では既存の KingSafetyEvaluator を使うため、新しいコマンドには依存しない。
- GUI（D-55・D-56・D-58、#98・#99・#323）は本区切りの範囲外。
