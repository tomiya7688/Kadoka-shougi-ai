#include "kadoka/movegen.hpp"
#include "kadoka/obake_maru/maru_record.hpp"
#include "kadoka/obake_maru/obake_maru.hpp"
#include "kadoka/runtime/training_record.hpp"
#include "kadoka/runtime/turn_runner.hpp"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::obake_maru::MaruConfig;
using kadoka::obake_maru::MaruEngine;
using kadoka::shogi::Color;
using kadoka::shogi::Position;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::runtime::TurnStatus;

// 先手が歩を持ち駒にした初期局面。まるは二歩などの違法な打ちを提案し得る。
const char kPawnInHandSfen[] = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b P 1";
// Crockford base32 の26文字（canonical ULID の例）。
const char kGameId[] = "01ARZ3NDEKTSV4RRFFQ69G5FAV";

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {"責務": "test_illegal_proposals_are_rejected_and_retried: 違法な提案が IllegalMove で拒否され、局面と手番が変わらず、再試行で合法手に進むことを確かめる", "処理": ["1: 複数の seed で、拒否→report_rejection→再試行を合法手が出るまで繰り返す", "2: 拒否の時は next_position が空であることを確かめる", "3: 受理の時は手番が後手になることを確かめる", "4: 全 seed の拒否の合計が1以上（違法手の提案が実際に起きる）ことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_illegal_proposals_are_rejected_and_retried() {
    const Position position = Position::from_sfen(kPawnInHandSfen);
    std::size_t total_illegal = 0;
    for (std::uint64_t seed = 0; seed < 20; ++seed) {
        MaruConfig config;
        config.seed = seed;
        config.distraction_enabled = false;
        MaruEngine engine(config);
        bool applied = false;
        for (std::uint32_t attempt = 0; attempt < 200 && !applied; ++attempt) {
            const auto turn = kadoka::shogi::runtime::run_engine_turn(engine, position, SearchLimits{});
            if (turn.status == TurnStatus::IllegalMove) {
                require(!turn.next_position.has_value(), "an illegal proposal must not produce a state");
                require(turn.search_result.has_value(), "the rejected proposal must be reported");
                ++total_illegal;
                engine.report_rejection(position, turn.search_result->best_move);
                continue;
            }
            require(turn.status == TurnStatus::MoveApplied, "a retry must end in a legal move");
            require(turn.next_position.has_value(), "an applied move must produce a state");
            require(turn.next_position->side_to_move() == Color::White, "the turn must pass to white");
            applied = true;
        }
        require(applied, "no legal move was produced within the retry limit");
    }
    require(total_illegal > 0, "the engine must propose at least one illegal move in this fixture");
}

/* {"責務": "test_provenance_round_trip: 受理行動の TrainingRecord と拒否 sidecar の provenance が保存・復元されることを確かめる", "処理": ["1: 受理行動から TrainingRecord を作り、JSON へ直列化して復元する", "2: 版・設定ハッシュ・source・受理行動が一致することを確かめる", "3: 拒否 sidecar の項目を確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_provenance_round_trip() {
    using namespace kadoka::obake_maru;
    const Position position = Position::from_sfen(kPawnInHandSfen);
    MaruConfig config;
    config.seed = 4;
    MaruEngine engine(config);
    const auto turn = kadoka::shogi::runtime::run_engine_turn(engine, position, SearchLimits{});
    require(turn.search_result.has_value(), "a decision must exist");
    const kadoka::shogi::Move proposed = turn.search_result->best_move;

    const auto accepted = kadoka::shogi::runtime::PlayerAction::move_action(proposed);
    const auto record = make_training_record(kGameId, 1, "self_play", config, accepted);
    const std::string json = kadoka::shogi::runtime::serialize_training_record(record);
    const auto restored = kadoka::shogi::runtime::deserialize_training_record(json);
    require(restored.game_id == kGameId, "game id must round trip");
    require(restored.ply == 1, "ply must round trip");
    require(restored.source.participant == "obake_maru", "participant must be obake_maru");
    require(restored.source.layer == "self_play", "layer must round trip");
    require(restored.provenance.model_id == std::string(kAlgorithmVersion), "model id must be the version");
    require(restored.provenance.config_hash == config_hash(config), "config hash must round trip");
    require(restored.observed_action.has_value(), "the accepted action must be kept");

    const auto rejected = make_rejected_action(kGameId, 1, proposed, 0, config);
    require(rejected.proposed.to == proposed.to, "rejected sidecar must keep the proposal");
    require(rejected.retry_index == 0, "retry index must be kept");
    require(rejected.config_hash == config_hash(config), "rejected sidecar must carry the config hash");
}

} // namespace

int main() {
    try {
        test_illegal_proposals_are_rejected_and_retried();
        test_provenance_round_trip();
    } catch (const std::exception& error) {
        std::cerr << "obake_maru runtime test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "obake_maru runtime tests passed\n";
    return 0;
}
