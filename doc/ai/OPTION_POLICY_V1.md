# Option 方針層 v1（Issue #274）

- 目的: Issue #274 の Latent Plan / Option Learning のうち、ゲームに依存せず作れる部分の仕様と達成状況を定めます。
- 状態: v1 実装（一部未達あり。達成状況は後述）
- 最終確認日: 2026-12-23

## 要約

Option 方針層は、1手ごとの primitive 手の方策の上に、攻めや守りのような中期的な方針（option）を置く土台です。option は上限手数まで続けて使い、上限に達するか途中終了すると、次の option を選び直します。選び方は、経験から得た割引収益の平均と UCB1 の探索項で決めます。

実装は `kadoka_option_policy`（標準ライブラリのみ）です。option の表示名は呼び出し側が与え、ライブラリ内にゲーム固有の名前は置きません。

未実装（依存: latent skill の表現学習、ゲーム別 adapter、階層型 RL の学習ループ）です。

## 目的と非目標

- 目的: primitive 手の方策の上で、option が時間的に延びて続き、切り替わることを検証できる土台を作ること。option 選択の統計を解釈用の probe として出すこと。
- 非目標: latent skill の表現学習、ゲーム固有の option 名の定義、ゲーム間の知見の共有、強さの比較実験。これらは依存先の実装後に扱います。

## 設計

| 型 | 責務 |
| --- | --- |
| `OptionSpec` | option の表示名（`label`）と上限手数（`max_steps`、1以上）を持つ |
| `OptionRunner` | option を1つずつ実行し、区間の収益から統計を更新して、次の option を選ぶ |
| `OptionStats` | option ごとの終了回数と割引収益の平均 |
| `OptionProbeRow` | probe の1行（表示名・終了回数・平均収益） |

### 実行の流れ

1. `ensure_active` は、実行中の option が無ければ選び直す。
2. 未使用の option は添字の小さい順に1回ずつ試す。
3. 全て試し終えたら、`平均収益 + 探索係数 × sqrt(ln(総数) / 回数)` が最大の option を選ぶ（同点は添字の小さい方）。
4. `observe` は報酬に割引係数（gamma の累乗）を掛けて区間の収益に足し、上限手数に達したら option を終了して統計を更新する。
5. `interrupt` は呼び出し側の判断で途中終了し、途中までの収益で統計を更新する。1手も進めていない区間は統計に入れない。

呼び出し側は、`ensure_active` が返した option の添字で primitive 手の方策を切り替えます。option の中身（どの手を好むか）は、ゲーム側の adapter が決めます。

### 学習の範囲

- 学習は、option ごとの割引収益の平均を増分で更新することと、UCB1 による選び方だけです。全履歴は保存しません。
- 乱数は使わず、同じ報酬の列には同じ選択が返ります。
- 潜在表現（latent skill）の学習と、option の中身の学習は含みません（依存: 表現学習）。

### 解釈用の probe

`probe` は、option の表示名・終了回数・平均収益を添字順に返します。表示名は呼び出し側の値をそのまま使い、固定の名前を持ちません。

## 完了条件の達成状況（Issue #274）

- [x] option が primitive 手の方策の上で、上限手数により切り替わる（実装: `OptionRunner::ensure_active` と `observe`。テスト: `test_options_switch_after_max_steps`）
- [x] 割引収益の平均から option の選び方を更新する（実装: `OptionRunner::observe` と `close_active`。テスト: `test_discounted_return_and_incremental_mean`、`test_learns_better_option_from_outcomes`）
- [x] option 名をゲーム固定値にしない（表示名は呼び出し側が与える。テスト: `test_probe_uses_given_labels`）
- [ ] latent skill と interpretable probe を併用する（部分: probe は作った。latent skill は未実装。依存: 表現学習）
- [ ] ゲーム横断で知見を共有する（未実装。依存: Tetris の stacking policy、Mahjong の push/fold 等のゲーム別 adapter）
- [ ] primitive move policy の接続と階層型 RL の学習ループ（未実装。依存: ゲーム別 adapter と学習基盤）

## 失敗時の扱い

- 途中終了（`interrupt`）は、途中までの収益で評価します。失敗の定義は option ごとに呼び出し側が決めます（本文に記載なし）。

## 検証

- `kadoka_option_policy_test`（`tests/option_policy_test.cpp`）: 切り替え、割引収益、途中終了、学習、probe、不正入力の拒否を検証します。

## 仕様不足（#274）

Issue #274 の本文だけでは決まらず、実装を保留または暫定にした点を次に示します。推測では決めていません。

- latent skill の表現: 次元数、入力（観測・手・局面の特徴のどれか）、学習目的（再構成・予測・対比のどれか）が未定義です。依存: 表現学習の仕様決定。
- interpretable probe と latent skill の対応づけ: 「併用」の具体的な方法（どの probe で latent の意味を確かめるか、判定の基準）が未定義です。現状の probe は option の統計だけを出します。
- 階層型 RL の学習ループ: primitive 方策と option 方策の更新順序、学習の停止条件、評価の指標が未定義です。
- ゲーム横断の知見共有: 「共有できた」と判定する基準（同じ option 名か、同じ統計の傾向か）が未定義です。
- option の失敗定義: 途中終了時にどの収益を失敗とみなすかは、option ごとの呼び出し側の決定として残しています（上の「失敗時の扱い」を参照）。

## 関連

- 親: [Issue #205](../ai_catalog/ISSUES_251-203.md)（手法カタログ）
- 関連: [Issue #274 のカタログ項目](../ai_catalog/ISSUES_301-252.md)
- 関連の設計: [着手選択器（Move Selector）](../training/MOVE_SELECTOR_V1.md)
