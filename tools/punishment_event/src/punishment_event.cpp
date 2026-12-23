#include "kadoka/punishment/punishment_event.hpp"

#include <cmath>
#include <set>
#include <stdexcept>
#include <tuple>

namespace kadoka::punishment {
namespace {

/*
{
  "責務": {"is_valid_severity": "重大度が有限かつ0以上1以下か判定する"},
  "処理": ["有限かを確認する", "0以上1以下かを確認する"],
  "引数": {"severity": "判定する重大度"},
  "戻り値": {"valid": "有効な値ならtrue"},
  "副作用": {},
  "エラー": {},
  "補足": ["値域は blame の CollapseEvent 検査と同じ"]
}
*/
bool is_valid_severity(const double severity) {
    return std::isfinite(severity) && severity >= 0.0 && severity <= 1.0;
}

} // namespace

/*
{
  "責務": {"validate_event": "1つの出来事が共通スキーマの値域を満たすか確認する"},
  "処理": ["種類が列挙の範囲内か確認する", "重大度が有限かつ0以上1以下か確認する", "局面の識別子が空でないか確認する"],
  "引数": {"event": "検査する出来事"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"std::invalid_argument": "種類が範囲外、重大度が非有限または範囲外、局面の識別子が空の場合"},
  "補足": ["負の発生手数は std::size_t の型で表せないため検査しない"]
}
*/
void validate_event(const PunishmentEvent& event) {
    // 列挙の最後の値（Other）より大きい値は範囲外として拒否する。負の値は符号なしに直すと大きくなるため同じく拒否される
    const auto kind_value = static_cast<unsigned>(event.kind);
    if (kind_value > static_cast<unsigned>(PunishmentKind::Other))
        throw std::invalid_argument("kind is out of range");
    if (!is_valid_severity(event.severity))
        throw std::invalid_argument("severity must be finite and within [0, 1]");
    if (event.position_id.empty())
        throw std::invalid_argument("position_id must not be empty");
}

/*
{
  "責務": {"validate_events": "出来事の一覧が全て有効で、同じ出来事が重複していないか確認する"},
  "処理": ["各出来事を validate_event で検査する", "（局面の識別子、発生手数、種類）の組を集合へ入れ、既に入っている組は重複として拒否する"],
  "引数": {"events": "検査する出来事の一覧"},
  "戻り値": {},
  "副作用": {},
  "エラー": {"std::invalid_argument": "いずれかの出来事が無効、または同じ組の出来事が重複する場合"},
  "補足": ["重複の判定は組だけで行う。重大度と根拠は見ない"]
}
*/
void validate_events(const std::span<const PunishmentEvent> events) {
    // 既に見た（局面の識別子、発生手数、種類）の組
    std::set<std::tuple<std::string, std::size_t, PunishmentKind>> seen;
    for (const auto& event : events) {
        validate_event(event);
        const auto key = std::make_tuple(event.position_id, event.observed_ply, event.kind);
        if (!seen.insert(key).second)
            throw std::invalid_argument("duplicate event (position_id, observed_ply, kind)");
    }
}

/*
{
  "責務": {"filter_by_kind": "出来事の一覧から指定した種類の出来事だけを取り出す"},
  "処理": ["validate_events で一覧全体を検査する", "種類が一致する出来事を入力の順番のまま集める"],
  "引数": {"events": "絞り込む出来事の一覧", "kind": "取り出す種類"},
  "戻り値": {"filtered": "指定した種類の出来事の一覧（入力の順番を保つ。該当がなければ空）"},
  "副作用": {},
  "エラー": {"std::invalid_argument": "validate_events が拒否する一覧の場合"},
  "補足": ["検査を通した一覧だけを絞り込むため、戻り値の出来事は全て有効"]
}
*/
std::vector<PunishmentEvent> filter_by_kind(const std::span<const PunishmentEvent> events, const PunishmentKind kind) {
    validate_events(events);
    std::vector<PunishmentEvent> filtered;
    for (const auto& event : events) {
        if (event.kind == kind)
            filtered.push_back(event);
    }
    return filtered;
}

} // namespace kadoka::punishment
