#include "kadoka/flat_monte_carlo/flat_monte_carlo.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/successor/sf_gpi_league.hpp"
#include "kadoka/successor/sf_gpi_learning.hpp"

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/resource.h>
#endif

namespace {

using namespace kadoka::shogi;
using namespace kadoka::shogi::successor;

/*
{
  "責務": { "FirstLegal": "合法手の先頭を指す下限の比較相手" }
}
*/
class FirstLegal final : public Engine {
  public:
    /*
    {
      "責務": { "name": "固定名を返す" },
      "戻り値": { "name": "first_legal" }
    }
    */
    [[nodiscard]] std::string name() const override {
        return "first_legal";
    }

    /*
    {
      "責務": { "search": "合法手の先頭を返す" },
      "引数": { "position": "局面", "limits": "使わない" },
      "戻り値": { "result": "先頭の合法手" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits&) override {
        SearchResult result;
        const auto moves = generate_legal_moves(position);
        if (!moves.empty()) {
            result.best_move = moves.front();
            result.nodes = 1;
        }
        return result;
    }
};

/*
{
  "責務": { "peak_rss_kib": "このプロセスの最大常駐メモリを KiB で返す" },
  "戻り値": { "kib": "取得できない環境では 0" },
  "補足": ["Windows での計測は未対応（#552）"]
}
*/
long peak_rss_kib() {
#ifdef _WIN32
    return 0;
#else
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
        return 0;
    }
#ifdef __APPLE__
    return usage.ru_maxrss / 1024;
#else
    return usage.ru_maxrss;
#endif
#endif
}

/*
{
  "責務": { "load_config": "設定ファイルを読む。パスが空なら既定の preset" },
  "引数": { "path": "設定ファイル" },
  "戻り値": { "config": "設定" },
  "エラー": { "std::invalid_argument": "開けない、または形式が不正" }
}
*/
SuccessorFeatureGpiConfig load_config(const std::string& path) {
    if (path.empty()) {
        return {};
    }
    std::ifstream in(path);
    if (!in) {
        throw std::invalid_argument("cannot open config: " + path);
    }
    return parse_config(std::string(std::istreambuf_iterator<char>(in), {}));
}

/*
{
  "責務": { "print_measure": "計測値を 1 行で出す" },
  "引数": { "label": "個体の表示名", "engine": "計測済みの Engine" }
}
*/
void print_measure(const std::string& label, const MeasuredEngine& engine) {
    const std::uint64_t calls = engine.calls == 0 ? 1 : engine.calls;
    std::cout << "measure " << label << " calls=" << engine.calls << " avg_us=" << engine.total_us / calls
              << " max_us=" << engine.max_us << " avg_nodes=" << engine.nodes / calls
              << " node_violations=" << engine.node_violations << " time_violations=" << engine.time_violations << '\n';
}

} // namespace

/*
{
  "責務": { "main": "学習・リーグ評価・単体計測を実行する" },
  "処理": [
    "train OUT [GAMES]: 自己対局で学習し、来歴つきの設定を OUT へ書く",
    "league [CONFIG] : 対象・アブレーション・未見相手を同じ node 予算で先後交換して対局する",
    "measure [CONFIG]: GPI 同士だけを対局し、速度・停止遵守・最大常駐メモリを出す"
  ],
  "引数": { "argc": "引数の数", "argv": "引数" },
  "戻り値": { "code": "成功 0、使い方の誤り 2、実行の失敗 1" }
}
*/
int main(int argc, char** argv) {
    try {
        const std::string command = argc > 1 ? argv[1] : "";
        if (command == "train" && argc > 2) {
            LearningRecipe recipe;
            if (argc > 3) {
                recipe.games = static_cast<std::uint32_t>(std::stoul(argv[3]));
            }
            const SuccessorFeatureGpiConfig initial;
            const LearningResult result = train_successor_features(initial, recipe);
            std::ofstream out(argv[2]);
            out << serialize_provenance(initial, recipe, result) << serialize_config(result.config);
            if (!out) {
                throw std::runtime_error("cannot write config");
            }
            std::cout << serialize_provenance(initial, recipe, result) << serialize_config(result.config);
            return 0;
        }
        if (command != "league" && command != "measure") {
            std::cerr << "usage: train OUT [GAMES] | league [CONFIG] | measure [CONFIG]\n";
            return 2;
        }
        const std::string path = argc > 2 ? argv[2] : "";
        const SuccessorFeatureGpiConfig config = load_config(path);

        // 予算と開始局面は暫定値（#552）。全個体に同じ node 上限を与える
        runtime::MatchLimits limits;
        limits.black_search.node_limit = 64;
        limits.white_search.node_limit = 64;
        limits.black_search.time_limit = std::chrono::milliseconds(2000);
        limits.white_search.time_limit = std::chrono::milliseconds(2000);
        limits.max_plies = 160;

        SuccessorFeatureGpiEngine full(config);
        SuccessorFeatureGpiEngine single({{config.policies.front()}, config.reward_weights});
        SuccessorFeatureGpiEngine material({config.policies, {config.reward_weights[0], 0.0, 0.0}});
        SuccessorFeatureGpiEngine preset;
        // 評価時間を抑えるため playout の手数上限を短くする（暫定、#552）
        flat_monte_carlo::FlatMonteCarloConfig monte_carlo_config;
        monte_carlo_config.rollout_cap = 32;
        flat_monte_carlo::FlatMonteCarloEngine monte_carlo(monte_carlo_config);
        FirstLegal first_legal;

        if (command == "measure") {
            MeasuredEngine black(full);
            MeasuredEngine white(full);
            const auto played = runtime::run_headless_match(black, white, Position::startpos(), limits);
            std::cout << "plies=" << played.accepted_moves.size() << '\n';
            print_measure("gpi_black", black);
            print_measure("gpi_white", white);
            std::cout << "peak_rss_kib=" << peak_rss_kib() << '\n';
            return 0;
        }

        std::vector<std::string> labels{"gpi_full", "gpi_single_policy", "gpi_material_only", "flat_monte_carlo",
                                        "first_legal"};
        std::vector<Engine*> inner{&full, &single, &material, &monte_carlo, &first_legal};
        if (!path.empty()) {
            labels.push_back("gpi_preset");
            inner.push_back(&preset);
        }
        std::vector<MeasuredEngine> measured;
        measured.reserve(inner.size());
        std::vector<LeagueEntrant> entrants;
        for (std::size_t i = 0; i < inner.size(); ++i) {
            measured.emplace_back(*inner[i]);
            entrants.push_back({make_participant(labels[i], labels[i] + serialize_config(config)), &measured[i]});
        }
        // 対象 gpi_full の行だけを出すため、対象を含む 2 者の組を順に対局する
        const std::vector<Position> openings = make_openings(8, 6, 20552);
        for (std::size_t i = 1; i < entrants.size(); ++i) {
            const LeagueSummary summary = run_league({entrants[0], entrants[i]}, openings, limits);
            const Wdl wdl = summary.pairs.at({entrants[0].participant.id.value, entrants[i].participant.id.value});
            std::cout << "wdl gpi_full vs " << labels[i] << " games=" << summary.games << " win=" << wdl.win
                      << " draw=" << wdl.draw << " loss=" << wdl.loss << " unresolved=" << wdl.unresolved
                      << " unresolved_material=" << wdl.unresolved_material << " illegal=" << summary.illegal_outputs
                      << '\n'
                      << std::flush;
        }
        for (std::size_t i = 0; i < measured.size(); ++i) {
            print_measure(labels[i], measured[i]);
        }
        std::cout << "peak_rss_kib=" << peak_rss_kib() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
