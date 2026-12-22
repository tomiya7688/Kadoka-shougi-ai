#undef NDEBUG
#include "kadoka/obake_kadoka/kadoka_league.hpp"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>

using namespace kadoka::shogi;
using namespace kadoka::obake_kadoka;
using namespace kadoka::shogi::runtime;
namespace best = kadoka::best;

int main() {
    // league 個体: 検査を通り、設定が同じなら ID が同じ、数値が違えば ID も違う
    {
        KadokaConfig config;
        const best::Participant first = make_kadoka_participant(config);
        const best::Participant second = make_kadoka_participant(config);
        assert(best::validate_participant(first).empty());
        assert(first.id == second.id);
        assert(first.family == "obake_kadoka");
        assert(first.kind == best::ParticipantKind::classical);

        KadokaConfig tuned = config;
        tuned.noise_weight += 1.0;
        const best::Participant changed = make_kadoka_participant(tuned);
        assert(best::validate_participant(changed).empty());
        assert(!(changed.id == first.id));

        best::ParticipantRegistry registry;
        registry.register_participant(first);
        assert(registry.find(first.id) != nullptr);
    }

    // 固定 seed の測定: 対局数と内訳が一致し、同じ引数なら同じ結果になる（Random への勝ち負けを表示する）
    {
        MatchLimits limits;
        limits.max_plies = 512;
        const std::uint32_t games = 10;

        RandomLegalEngine random_first(11);
        const LeagueSummary first = measure_against(KadokaConfig{}, random_first, games, 1000, limits);
        RandomLegalEngine random_second(11);
        const LeagueSummary second = measure_against(KadokaConfig{}, random_second, games, 1000, limits);

        assert(first.games == games);
        assert(first.wins + first.draws + first.losses == games);
        assert(first.wins == second.wins && first.draws == second.draws && first.losses == second.losses);

        std::printf("measure: kadoka vs random_legal games=%u wins=%u draws=%u losses=%u\n", first.games, first.wins,
                    first.draws, first.losses);
    }

    // 自動更新なし: 測定は設定を変えない（設定は const 参照で渡し、測定の前後で値が同じ）
    {
        MatchLimits limits;
        limits.max_plies = 512;
        KadokaConfig config;
        const KadokaConfig before = config;
        RandomLegalEngine random(11);
        const LeagueSummary summary = measure_against(config, random, 2, 1000, limits);
        assert(summary.games == 2);
        assert(config.noise_weight == before.noise_weight);
        assert(config.distraction_rate == before.distraction_rate);
        assert(config.many_places_threshold == before.many_places_threshold);
    }

    return 0;
}
