#undef NDEBUG
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/tsume/tsume_participant.hpp"

#include <cassert>
#include <stdexcept>

using namespace kadoka;

int main() {
    using kadoka::shogi::tsume::TsumeLimits;

    // 既定の設定から作った個体は検証を通り、Registry に登録して検索できる。
    const best::Participant participant = tsume_registry::make_tsume_participant(TsumeLimits{});
    assert(best::validate_participant(participant).empty());
    assert(participant.family == "tsumeru");
    assert(participant.model_id == "none");
    assert(best::participant_id(participant) == participant.id);

    best::ParticipantRegistry registry;
    registry.register_participant(participant);
    const best::Participant* found = registry.find(participant.id);
    assert(found != nullptr);
    assert(found->family == "tsumeru");

    // 同じ設定の再登録は重複として拒否され、件数を増やさない。
    bool duplicate_rejected = false;
    try {
        registry.register_participant(tsume_registry::make_tsume_participant(TsumeLimits{}));
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    assert(duplicate_rejected);
    assert(registry.participants().size() == 1);

    // 探索予算が違えば別の個体（別の ID）になる。
    TsumeLimits other{};
    other.node_budget = 2000;
    const best::Participant changed = tsume_registry::make_tsume_participant(other);
    assert(changed.id != participant.id);
    registry.register_participant(changed);
    assert(registry.participants().size() == 2);

    // 登録済みの個体は保存形式へ変換でき、文字列として取り出せる。
    assert(!best::serialize_registry(registry).empty());
    return 0;
}
