#include "kadoka/official/match_hooks.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/official/selfplay_records.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/trainer_v1/trainer_v1.hpp"
#include "kadoka/training/checkpoint_store.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::official {
namespace {

namespace runtime = kadoka::shogi::runtime;
using kadoka::trainer_v1::KeyMode;
using kadoka::trainer_v1::TrainerV1;

// 経路の違いを区別するkeyで学習と指し手選択をそろえます（train フックと同じ）。
constexpr KeyMode kKeyMode = KeyMode::history_aware;
// 対局の用途ごとに乱数の種を分けるための値です。
constexpr std::uint64_t kSelfplaySeedTag = 1;
constexpr std::uint64_t kEvaluateSeedTag = 2;
// 公式モデルの rating の基準値です。
constexpr double kBaseRating = 1500.0;

/*
{
  "責務": {
    "mix_seed": "世代・用途・局番号・手番から乱数の種を作る（splitmix64）"
  },
  "引数": {
    "generation": "世代番号", "tag": "用途", "game": "局番号", "side": "0 は先手、1 は後手"
  },
  "戻り値": {
    "seed": "同じ入力なら同じ種"
  }
}
*/
std::uint64_t mix_seed(std::uint64_t generation, std::uint64_t tag, std::uint64_t game, std::uint64_t side) {
    std::uint64_t value = 0;
    for (const std::uint64_t part : {generation, tag, game, side}) {
        value += part + 0x9E3779B97F4A7C15ULL;
        value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9ULL;
        value = (value ^ (value >> 27U)) * 0x94D049BB133111EBULL;
        value ^= value >> 31U;
    }
    return value;
}

/*
{
  "責務": {
    "TrainerV1Engine": "trainer_v1 の統計から指し手を選ぶ Engine。runtime は着手列を渡さないため、局面の変化から経路を復元する"
  },
  "フィールド": {
    "trainer_": "統計（null は学習前）", "current_": "復元した経路の末尾の局面", "moves_": "開始局面からの着手列（USI）",
    "chosen_": "直前に自分が返した手", "rng_": "手の選択に使う乱数"
  },
  "補足": "1局だけに使います。"
}
*/
class TrainerV1Engine final : public shogi::Engine {
  public:
    /*
    {
      "責務": {
        "TrainerV1Engine": "統計・開始局面・乱数の種を受け取る"
      },
      "引数": {
        "trainer": "統計（null は学習前）", "initial": "開始局面", "seed": "乱数の種"
      }
    }
    */
    TrainerV1Engine(std::shared_ptr<const TrainerV1> trainer, const shogi::Position& initial, std::uint64_t seed)
        : trainer_(std::move(trainer)), current_(initial), rng_(seed) {}

    /*
    {
      "責務": {
        "name": "表示名を返す"
      },
      "戻り値": {
        "name": "表示名"
      }
    }
    */
    [[nodiscard]] std::string name() const override {
        return "trainer_v1";
    }

    /*
    {
      "責務": {
        "search": "指し手を1つ選んで返す"
      },
      "引数": {
        "position": "探索する局面", "limits": "使わない"
      },
      "戻り値": {
        "result": "選んだ手（score_cp は統計の件数）"
      },
      "エラー": {
        "std::runtime_error": "開始局面からの経路を復元できない、または合法手が無い場合"
      }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override {
        return search_root_candidates(position, limits, 0).result;
    }

    /*
    {
      "責務": {
        "search_root_candidates": "指し手を選び、統計の件数が多い順の候補（選んだ手を必ず含む）と共に返す"
      },
      "処理": [
        "経路を現在の局面まで進める",
        "統計があれば件数に比例して、無ければ合法手から等確率で選ぶ"
      ],
      "引数": {
        "position": "探索する局面", "limits": "使わない", "top_n": "候補の上限（0 は候補なし）"
      },
      "戻り値": {
        "root": "選んだ手と候補"
      },
      "副作用": {
        "経路と乱数": "更新する"
      },
      "エラー": {
        "std::runtime_error": "経路を復元できない、または合法手が無い場合"
      }
    }
    */
    [[nodiscard]] shogi::RootSearchResult
    search_root_candidates(const shogi::Position& position, const shogi::SearchLimits&, std::size_t top_n) override {
        follow(position);
        const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
        if (legal.empty()) {
            throw std::runtime_error("trainer_v1 engine has no legal move");
        }

        // 合法手ごとに、同じ経路で過去に選ばれた件数を引きます。
        std::vector<std::pair<std::uint64_t, shogi::Move>> counted;
        counted.reserve(legal.size());
        const kadoka::trainer_v1::KeyStatistics* statistics = find_statistics(position);
        std::uint64_t total = 0;
        for (const shogi::Move& move : legal) {
            std::uint64_t count = 0;
            if (statistics != nullptr) {
                const auto found = statistics->chosen_counts.find(shogi::move_to_usi(move));
                if (found != statistics->chosen_counts.end()) {
                    count = found->second;
                }
            }
            total += count;
            counted.emplace_back(count, move);
        }

        std::size_t picked = 0;
        if (total == 0) {
            picked = static_cast<std::size_t>(rng_() % counted.size());
        } else {
            std::uint64_t ticket = rng_() % total;
            while (ticket >= counted[picked].first) {
                ticket -= counted[picked].first;
                ++picked;
            }
        }
        const std::pair<std::uint64_t, shogi::Move> choice = counted[picked];
        chosen_ = choice.second;

        shogi::RootSearchResult root;
        root.result.best_move = choice.second;
        root.result.score_cp = static_cast<std::int32_t>(choice.first);
        if (top_n == 0) {
            return root;
        }
        std::stable_sort(counted.begin(), counted.end(),
                         [](const auto& lhs, const auto& rhs) { return lhs.first > rhs.first; });
        if (counted.size() > top_n) {
            counted.resize(top_n);
        }
        const std::string chosen_usi = shogi::move_to_usi(choice.second);
        const bool included = std::any_of(counted.begin(), counted.end(), [&](const auto& entry) {
            return shogi::move_to_usi(entry.second) == chosen_usi;
        });
        if (!included) {
            counted.back() = choice;
        }
        for (const auto& [count, move] : counted) {
            root.candidates.push_back(shogi::RootCandidate{move, static_cast<std::int32_t>(count)});
        }
        return root;
    }

  private:
    /*
    {
      "責務": {
        "follow": "経路の末尾を対局中の局面まで進める"
      },
      "処理": [
        "末尾と同じ局面なら何もしない",
        "相手の1手、または自分の直前の手と相手の1手で到達する手順を探して積む"
      ],
      "引数": {
        "position": "対局中の局面"
      },
      "エラー": {
        "std::runtime_error": "到達する手順が無い場合"
      }
    }
    */
    void follow(const shogi::Position& position) {
        if (shogi::detail::same_position(current_, position)) {
            return;
        }
        if (chosen_) {
            const shogi::Position own = current_.after_move(*chosen_);
            if (advance(own, position, shogi::move_to_usi(*chosen_))) {
                return;
            }
        } else if (advance(current_, position, std::nullopt)) {
            return;
        }
        throw std::runtime_error("trainer_v1 engine cannot follow the game history");
    }

    /*
    {
      "責務": {
        "advance": "from から1手で target になる手があれば、経路へ積む"
      },
      "引数": {
        "from": "手を探す局面", "target": "到達先", "own_move": "from の直前に指した自分の手（無ければ空）"
      },
      "戻り値": {
        "found": "積めた場合 true"
      }
    }
    */
    bool advance(const shogi::Position& from, const shogi::Position& target,
                 const std::optional<std::string>& own_move) {
        for (const shogi::Move& move : shogi::generate_legal_moves(from)) {
            const shogi::Position next = from.after_move(move);
            if (shogi::detail::same_position(next, target)) {
                if (own_move) {
                    moves_.push_back(*own_move);
                }
                moves_.push_back(shogi::move_to_usi(move));
                current_ = next;
                chosen_.reset();
                return true;
            }
        }
        return false;
    }

    /*
    {
      "責務": {
        "find_statistics": "現在の経路の統計を返す"
      },
      "引数": {
        "position": "現在の局面"
      },
      "戻り値": {
        "statistics": "一致する統計。無ければ null"
      }
    }
    */
    [[nodiscard]] const kadoka::trainer_v1::KeyStatistics* find_statistics(const shogi::Position& position) const {
        if (!trainer_) {
            return nullptr;
        }
        kadoka::training_sample::TrainingSample sample;
        sample.position_sfen = position.to_sfen();
        sample.moves_usi = moves_;
        const auto found = trainer_->stats().find(TrainerV1::make_key(kKeyMode, sample));
        return found == trainer_->stats().end() ? nullptr : &found->second;
    }

    std::shared_ptr<const TrainerV1> trainer_;
    shogi::Position current_;
    std::vector<std::string> moves_{};
    std::optional<shogi::Move> chosen_{};
    std::mt19937_64 rng_;
};

/*
{
  "責務": {
    "check_settings": "対局の口と条件を検査する"
  },
  "引数": {
    "factory": "Engine を作る口", "settings": "対局条件"
  },
  "エラー": {
    "std::invalid_argument": "口が未設定、対局数か手数の上限が0の場合"
  }
}
*/
void check_settings(const EngineFactory& factory, const MatchSettings& settings) {
    if (!factory) {
        throw std::invalid_argument("engine factory must be set");
    }
    if (settings.games == 0 || settings.max_plies == 0) {
        throw std::invalid_argument("games and max_plies must be 1 or more");
    }
}

/*
{
  "責務": {
    "play_game": "2つの Engine を1局対局させ、途中停止を失敗にする"
  },
  "引数": {
    "black": "先手の Engine", "white": "後手の Engine", "settings": "対局条件"
  },
  "戻り値": {
    "result": "対局結果"
  },
  "エラー": {
    "std::runtime_error": "Engine の失敗などで対局が途中で止まった場合"
  }
}
*/
runtime::MatchResult play_game(shogi::Engine& black, shogi::Engine& white, const MatchSettings& settings) {
    runtime::MatchLimits limits;
    limits.max_plies = settings.max_plies;
    runtime::MatchResult result = runtime::run_headless_match(black, white, settings.initial, limits);
    if (result.stopped_side) {
        throw std::runtime_error("match stopped before a result");
    }
    return result;
}

/*
{
  "責務": {
    "rating_from_score": "公式モデルを基準にした候補の rating を得点率から求める"
  },
  "引数": {
    "score": "候補の得点（勝ち1、引き分け0.5の和）", "games": "対局数（1以上）"
  },
  "戻り値": {
    "rating": "1500 + Elo 差"
  }
}
*/
double rating_from_score(double score, std::uint64_t games) {
    const double count = static_cast<double>(games);
    const double rate = std::clamp(score / count, 0.5 / count, 1.0 - 0.5 / count);
    return kBaseRating - 400.0 * std::log10(1.0 / rate - 1.0);
}

} // namespace

EngineFactory make_trainer_v1_engine_factory() {
    auto cache = std::make_shared<std::map<std::string, std::shared_ptr<const TrainerV1>>>();
    return [cache](const best::ArtifactReference& model, const shogi::Position& initial,
                   std::uint64_t seed) -> std::unique_ptr<shogi::Engine> {
        std::shared_ptr<const TrainerV1> trainer;
        if (model.version != kUntrainedModelVersion) {
            auto& cached = (*cache)[model.version];
            if (!cached) {
                // dataset版は版から分からないため照合せず、学習設定の config_hash を照合します。
                const kadoka::training::CheckpointCompatibility expected{
                    kadoka::trainer_v1::training_config_hash(kKeyMode), ""};
                const auto state = kadoka::training::load_checkpoint(model.version, expected);
                auto loaded = std::make_shared<TrainerV1>(TrainerV1::deserialize_stats(kKeyMode, state.weights));
                if (loaded->accepted_count() != state.step) {
                    throw std::runtime_error("checkpoint step does not match the trainer statistics");
                }
                cached = std::move(loaded);
            }
            trainer = cached;
        }
        return std::make_unique<TrainerV1Engine>(std::move(trainer), initial, seed);
    };
}

std::function<std::string(const GenerationContext&)>
make_match_selfplay_hook(EngineFactory factory, std::filesystem::path dataset_dir, MatchSettings settings) {
    check_settings(factory, settings);
    if (dataset_dir.empty()) {
        throw std::invalid_argument("dataset directory must not be empty");
    }
    return [factory = std::move(factory), dataset_dir = std::move(dataset_dir),
            settings = std::move(settings)](const GenerationContext& context) -> std::string {
        const best::ArtifactReference& champion = context.champion;
        // 直前の公式モデルが無い世代（初回）は、公式モデル同士で対局します。
        const best::ArtifactReference& opponent =
            context.previous_champion.id.empty() ? context.champion : context.previous_champion;

        std::vector<kadoka::training_sample::TrainingSample> samples;
        for (std::uint64_t game = 0; game < settings.games; ++game) {
            const bool champion_is_black = game % 2 == 0;
            GameRecord record;
            record.initial = settings.initial;
            record.black_model = champion_is_black ? champion : opponent;
            record.white_model = champion_is_black ? opponent : champion;
            const auto black =
                factory(record.black_model, settings.initial, mix_seed(context.generation, kSelfplaySeedTag, game, 0));
            const auto white =
                factory(record.white_model, settings.initial, mix_seed(context.generation, kSelfplaySeedTag, game, 1));
            RecordingEngine black_recorder(*black);
            RecordingEngine white_recorder(*white);
            runtime::MatchResult result = play_game(black_recorder, white_recorder, settings);
            record.moves = std::move(result.accepted_moves);
            record.outcome = result.outcome;
            record.black_records = black_recorder.records();
            record.white_records = white_recorder.records();
            for (auto& sample : build_game_samples(record)) {
                samples.push_back(std::move(sample));
            }
        }
        if (samples.empty()) {
            throw std::runtime_error("selfplay produced no samples");
        }

        const std::filesystem::path path =
            dataset_dir / ("generation-" + std::to_string(context.generation)) / "selfplay.jsonl";
        std::filesystem::path temporary = path;
        temporary += ".tmp";
        write_samples_jsonl(temporary, samples);
        std::filesystem::rename(temporary, path);
        return path.string();
    };
}

std::function<EvaluationPair(const GenerationContext&, const best::ArtifactReference&)>
make_match_evaluate_hook(EngineFactory factory, MatchSettings settings) {
    check_settings(factory, settings);
    return [factory = std::move(factory), settings = std::move(settings)](
               const GenerationContext& context, const best::ArtifactReference& candidate) -> EvaluationPair {
        std::vector<best::MatchOutcome> candidate_outcomes;
        std::vector<best::MatchOutcome> champion_outcomes;
        double candidate_score = 0.0;
        for (std::uint64_t game = 0; game < settings.games; ++game) {
            const bool candidate_is_black = game % 2 == 0;
            const auto black = factory(candidate_is_black ? candidate : context.champion, settings.initial,
                                       mix_seed(context.generation, kEvaluateSeedTag, game, 0));
            const auto white = factory(candidate_is_black ? context.champion : candidate, settings.initial,
                                       mix_seed(context.generation, kEvaluateSeedTag, game, 1));
            const runtime::MatchResult result = play_game(*black, *white, settings);

            league::GameResult game_result = league::GameResult::draw;
            if (result.outcome.winner) {
                const bool black_won = *result.outcome.winner == shogi::Color::Black;
                game_result = black_won ? league::GameResult::black_win : league::GameResult::white_win;
                candidate_score += black_won == candidate_is_black ? 1.0 : 0.0;
            } else {
                candidate_score += 0.5;
            }
            candidate_outcomes.push_back(best::MatchOutcome{candidate_is_black, game_result});
            champion_outcomes.push_back(best::MatchOutcome{!candidate_is_black, game_result});
        }

        EvaluationPair pair;
        pair.champion = best::tally_match_results(context.champion, champion_outcomes, kBaseRating);
        pair.candidate = best::tally_match_results(candidate, candidate_outcomes,
                                                   rating_from_score(candidate_score, settings.games));
        return pair;
    };
}

} // namespace kadoka::official
