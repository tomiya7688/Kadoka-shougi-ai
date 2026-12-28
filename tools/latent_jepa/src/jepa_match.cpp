#include "kadoka/latent_jepa/jepa_engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <stdexcept>

namespace kadoka::latent_jepa {
namespace {

/* {
  "責務": {"TimedEngine": "Engine をそのまま呼び、探索時間・node・期限超過を数える"},
  "フィールド": {"inner_": "測定対象", "stats_": "加算先", "grace_ms_": "期限超過の猶予"}
} */
class TimedEngine final : public shogi::Engine {
  public:
    /* {"責務": {"TimedEngine": "対象と加算先を受け取る"}, "引数": {"inner": "対象", "stats": "加算先", "grace_ms": "猶予"}} */
    TimedEngine(shogi::Engine& inner, SideStats& stats, double grace_ms)
        : inner_(inner), stats_(stats), grace_ms_(grace_ms) {}

    /* {"責務": {"name": "対象の名前を返す"}, "戻り値": {"name": "名前"}} */
    [[nodiscard]] std::string name() const override {
        return inner_.name();
    }

    /* {"責務": {"search": "履歴なしの探索を測る"}, "引数": {"position": "局面", "limits": "制限"}, "戻り値": {"result": "対象の結果"}} */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override {
        return measure(limits, [&] { return inner_.search(position, limits); });
    }

    /* {"責務": {"history_aware": "対象の値を返す"}, "戻り値": {"value": "履歴を使うか"}} */
    [[nodiscard]] bool history_aware() const override {
        return inner_.history_aware();
    }

    /* {"責務": {"search": "履歴つきの探索を測る"}, "引数": {"request": "要求"}, "戻り値": {"result": "対象の結果"}} */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override {
        return measure(request.limits, [&] { return inner_.search(request); });
    }

  private:
    /* {
      "責務": {"measure": "呼び出し1回を測って加算する"},
      "引数": {"limits": "制限", "call": "探索の呼び出し"},
      "戻り値": {"result": "呼び出しの結果"}
    } */
    template <typename Call> shogi::SearchResult measure(const shogi::SearchLimits& limits, Call call) {
        const auto start = std::chrono::steady_clock::now();
        const shogi::SearchResult result = call();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        ++stats_.moves;
        stats_.total_ms += ms;
        stats_.max_ms = std::max(stats_.max_ms, ms);
        stats_.nodes += result.nodes;
        if (limits.time_limit && ms > static_cast<double>(limits.time_limit->count()) + grace_ms_) {
            ++stats_.over_deadline;
        }
        return result;
    }

    shogi::Engine& inner_;
    SideStats& stats_;
    double grace_ms_;
};

/* {
  "責務": {"random_opening": "合法手を無作為に指した終局でない開始局面を作る"},
  "引数": {"plies": "手数", "state": "乱数の状態"},
  "戻り値": {"position": "開始局面（終局になる手の手前で止める）"}
} */
shogi::Position random_opening(std::size_t plies, std::uint64_t& state) {
    shogi::Position position = shogi::Position::startpos();
    for (std::size_t ply = 0; ply < plies; ++ply) {
        const auto legal = shogi::generate_legal_moves(position);
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        const auto next = position.after_move(legal[(state >> 33) % legal.size()]);
        if (shogi::adjudicate_terminal_position(next).status != shogi::TerminalPositionStatus::Ongoing) {
            break;
        }
        position = next;
    }
    return position;
}

} // namespace

MatchReport play_paired_matches(shogi::Engine& subject, shogi::Engine& opponent, const PairedMatchConfig& config) {
    if (config.pairs == 0 || config.max_plies == 0) {
        throw std::invalid_argument("pairs と max_plies は1以上である必要があります");
    }
    MatchReport report;
    TimedEngine timed_subject(subject, report.subject, config.grace_ms);
    TimedEngine timed_opponent(opponent, report.opponent, config.grace_ms);
    shogi::runtime::MatchLimits limits;
    limits.black_search = config.limits;
    limits.white_search = config.limits;
    limits.max_plies = config.max_plies;
    std::uint64_t state = config.seed;
    for (std::size_t pair = 0; pair < config.pairs; ++pair) {
        const shogi::Position opening = random_opening(config.opening_plies, state);
        for (const shogi::Color color : {shogi::Color::Black, shogi::Color::White}) {
            const bool black = color == shogi::Color::Black;
            shogi::Engine& first = black ? static_cast<shogi::Engine&>(timed_subject) : timed_opponent;
            shogi::Engine& second = black ? static_cast<shogi::Engine&>(timed_opponent) : timed_subject;
            const auto match = shogi::runtime::run_headless_match(first, second, opening, limits);
            ++report.games;
            if (!match.outcome.winner) {
                ++report.draws;
            } else if (*match.outcome.winner == color) {
                ++report.subject.wins;
            } else {
                ++report.opponent.wins;
            }
        }
    }
    return report;
}

} // namespace kadoka::latent_jepa
