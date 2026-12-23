# Return-conditioned 学習 v1（Decision Transformer 系の前段）

- 状態: v1 仕様（依存のない部分を実装。Transformer の学習と比較実験は未実装）
- 最終確認日: 2026-12-23
- 関連: [Issue #246](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/246)（親 #205、関連 #211）、[再評価 Priority Sampler v1](RELABEL_PRIORITY_SAMPLER_V1.md)、[AI 手法カタログ](../ai_catalog/ISSUES_251-203.md)

## 要約

対局の記録から、「この局面以降に得られる報酬の和（return-to-go）」を条件にした学習sampleを作ります。条件つきの行動表（局面・return の区間ごとに、選ばれた手を数える表）と、実績から目標 return への指示値を補正する仕組みを C++ の純粋な関数・クラスとして提供します。Transformer の学習、オフラインデータセットの作成、強さの比較は依存先が必要なため未実装です（後述）。

## 目的と使い方

Decision Transformer は、return を条件にして次の手を予測します。この実装は、その条件（return-to-go）と教師（実際に指した手）の作り方と、データ源ごとの重みの上限を先に固定します。

1. 対局の記録を `Trajectory`（1人の手番側の手の列、データ源、終局の結果）にまとめる。
2. `build_samples` で、各手の return-to-go と重みを持つ `ReturnConditionedSample` を作る。
3. 行動表 `ReturnConditionedTable` へ sample を入れ、目標 return を与えて `choose` で手を選ぶ。欄が無い時は `std::nullopt` を返し、呼び出し側が別の方法で決める。
4. 実際の結果が目標と違った時は `TargetAdjuster::observe` で補正値を更新し、次の指示値を `command` で得る。

| 型・関数 | 役割 |
| --- | --- |
| `compute_return_to_go` | 報酬の列から、割引済みの後ろからの和を計算する |
| `build_samples` | 記録から sample を作り、データ源ごとの重みと件数の上限をかける |
| `ReturnConditionedTable` | （局面, return 区間, 手）の重みの和を持ち、目標 return で手を選ぶ |
| `TargetAdjuster` | 目標と実績の差から補正値を更新し、指示値の上下限で切る |

## データ源と重みの上限

学習データは、公式リーグの対局を本線にします（D-46）。外部棋譜は知識の供給源で、正解にしません（D-48）。そのため、データ源ごとに重みと件数の上限を持ちます。

| データ源 | 既定の重み | 件数の上限 | 理由 |
| --- | --- | --- | --- |
| 公式リーグ（`league`） | 1.0 | 無制限 | 判断の根拠にする本線のデータ（D-47） |
| 軽量関数とランダマイザー（`randomizer`） | 0.5 | 無制限 | 大量に作れるが、対局の質が公式より低いことがあるため半分にする |
| 外部棋譜（`external`） | 0.2 | 無制限 | 完全な正解にすると弱くなるため、重みに上限を置く（D-46） |

既定の値は、この v1 で決めた値です。Issue 本文には数値が無いため、根拠は D-46・D-47・D-48 の方針です。数値は `SamplingPolicy` で変えられます。検証で良い値を選ぶ作業は、リーグの比較（後述）で行います。

## 規則

- return-to-go は `G[t] = r[t] + gamma * G[t+1]` で計算する。`gamma` は 0 より大きく 1 以下（既定 1）。
- 終局の結果（`outcome`）は、最後の手の報酬に加えてから計算する。
- sample は入力順に作る。件数の上限は入力の先頭から数える。乱数で抽選する方式は未実装（依存: #211 の共通 Trainer）。
- 重みが 0 のデータ源の sample は作らない。
- 指した手は、その局面の合法手に含まれること。合法手は空にできず、重複も拒否する。
- 同じ条件（局面, 区間）の欄で、重みが同じ手は USI 表記の辞書順で小さい手を選ぶ。入力順には依らない。

## 指示値の補正（経験からの調整）

`TargetAdjuster` は、指示した目標と実際の結果の差を学習率で offset に足します。

- `observe(desired, achieved)`: `offset += learning_rate * (desired - achieved)`。offset は `±max_offset` で切る。
- `command(desired)`: `desired + offset` を `[min_target, max_target]` で切って返す。

実績が目標を下回れば指示値が上がり、上回れば下がります。これは学習の重みではなく、対局の結果だけで動く調整です。対局の結果を集める部分は、リーグの記録（依存: #205 の League 記録）から与えます。

## 検証

テストは `tests/return_conditioning_test.cpp`（CTest 名 `kadoka_return_conditioning_test`）です。次を確かめます。

- return-to-go が、割引なし・割引ありの手計算と一致する。空の入力と、不正な割引率・報酬を拒否する。
- 公式リーグ・外部棋譜・軽量関数の重みと件数の上限が守られ、終局の結果が最後の手に加わる。合法手に無い手と重複した記録を拒否する。
- 目標 return を変えると、同じ局面で選ばれる手が変わる（条件が効いている）。欄の無い局面と合法手は `nullopt` を返す。
- 指示値の補正が向きどおりに動き、上下限で止まる。不正な設定を拒否する。

## 境界と未実装

- 未実装（依存: #211 学習ファミリの共通 Trainer）: Transformer の学習、学習の checkpoint と再開。
- 未実装（依存: #205 の League 記録・オフラインデータセット）: 異種のAI対局ログを集める部分、データ源の分割と再現可能な抽選。
- 未実装（依存: リーグ比較の評価基盤）: search・RL の baseline との強さの比較と、模倣性能だけで採用しない判定。Issue の完了条件はこの比較が必要なため、この v1 では満たしません。
- 未実装（依存: 対象ゲームの報酬の定義）: Tetris の target score・survival、Mahjong の risk-return の目標。この v1 は報酬と結果を数値として受け取るだけです。
- 行動表は局面の鍵が完全一致した時だけ使う。近い局面への補間は行わない。
- `TargetAdjuster` の学習率・上限の既定値は決めていません。呼び出し側が指定します。
