# かたいやつ（Katai）Full Engine v1

- 目的: 既存の部品（αβ探索・応手の危険度・Score Fusion・MoveSelector）を接続し、公式 AI「かたいやつ」として USI で対局できる着手選択を定めます。
- 状態: 実装済み（第1段）。残りは欠落リストの「未了」に記録します。
- 最終確認日: 2026-12-18
- 関連 Issue: #200（本体）、#15（親。BadMoveEvaluator と safety / least-bad helper）、#198・#199（学習 Evaluator と Katai 用 Fusion）、#201（防御性能の Profile）、#298〜#300（安全性・危険手除外）、#498（接続仕様レビュー）
- 欠落リスト: [katai](../development/gap_lists/katai.md)

> 要約: かたいやつは「最善手の最大化」ではなく「危険手の除外」を主目的にします。合法手ごとに、相手の応手の評価から危険度（最悪ケースまたは CVaR）を求め、通常値（αβ探索）と統合します。根の評価から大きく悪化する手を危険手として外し、安全な手の中から選びます。全手が危険なら投了せず、危険度が最も良い手（least-bad）を返します。相手に応手が無い手（詰み）は証明勝ちとして最優先します。

## 1. 基本パイプライン（実装）

```text
Position
  → 合法手の生成（kadoka::shogi::generate_legal_moves）
  → 合法手が0件なら no_legal_move（bestmove resign）
  → 合法手が1件なら only_move
  → 合法手ごと:
      相手の応手 → 応手後の評価（根の手番側の視点）→ 危険度（RiskSearchStrategy: 最悪 または CVaR）
      深さ2以上: 相手番の αβ 探索で通常値を求める（詰みを示せば proof_win）
  → Score Fusion（WeightedFusion: 危険度を重み1、通常値を normal_weight で統合）
  → 危険手の除外（根の評価 − unsafe_loss より悪化した手）
  → 証明勝ちがあれば proof_win
  → 安全な手があれば、通常値の大きい順に並べて ArgmaxSelector（同点は通常値の大きい手）
  → 安全な手が無ければ least_bad（全候補のうち統合スコア最大）
  → KataiDecision（手・理由・候補ごとの報告）
```

- 理由の値: `proof_win` / `only_move` / `safe` / `least_bad` / `no_legal_move`。
- 通常値は、安全候補同士の tie-break に使います（既定の normal_weight は 0）。#200 の「normal value は補助に限定可能」に従います。

## 2. 設定（KataiConfig）

| 項目 | 既定 | 意味 |
| --- | --- | --- |
| depth | 2 | 通常値の探索の深さ。2以上で相手番の αβ 探索を行う（1 は静的評価） |
| node_limit | 100000 | 通常値の探索ノード上限 |
| cvar_alpha | 空（最悪ケース） | 値があれば CVaR の悪い側の割合（0より大きく1以下） |
| normal_weight | 0 | 通常値の統合重み（0以上の有限値） |
| unsafe_loss | 300 | 根の評価から、これを超えて悪化する手を危険手とする閾値。仮の値 #200（#15 の BadMoveEvaluator で置き換える） |
| score_scale | 100 | 統合前に評価値を割る尺度（正の有限値） |

- 不正な設定は std::invalid_argument で拒みます（検査 `test_invalid_config_throws`）。
- USI の setoption: `Depth`（1〜8）、`NodeLimit`。go の `depth` と `nodes` で一時的に変えられます。

## 3. 証明勝ちと推定攻撃の区別

- 証明勝ち（proof_win）: 相手に合法手が無い（詰み）、または根の手番側の探索で相手の詰みが読み切れた（詰み点が、手数 100 以内）手です。
- 推定攻撃: 証明勝ちでない手の通常値と危険度です。危険度と統合の対象で、証明勝ちとは扱いません。

## 4. 完了条件と実装場所

| Issue #200 の完了条件 | 状態 | 実装場所 |
| --- | --- | --- |
| 1局通して対局可能 | 一部（USI で startpos・sfen・指し手列から bestmove を返す。時間管理は共通部分の依存） | tools/katai/src/katai_usi.cpp、tools/katai/main.cpp |
| #15 evaluator 接続 | 未了（BadMoveEvaluator は未実装）。第1段は αβ の評価関数と unsafe_loss（仮の値 #200）で代用 | tools/katai/src/katai_selector.cpp（evaluate_candidate） |
| RiskSearchStrategy 接続 | 完了（最悪・CVaR の選択） | katai_selector.cpp（make_risk_strategy） |
| Score Fusion 接続 | 完了（汎用 WeightedFusion。Katai 専用 Fusion は #199） | katai_selector.cpp（fuse_candidate） |
| least-bad fallback | 完了（全手危険時に投了せず、危険度最良を返す） | katai_selector.cpp（choose_move の least_bad） |
| USI 統合 | 完了（usi・isready・usinewgame・setoption・position・go・stop・quit） | katai_usi.cpp |
| AI Package 化 | 完了（第2段）。manifest（kadoka.best_manifest.v1、層 full、構成要素 3 件）と権限・資源（CPU 1・RAM 64MB）を作る。既定拒否の方針を作れる。強制する OS backend は未実装のため、拒否の強制を要求する（依存）。Model Hub metadata は未了 | tools/katai/src/katai_package.cpp、tests/katai_selector_test.cpp |
| league participant 化 | 完了（登録 API と対局カード）。league の実対局（USI 起動と結果の集計）は共通部分の依存 | tools/katai/src/katai_package.cpp（register_katai、katai_league_schedule） |
| deterministic smoke test | 完了（同一入力の決定性、証明勝ち、詰み、least-bad、不正設定、USI 応答） | tests/katai_selector_test.cpp |
| doc | 完了（本文書） | doc/ai/KATAI_FULL_ENGINE_V1.md |
| #201 防御性能 Profile・Champion gate | 一部（指標、固定 benchmark 8 局面、対局記録から Elo・生存手数・千日手率、汎用 gate への接続、regression report）。残件は 6 節 | tools/katai/src/katai_profile.cpp、tools/katai/include/kadoka/katai/katai_profile.hpp |
| #379 勝ち変換（強制勝ち） | 完了（相手の全応手の後に詰ませる手がある手を強制勝ちとし、辞書順の第2段で優先） | tools/katai/src/katai_selector.cpp（evaluate_candidate、select_lexicographic） |
| seed の USI 設定 | 完了（setoption name RandomSeed value N／none） | tools/katai/src/katai_usi.cpp |

## 5. 依存と未了（欠落リストへ記録）

- 依存: #15 の BadMoveEvaluator（badness・risk・collapse・confidence）。unsafe_loss の仮の値 #200 を、この判定に置き換えます。
- 依存: #199 の Katai 用 Badness / Risk / Collapse Score Fusion。現在は汎用の WeightedFusion を使います。
- 依存: 共通部分（リーグ対局の時間切れ、駒損と玉の安全度のコマンド）。go の movetime・時間管理は未実装です。時間の上限は SearchOptions の time_limit_ms で後から渡せます。
- 第2段で実装: #379 の辞書順（selection_mode = lexicographic。閾値 lex_epsilon は仮の値 #379）。
- 未了: #379 の残り（勝ち変換の強制勝ち検出と、判断圧力の定義の実測）。
- 未了: #201 の防御性能の Profile と Champion 昇格の判定。採用条件の閾値は実測後に定義します（#200）。
- 第2段で実装: random_seed の抽選（NearBestRandomizer、局面ごとに seed から作り直す）、manifest への保存と復元、USI の RandomSeed。
- 未承認: #498 の接続仕様レビューは未承認のまま進める。この設計の承認欄は空。
- 完了（#201）: benchmark の種類（王手が続く・一見安全だが反駁がある・勝勢だが踏み込みに危険を追加。各局面は既存の合法手判定と選択結果で確かめる）。
- 完了（#201）: 対局記録の形式（GameRecord）と、千日手率・生存手数の計算（digest_game、attach_game_records）。定義は 5.1 節。
- 完了（#201）: evaluate_champion_gate との統合（to_evaluation_summary、make_katai_gate_input、evaluate_katai_gate）。定義は 5.2 節。
- 未了（#201）: gate の閾値（最少対局数・最少得点率 0.5・最少測定数）の実測。過剰防御率と千日手率の上限（絶対値の条件。汎用 gate は悪化幅しか持たない）。
- 未了（#201）: 実際の対局を回す league 側（USI の起動と GameRecord の収集）。共通部分の依存。
- 未了（#379）: 判断圧力の定義の実測。
- 未了: 仮の値 `unsafe_loss = 300` は #200 の参照。実測で閾値を決めるまで仮です。

### 5.1 対局記録と千日手率・生存手数（#201）

- 記録（GameRecord）: 開始局面（空なら平手）、先手から順の USI の指し手列、先手視点の結果、評価対象が先手だったか。
- 指し手数: 記録の指し手の数。非合法手を含む記録は拒否します。
- 千日手: 終局局面が同一局面の4回目なら千日手です（連続王手の反則を含む。shogi::adjudicate_repetition の判定に従う）。
- 千日手率 = 千日手の対局数 / 対局数。生存手数 = 記録した全対局の指し手数の平均（勝ち負けで分けない単純平均）。
- 対局数が0なら、両方とも未測定（空）です。Elo は同じ記録の勝ち・負け・引き分けから求めます。

### 5.2 Champion gate との統合（#201）

- 評価対象の集計（EvaluationSummary）は、to_evaluation_summary で作ります。対局数と勝ち・負け・引き分けは対局記録から、指標は測定済みのものだけを入れます（危険手率・壊滅率・過剰防御率・強制勝ち率・千日手率）。
- rating は呼び出し側が与えます（既定値は仮に置かず、league の rating_store の値を使う）。
- 判定は make_katai_gate_input の条件で行います。得点率（既定の下限 0.5 は仮の値 #201）を主とし、危険手率と壊滅率は公式より悪化させない安全条件です。
- 対局数が下限に届かない時は、追加対局（needs_more_games）になります。
- 未了: 過剰防御率と千日手率は汎用 gate が絶対値の上限を持たないため、安全条件に入れていません（#201）。

## 6. 検証

- ビルド: `cmake --build <build-dir> --target kadoka_katai_selector_test kadoka_katai`
- テスト: `kadoka_katai_selector_test`（19件。証明勝ち・合法手なし・安全な取り・least-bad・決定性・不正設定・USI 応答・不正指し手・Profile と gate・league 対局カード・benchmark の種類・対局記録と gate への接続）
- 検査: `python3 tools/check_docs.py doc`、`python3 tools/check_links.py AGENTS.md doc/README.md`、`python3 tools/check_shortcuts.py`、`python3 tools/check_directives.py`

## 7. 変更履歴

- 2026-12-18: 第1段を実装（#200）。残りは欠落リストに記録。
- 2026-12-18: 第5段（#201）。benchmark に王手が続く・一見安全だが反駁がある・勝勢だが踏み込みに危険を追加。対局記録（GameRecord）から千日手率・生存手数を求め、汎用 gate へ接続（5.1・5.2 節）。
- 2026-12-18: 第4段（#200、#201）。予算つきの深い勝ち変換（win_search_depth・win_search_budget。予算超過は未検出として報告）、過剰防御率・予算超過数・選択時間、Elo（対局結果が無い時は未測定）。benchmark の残りの種類と evaluate_champion_gate との統合は未了（下記）。
- 2026-12-18: 第3段（#200、#201）。防御 Profile と gate、強制勝ち、USI の seed、league 対局カード。
- 2026-12-18: 第2段（#200）。選択を #379 の辞書順（負けにくさ → 勝ち変換 → 判断圧力 → 通常値）にし、seed の抽選と manifest 保存、AI Package、participant 登録、only_move の検証を追加。#201 の Profile は未了。#498 の接続仕様レビューは未承認のまま、この設計で進めた。
