#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace kadoka::punishment {

/*
{
  "責務": {"PunishmentKind": "崩壊（Collapse）と罰（Punishment）の出来事の種類を表す列挙"},
  "補足": [
    "崩壊の種類（KingSafetyCollapse・MobilityCollapse）と罰の種類を同じ列挙で扱う",
    "値の追加は末尾に行い、既存の値の順序を変えない（保存済みの記録と対応させるため）"
  ]
}
*/
enum class PunishmentKind {
    EvalDrop,
    MaterialLoss,
    KingSafetyCollapse,
    TacticalRefutation,
    ForcedLossEntry,
    MateThreat,
    MobilityCollapse,
    Other,
};

/*
{
  "責務": {"PunishmentEvent": "崩壊または罰の出来事を、種類・発生手数・局面の識別子・重大度・根拠で表す"},
  "フィールド": {
    "kind": "出来事の種類（PunishmentKind の列挙値）",
    "observed_ply": "発生手数（0始まり）",
    "position_id": "局面の識別子（空でない）",
    "severity": "重大度（有限、0以上1以下）。悪手確率ではなく観測された悪化の深刻度",
    "evidence": "根拠（検出に使った情報の説明文）"
  },
  "補足": [
    "重大度の値域は CollapseEvent（blame）と同じ [0, 1] とする",
    "局面からの検出・学習・Core への接続は未実装（依存: Core / 学習基盤、#297）"
  ]
}
*/
struct PunishmentEvent {
    PunishmentKind kind = PunishmentKind::Other;
    std::size_t observed_ply = 0;
    std::string position_id;
    double severity = 0.0;
    std::string evidence;
};

/*
{
  "責務": {"validate_event": "1つの出来事が共通スキーマの値域を満たすか確認する"},
  "処理": [
    "種類が列挙の範囲内か確認する",
    "重大度が有限かつ0以上1以下か確認する",
    "局面の識別子が空でないか確認する"
  ],
  "引数": {"event": "検査する出来事"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"std::invalid_argument": "種類が範囲外、重大度が非有限または範囲外、局面の識別子が空の場合"},
  "補足": ["発生手数は std::size_t のため負にならない。根拠は自由記述で、ここでは検査しない"]
}
*/
void validate_event(const PunishmentEvent& event);

/*
{
  "責務": {"validate_events": "出来事の一覧が全て有効で、同じ出来事が重複していないか確認する"},
  "処理": [
    "各出来事を validate_event で検査する",
    "（局面の識別子、発生手数、種類）の組が一覧内で重複していないか確認する"
  ],
  "引数": {"events": "検査する出来事の一覧"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"std::invalid_argument": "いずれかの出来事が無効、または同じ組の出来事が重複する場合"},
  "補足": ["重大度や根拠が異なっていても、組が同じなら重複とみなす。同じ局面で種類が違う出来事は別の出来事として扱う"]
}
*/
void validate_events(std::span<const PunishmentEvent> events);

/*
{
  "責務": {"filter_by_kind": "出来事の一覧から指定した種類の出来事だけを取り出す"},
  "処理": [
    "validate_events で一覧全体を検査する",
    "種類が一致する出来事を入力の順番のまま集める"
  ],
  "引数": {
    "events": "絞り込む出来事の一覧",
    "kind": "取り出す種類"
  },
  "戻り値": {"filtered": "指定した種類の出来事の一覧（入力の順番を保つ。該当がなければ空）"},
  "副作用": {},
  "エラー": {"std::invalid_argument": "validate_events が拒否する一覧の場合"},
  "補足": ["種類の境界は呼び出し側が決める。この関数は崩壊と罰を区別せず、列挙値だけで絞り込む"]
}
*/
std::vector<PunishmentEvent> filter_by_kind(std::span<const PunishmentEvent> events, PunishmentKind kind);

} // namespace kadoka::punishment
