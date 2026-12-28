#include "kadoka/mine_fox/experiment.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <set>
#include <stdexcept>

namespace kadoka::shogi::mine_fox {

namespace {

/*
{
  "責務": { "CountingFox": "FoxEngine の呼び出しを数え、未学習局面の割合を測る" },
  "フィールド": { "fox": "包む Engine", "searches": "指した回数", "unknown": "N(s)=0 だった回数" }
}
*/
class CountingFox final : public Engine {
  public:
    /*
    {
      "責務": { "CountingFox": "評価用の FoxEngine を作る" },
      "引数": { "store": "経験表", "config": "プレイ設定" }
    }
    */
    CountingFox(std::shared_ptr<ExperienceStore> store, FoxEngineConfig config) : fox(std::move(store), config) {}

    /*
    {
      "責務": { "name": "包んだ Engine の名前を返す" },
      "戻り値": { "name": "lonely_fox_kon" }
    }
    */
    [[nodiscard]] std::string name() const override {
        return fox.name();
    }

    /*
    {
      "責務": { "search": "着手を委ね、未学習局面を数える" },
      "引数": { "position": "局面", "limits": "上限" },
      "戻り値": { "result": "FoxEngine の結果" },
      "副作用": { "searches": "増える", "unknown": "未学習なら増える" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        SearchResult result = fox.search(position, limits);
        ++searches;
        if (fox.last_trace().state_visits == 0.0) {
            ++unknown;
        }
        return result;
    }

    using Engine::search;

    FoxEngine fox;
    std::uint64_t searches{0};
    std::uint64_t unknown{0};
};

} // namespace

/*
{
  "責務": { "UniformLegalEngine": "乱数列を初期化する" },
  "引数": { "seed": "乱数の種" }
}
*/
UniformLegalEngine::UniformLegalEngine(std::uint64_t seed) : rng_(seed) {}

/*
{
  "責務": { "name": "基準相手の名前を返す" },
  "戻り値": { "name": "uniform_legal" }
}
*/
std::string UniformLegalEngine::name() const {
    return "uniform_legal";
}

/*
{
  "責務": { "search": "合法手から一様に1手を選ぶ" },
  "引数": { "position": "局面", "limits": "使わない" },
  "戻り値": { "result": "選んだ手。無ければ投了" }
}
*/
SearchResult UniformLegalEngine::search(const Position& position, const SearchLimits&) {
    SearchResult result;
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.action = EngineAction::Resign;
        return result;
    }
    result.best_move = moves[rng_.next_index(moves.size())];
    result.nodes = moves.size();
    return result;
}

/*
{
  "責務": { "run_experiment": "世代ごとに学習と評価を行う" },
  "引数": { "store": "経験表", "opponent": "相手", "config": "実験条件", "opening": "開始局面" },
  "戻り値": { "rows": "世代順の指標" },
  "エラー": { "std::invalid_argument": "設定が不正" }
}
*/
std::vector<GenerationRow> run_experiment(const std::shared_ptr<ExperienceStore>& store, Engine& opponent,
                                          const ExperimentConfig& config, const Position& opening) {
    if (!store || config.generations == 0 || config.evaluation_games == 0) {
        throw std::invalid_argument("invalid experiment config");
    }
    std::set<std::string> position_keys;
    std::set<std::string> path_keys;
    std::vector<GenerationRow> rows;
    for (std::uint32_t generation = 0; generation < config.generations; ++generation) {
        const SelfPlayReport played = run_self_play(store, config.self_play, opening);
        for (const std::vector<std::string>& moves : played.game_moves) {
            Position position = opening;
            std::string path;
            for (const std::string& usi : moves) {
                const std::string key = make_position_key(position);
                position_keys.insert(key);
                path_keys.insert(path + "|" + key);
                const std::optional<Move> move = move_from_usi(position, usi);
                if (!move) {
                    throw std::logic_error("self play recorded an illegal move");
                }
                position = position.after_move(*move);
                path += " " + usi;
            }
        }
        FoxEngineConfig evaluation = config.self_play.engine;
        evaluation.exploration.kind = ExplorationKind::Greedy;
        CountingFox fox(store, evaluation);
        GenerationRow row;
        row.generation = store->generation();
        row.evaluation = run_comparison(fox, opponent, config.evaluation_games, opening, config.evaluation_limits);
        row.unknown_position_rate =
            fox.searches == 0 ? 0.0 : static_cast<double>(fox.unknown) / static_cast<double>(fox.searches);
        row.store = store->metrics();
        row.visited_position_keys = position_keys.size();
        row.visited_path_keys = path_keys.size();
        rows.push_back(row);
    }
    return rows;
}

} // namespace kadoka::shogi::mine_fox
