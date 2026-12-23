# Population Based Training v1

- 状態: v1 仕様（純粋部分の実装と試験済み。学習の実行とリーグ評価は未接続）
- 最終確認日: 2026-12-23
- 関連: [Issue #235](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/235)（親 #205、関連 #211）、[Training Checkpoint Manager v1](CHECKPOINT_MANAGER_V1.md)、[Auto Tuning Strategy v1](AUTO_TUNING_STRATEGY_V1.md)

## 要約

学習設定（学習率、エントロピー係数、損失の重みなど）を、個体ごとに持ち、評価の良い個体の重みと設定を負けた個体へ複製して、設定を少しずつ動かす Population Based Training（PBT）の共通部分です。GTX1080 のような単一GPU環境を前提に、個体を1件ずつ順次に学習する版を設計の標準とします。設定の摂動、勝者の複製、打ち切りと交代の判定、1世代の順次実行を、学習の実装から切り離して試験しています。

## 目的と範囲

対象は次の純粋な部分です。

- 学習設定の検査と複製（`validate_values`、`inherit_values`）
- 学習設定の摂動（`perturb_values`）
- 評価に基づく交代の計画（`plan_exploit`、打ち切り選択）と中央値（`population_median`）
- 個体の打ち切りと上限の判定（`decide_member_action`）
- 1世代の順次実行（`run_generation`）

学習の実行、checkpoint からの再開、評価対局、リーグへの登録は対象外です。これらは `SegmentTrainer` の派生として実装側が与えます。

## 学習設定と探索空間

学習設定は `kadoka::tuning::ParameterSpace` の範囲で表します（[Auto Tuning Strategy v1](AUTO_TUNING_STRATEGY_V1.md) と共通）。値は空間のパラメータの順に並び、名前が一致し、有限で、下限以上上限以下でなければなりません。違反は `std::invalid_argument` です。

対象のパラメータは、本文に挙がった学習率、エントロピー係数、リプレイ混合率、探索予算、探索の揺らぎ、損失の重み、TD lambda、蒸留の重みなどです。どのパラメータを空間に入れるかは、学習の実装と設計書で決めます。

## 摂動

`perturb_values` は、各値に倍率の候補（既定は 0.8 と 1.2）から1つを選んで掛け、下限と上限の範囲に丸めます。

- 同じ入力と同じ seed からは同じ結果になります。
- 倍率の選択は乱数エンジンの値を倍率の個数で割った余りで行います。倍率が少数（既定の2個）なので、偏りは無視します。
- 値が0の既定値（例: エントロピーを使わない設定）は0のままです。

## 交代（打ち切り選択）

`plan_exploit(members, truncation_fraction)` は、評価の大きい順に並べて次の対を作ります。

- 評価値は大きいほど良いとみなします（[Auto Tuning Strategy v1](AUTO_TUNING_STRATEGY_V1.md) と同じ）。
- 同点は個体の識別子が小さい方を先にします。
- 下位の `floor(個体数 × truncation_fraction)` 件を、最下位から順に、上位から順に組みます（最下位は最上位から複製されます）。
- 割合は0より大きく0.5以下です。個体が2未満、または件数が0なら交代は作りません。

負けた個体は、勝った個体の重みの参照と学習ステップ数を引き継ぎ、設定を複製してから摂動します。勝った個体と交代されなかった個体は、自分の参照と設定を保ちます。

## 打ち切りと上限

`decide_member_action(steps_done, objective, median, policy)` は、個体を次のどれかにします。

| 判定 | 条件 |
| --- | --- |
| `BudgetExhausted` | 学習ステップ数が `max_steps` 以上 |
| `StopEarly` | `grace_steps` 以上で、評価値が世代の中央値より小さい |
| `Continue` | 上記以外 |

`max_steps` は1以上、`grace_steps` は `max_steps` 以下です。

## 1世代の順次実行

`run_generation(trainer, members, space, steps, truncation_fraction, policy, seed)` は、次の順に行います。

1. 入力（空間、個体、学習ステップ数、割合、倍率）をすべて検査します。検査に失敗した時は学習を呼びません。
2. 個体を識別子の順に1件ずつ `trainer.run_segment` で学習し、評価値と参照を更新します。
3. `plan_exploit` で交代の対を決めます。
4. 次世代の状態を入力の順に作ります。

学習は必ず順次に行います。同時に複数の学習を起動しません。`run_segment` が例外を投げた時は、その世代の結果を返さず、例外をそのまま送出します。

## 小規模な population の扱い

GTX1080 環境では大規模な並列を前提にしません。population は2〜4個体を標準とし、1世代は「各個体を steps 分学習する」「交代を決める」を順に繰り返す形にします。個体数と steps は、checkpoint からの継続で1世代の時間が収まる大きさにします。

## 設計判断

- 学習の実行を口（`SegmentTrainer`）の後ろに置いたのは、学習の実装（checkpoint の再開と評価対局）が別の担当で、まだ main に接続されていないためです。
- 乱数の分布に `std::uniform_real_distribution` を使わないのは、[Auto Tuning Strategy v1](AUTO_TUNING_STRATEGY_V1.md) と同じく処理系ごとの差を避けるためです。
- 交代の割合を0.5以下に限ったのは、上位と下位が重ならないようにするためです。

## 未実装（待っている前提）

- 学習の実行（`SegmentTrainer` の実装）。依存: 学習の実行の担当。checkpoint からの継続（[Training Checkpoint Manager v1](CHECKPOINT_MANAGER_V1.md)）を使う。
- 評価値の取得。依存: リーグの評価（対局の実行）。本モジュールは評価値を入力として受け取るだけです。
- 個体の設定と結果の保存（再開のための永続化）。依存: 学習の実装と保存の形式。
- 打ち切りの判定を `run_generation` の中で使うこと。現版は判定を `decide_member_action` として単独で提供します。
