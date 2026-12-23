# ハイパーアルコール v1（鬼殺し修復の部品）

- 目的: ハイパーアルコールの数式、鬼殺し Family の制約、反駁の管理（RefutationMap）、攻めの段階（Alcohol State）の遷移を、実装前に確定します。
- 状態: v1 仕様（部品のみ実装。将棋の局面 adapter、対局、学習は未着手）
- 最終確認日: 2026-12-23
- 関連: [ハイパーアルコール（Issue #348）](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/348)、[番犬ヌーヌー Opening Territory v1](../banken_nunu/BANKEN_NUNU_TERRITORY_V1.md)、[設計書の目次](../../README.md)

## 要約

ハイパーアルコールは、古典的な鬼殺しを対策済みの相手に対しても成立させるための専門 AI です。目的は「鬼殺し Family の制約の下で勝率を最大化すること」です。価値は、相手が最善応手を知っている前提の `BestResponseValue` を必ず含みます。反駁された枝は `RefutationMap` で死んだ枝として記録し、自己対局の対象から外します。鬼殺し Family の外の出所の手は identity 制約違反として拒否します。攻めの段階は `AlcoholState` の遷移表で検査します。本 v1 で実装するのは、数式、`RefutationMap`、identity の検査、遷移の検査の標準ライブラリ部品です。コードは `tools/hyper_alcohol/hyper_alcohol_parts.py` にあります。

## 基本思想

- 相手が鬼殺しを知っていることを前提にします。「相手が知らなければ勝てる」は完成条件にしません。
- 学習の主教師は対策済みの相手（Anti-Onigoroshi 側）です。知らない相手への勝率は副産物として扱います。
- 古典鬼殺しは「一発の急襲」で終わらせず、新鬼殺し、石田流、持久戦へ移る遷移網として扱います。

## 数式

入力は、特に断らない限り [0, 1] の有限な実数です。範囲外・非有限の値は `ValueError` にします。

| 名前 | 式 | 備考 |
| --- | --- | --- |
| AlcoholConcentration | tactical_commitment + irreversible_attack_moves + sacrifice_amount + king_exposure + knight_overextension | 0 以上 5 以下。重みは 1 |
| AdvancedKnightValue | fork_pressure + square_control + tempo_gain + attack_synergy − capture_risk − retreat_impossibility − stranded_probability | 負になりうる |
| OnigoroshiValue | BestResponseValue + ExploitUpside + TransitionValue − RefutationRisk | BestResponseValue は必須（キーワード引数で省略不可）。他の 3 成分は有限な実数 |
| SurpriseDependency | WinRate(hidden) − WinRate(open) | 小さいほど OPEN_IDENTITY でも戦えている |
| RecoveryValue | survival + transition_quality + compensation + future_attack − permanent_structure_loss | 攻めが止まった後の回収 |

重みを 1 にしたのは、Issue の式をそのまま採用したためです。重みを変える必要が出たら、実測の後に設定へ移します（#348）。

## 出所（Provenance）と鬼殺し Family

出所は次の 10 種類です。`FAMILY_PROVENANCES` に含むものは、鬼殺し Family（strategy_identity）の内側です。

| 出所 | Family の内側 | 意味 |
| --- | --- | --- |
| CLASSICAL_ONIGOROSHI | はい | 古典鬼殺し |
| NEW_ONIGOROSHI | はい | 新鬼殺し |
| ISHIDA_TRANSITION | はい | 石田流への変形 |
| LONG_GAME_TRANSITION | はい | 持久戦への移行 |
| AI_REPAIRED_BRANCH | はい | AI が修復した枝 |
| RECOVERY | はい | 攻めが止まった後の回収 |
| SECOND_ATTACK | はい | 再攻撃 |
| DESCENDANT | はい | AI が発見した派生 |
| KNOWN_CLASSICAL_DEFENSE | いいえ | 既知の受け（相手側の知識） |
| MODERN_ENGINE_REFUTATION | いいえ | 現代 AI の反駁（相手側の知識） |

identity 制約は、手が属する分岐の出所を `check_identity` で検査します。Family の外の出所は違反として拒否します。

## RefutationMap

- 分岐を登録し、既知の最善応手で反駁します。反駁済みの枝は `REFUTED`、それ以外は `ALIVE` です。
- `selfplay_targets` は `ALIVE` の枝だけを返します。死んだ枝は自己対局に使いません。
- 応手は空でない文字列でなければなりません。空は反駁として扱いません。
- `coverage` は、反駁済みの分岐数を登録数で割った値です。分岐が無いときは 0 です。

反駁の後に別の手順で戦える形を探す（Anti-Refutation Search）は、将棋の局面を扱う後続の作業です。本 v1 では扱いません。

## Alcohol State

段階は次の 11 種類です。遷移表 `ALLOWED_TRANSITIONS` にない遷移は拒否します。

| 段階 | 次へ進める段階 |
| --- | --- |
| SOBER_SETUP | FIRST_SHOT、OUTSIDE |
| FIRST_SHOT | HIGH、RESISTED、OUTSIDE |
| HIGH | HYPER、TRAP_TRIGGERED、RESISTED、OUTSIDE |
| HYPER | TRAP_TRIGGERED、RESISTED、HANGOVER、OUTSIDE |
| TRAP_TRIGGERED | HYPER、HANGOVER、DESCENDANT、OUTSIDE |
| RESISTED | HANGOVER、SWITCH_DRINK、OUTSIDE |
| HANGOVER | SWITCH_DRINK、SECOND_ROUND、OUTSIDE |
| SWITCH_DRINK | SECOND_ROUND、OUTSIDE |
| SECOND_ROUND | HIGH、HYPER、RESISTED、HANGOVER、OUTSIDE |
| DESCENDANT | HIGH、HYPER、OUTSIDE |
| OUTSIDE | なし（終端） |

遷移表は仮の仕様です。対局を実行して、実際の遷移を集計した後に見直します（#348）。

## 未実装（後続）

- 将棋の局面を扱う adapter（Core の履歴・合法手・終局判定を使う）。
- 鬼殺しの分岐の再構成（古典・新鬼殺し・派生の分岐 ID の割り当て）。
- 対策済みの相手の集団（Anti-Onigoroshi exploiter population）、修復ループ（repair loop）、OPEN/HIDDEN の対局ベンチマーク。
- #323 の可視化、#16 の stress test への統合。

これらは対局の実行、学習、可視化の基盤に依存するため、本 v1 の範囲に含めません。
