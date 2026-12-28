#include "kadoka/tsumeru/evaluation.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/tsumeru/tsumeru_engine.hpp"
#include "kadoka/usi.hpp"

#include <random>
#include <stdexcept>

namespace kadoka::tsumeru {
namespace {

// {
//   "責務": "RandomEngine: seed付きで合法手を無作為に選ぶ対照",
//   "フィールド": {"random_": "乱数列"}
// }
class RandomEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // {"責務": "RandomEngine: 乱数列を初期化する", "引数": {"seed": "乱数seed"}}
    explicit RandomEngine(std::uint64_t seed) : random_(seed) {}

    // {"責務": "name: 表示名を返す", "戻り値": {"name": "seeded_random"}}
    [[nodiscard]] std::string name() const override {
        return "seeded_random";
    }

    // {
    //   "責務": "search: 合法手を1つ選ぶ",
    //   "引数": {"position": "局面", "limits": "使わない"},
    //   "戻り値": {"result": "合法手。無ければ投了"}
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position, const shogi::SearchLimits&) override {
        const auto legal = shogi::generate_legal_moves(position);
        shogi::SearchResult result;
        if (legal.empty()) {
            result.action = shogi::EngineAction::Resign;
        } else {
            result.best_move = legal[random_() % legal.size()];
        }
        return result;
    }

  private:
    std::mt19937_64 random_;
};

} // namespace

std::vector<GameRecord> run_evaluation(const EvaluationConfig& config) {
    if (config.games <= 0 || config.node_limit == 0 || config.max_plies == 0) {
        throw std::invalid_argument("evaluation config must be positive");
    }
    std::vector<GameRecord> records;
    for (int game = 0; game < config.games; ++game) {
        GameRecord record;
        record.seed = config.seed + static_cast<std::uint64_t>(game);
        record.tsumeru_black = game % 2 == 0;

        std::mt19937_64 opening(record.seed);
        shogi::Position start = shogi::Position::startpos();
        for (int ply = 0; ply < config.opening_plies; ++ply) {
            const auto legal = shogi::generate_legal_moves(start);
            if (legal.empty()) {
                break;
            }
            start = start.after_move(legal[opening() % legal.size()]);
        }

        TsumeruOptions options;
        options.seed = record.seed;
        options.node_limit = config.node_limit;
        // 再現性のため、時間では止まらない長さにする
        options.time_limit = std::chrono::minutes(10);
        TsumeruEngine tsumeru(options);
        RandomEngine random(record.seed);
        shogi::Engine& black = record.tsumeru_black ? static_cast<shogi::Engine&>(tsumeru) : random;
        shogi::Engine& white = record.tsumeru_black ? static_cast<shogi::Engine&>(random) : tsumeru;

        shogi::runtime::MatchLimits limits;
        limits.max_plies = config.max_plies;
        const auto match = shogi::runtime::run_headless_match(black, white, start, limits);

        const auto color = record.tsumeru_black ? shogi::Color::Black : shogi::Color::White;
        if (match.outcome.winner) {
            record.score = *match.outcome.winner == color ? 1 : -1;
        }
        record.checkmate = match.outcome.reason == shogi::runtime::GameEndReason::Checkmate;
        record.plies = static_cast<std::uint32_t>(match.accepted_moves.size());
        record.illegal_outputs = match.black_illegal_outputs + match.white_illegal_outputs;
        for (const auto& move : match.accepted_moves) {
            record.moves += shogi::move_to_usi(move) + ' ';
        }
        records.push_back(std::move(record));
    }
    return records;
}

} // namespace kadoka::tsumeru
