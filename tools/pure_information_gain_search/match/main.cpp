// {
//   責務: [kadoka_pure_information_gain_match: seedで決まる開始局面から、情報獲得優先度の探索と対照を先後交換で対局させ、勝敗と速度とメモリを表示する],
//   依存: [kadoka_shogi_pure_information_gain_engine] [kadoka_shogi_alpha_beta] [kadoka_shogi_runtime],
//   補足: [#473 の pure_information_gain_search は未実装のため対照に無い。実装後に make_opponent へ追加する（#555）]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/information_gain/information_gain_engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <random>
#include <string>

#if defined(__linux__)
#include <sys/resource.h>
#endif

using namespace kadoka::shogi;
using namespace kadoka::shogi::runtime;

namespace {

/* {
  "責務": { "MeasuredEngine": "別のEngineへ委譲し、探索時間とノード数を集計する" },
  "フィールド": { "inner_": "委譲先", "milliseconds": "探索時間の合計", "nodes": "ノード数の合計" }
} */
class MeasuredEngine final : public Engine {
  public:
    using Engine::search;

    explicit MeasuredEngine(Engine& inner) : inner_(inner) {}

    /* {
      "責務": { "name": "委譲先の名前を返す" },
      "戻り値": { "name": "委譲先の表示名" }
    } */
    [[nodiscard]] std::string name() const override {
        return inner_.name();
    }

    /* {
      "責務": { "search": "委譲先で探索して時間とノード数を足す" },
      "引数": { "position": "局面", "limits": "探索の制限" },
      "戻り値": { "result": "委譲先の結果" },
      "副作用": "milliseconds と nodes を加算する"
    } */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        const auto start = std::chrono::steady_clock::now();
        SearchResult result = inner_.search(position, limits);
        milliseconds += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        nodes += result.nodes;
        return result;
    }

    double milliseconds = 0.0;
    std::uint64_t nodes = 0;

  private:
    Engine& inner_;
};

/* {
  "責務": { "AlphaBetaBaseline": "対照のαβ探索（駒得評価）をEngineとして動かす" },
  "補足": ["tabu の対局ツールの対照と同じ方式。共通化は別Issueで扱う（#555）"]
} */
class AlphaBetaBaseline final : public Engine {
  public:
    using Engine::search;

    /* {
      "責務": { "name": "対照の表示名を返す" },
      "戻り値": { "name": "alpha_beta_baseline" }
    } */
    [[nodiscard]] std::string name() const override {
        return "alpha_beta_baseline";
    }

    /* {
      "責務": { "search": "αβ探索で最善手を選ぶ" },
      "引数": { "position": "局面", "limits": "ノードと時間の制限" },
      "戻り値": { "result": "最善手（無ければ合法手の先頭）・評価値・ノード数" }
    } */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        kadoka::alpha_beta::SearchOptions options;
        if (limits.node_limit) {
            options.node_limit = static_cast<std::int64_t>(*limits.node_limit);
        }
        if (limits.time_limit) {
            options.time_limit_ms = limits.time_limit->count();
        }
        const kadoka::alpha_beta::MaterialEvaluator evaluator;
        const auto result = kadoka::alpha_beta::AlphaBetaSearch(evaluator).search(position, options);
        SearchResult out;
        out.best_move = result.best_move ? *result.best_move : generate_legal_moves(position).front();
        out.score_cp = result.score;
        out.nodes = result.nodes;
        return out;
    }
};

/* {
  "責務": { "opening_position": "seedから決まる4手の開始局面を作る" },
  "引数": { "seed": "乱数seed" },
  "戻り値": { "position": "開始局面" }
} */
Position opening_position(std::uint64_t seed) {
    std::mt19937_64 random(seed);
    Position position = Position::startpos();
    for (int ply = 0; ply < 4; ++ply) {
        const auto legal = generate_legal_moves(position);
        if (legal.empty()) {
            break;
        }
        position = position.after_move(legal[random() % legal.size()]);
    }
    return position;
}

/* {
  "責務": { "make_opponent": "対照の名前から探索器を作る" },
  "引数": { "kind": "alpha_beta か ablation" },
  "戻り値": { "engine": "対照の探索器。未知の名前なら空" }
} */
std::unique_ptr<Engine> make_opponent(const std::string& kind) {
    if (kind == "alpha_beta") {
        return std::make_unique<AlphaBetaBaseline>();
    }
    if (kind == "ablation") {
        kadoka::information_gain::InformationGainPriorityOptions options;
        options.selection = kadoka::information_gain::Selection::RoundRobin;
        return std::make_unique<kadoka::information_gain::InformationGainPrioritySearchEngine>(options);
    }
    return nullptr;
}

} // namespace

/* {
  "責務": { "main": "先後交換の対局を行い、勝敗・非合法出力・速度・最大メモリを表示する" },
  "引数": {
    "argv": "対照(alpha_beta|ablation) 対局数(偶数) seed ノード上限 手数上限 1手の時間ms(0ならノード上限のみ)"
  },
  "戻り値": { "code": "正常0、非合法出力あり1、不正な引数2" },
  "処理": ["2局ごとに同じ開始局面を使って色を入れ替える。seed を変えると未使用の開始局面になる"]
} */
int main(int argc, char** argv) {
    const std::string kind = argc > 1 ? argv[1] : "ablation";
    const int games = argc > 2 ? std::atoi(argv[2]) : 2;
    const std::uint64_t seed = argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 1;
    const std::uint64_t nodes = argc > 4 ? std::strtoull(argv[4], nullptr, 10) : 20000;
    const auto max_plies = static_cast<std::uint32_t>(argc > 5 ? std::strtoul(argv[5], nullptr, 10) : 200);
    const std::int64_t time_ms = argc > 6 ? std::strtoll(argv[6], nullptr, 10) : 0;
    const auto opponent = make_opponent(kind);
    if (!opponent || games <= 0 || games % 2 != 0 || nodes == 0 || max_plies == 0 || time_ms < 0) {
        std::cerr << "usage: kadoka_pure_information_gain_match [alpha_beta|ablation] [even games] [seed] [nodes>0]"
                     " [max_plies>0] [time_ms>=0]\n";
        return 2;
    }

    kadoka::information_gain::InformationGainPriorityOptions options;
    // 時間比較では評価回数とノード数を実質無効にして時間で止める（暫定値 #555）
    if (time_ms > 0) {
        options.max_expansions = 100000000;
    }
    kadoka::information_gain::InformationGainPrioritySearchEngine subject(options);
    MeasuredEngine measured_subject(subject);
    MeasuredEngine measured_opponent(*opponent);

    MatchLimits limits;
    limits.black_search.node_limit = time_ms > 0 ? 100000000ULL : nodes;
    if (time_ms > 0) {
        limits.black_search.time_limit = std::chrono::milliseconds(time_ms);
    }
    limits.white_search = limits.black_search;
    limits.max_plies = max_plies;

    int wins = 0;
    int losses = 0;
    int draws = 0;
    std::uint32_t illegal_outputs = 0;
    for (int game = 0; game < games; ++game) {
        const std::uint64_t opening_seed = seed + static_cast<std::uint64_t>(game / 2);
        const bool subject_black = game % 2 == 0;
        Engine& black = subject_black ? measured_subject : measured_opponent;
        Engine& white = subject_black ? measured_opponent : measured_subject;
        const MatchResult match = run_headless_match(black, white, opening_position(opening_seed), limits);
        illegal_outputs += match.black_illegal_outputs + match.white_illegal_outputs;
        if (!match.outcome.winner) {
            ++draws;
        } else if ((*match.outcome.winner == Color::Black) == subject_black) {
            ++wins;
        } else {
            ++losses;
        }
    }

    const auto speed = [](const MeasuredEngine& engine) {
        return engine.milliseconds > 0.0 ? static_cast<double>(engine.nodes) * 1000.0 / engine.milliseconds : 0.0;
    };
    long peak_rss_kb = 0; // Linux 以外では測らず0を表示する（#555）
#if defined(__linux__)
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0) {
        peak_rss_kb = usage.ru_maxrss;
    }
#endif
    std::cout << "summary opponent=" << kind << " games=" << games << " wins=" << wins << " losses=" << losses
              << " draws=" << draws << " illegal_outputs=" << illegal_outputs
              << " subject_nps=" << speed(measured_subject) << " opponent_nps=" << speed(measured_opponent)
              << " peak_rss_kb=" << peak_rss_kb << "\n";
    return illegal_outputs == 0 ? 0 : 1;
}
