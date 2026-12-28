#include "kadoka/dormant/dormant_ai.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/manifest.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::dormant {
namespace {

/*
{
  "責務": { "SearchCancelled": "中断要求を評価関数から探索の外へ伝える内部の例外" }
}
*/
struct SearchCancelled {};

/*
{
  "責務": { "ModelEvaluator": "固定モデルの予測をセンチポーンの評価値にし、中断要求を確認する" },
  "フィールド": { "weights_": "重みと末尾の切片（参照）", "cancel_": "中断要求の旗（参照）" }
}
*/
class ModelEvaluator final : public alpha_beta::Evaluator {
  public:
    /*
    {
      "責務": { "ModelEvaluator": "重みと旗の参照を受け取る" },
      "引数": { "weights": "重み", "cancel": "中断の旗" }
    }
    */
    ModelEvaluator(const std::vector<double>& weights, const std::atomic<bool>& cancel)
        : weights_(weights), cancel_(cancel) {}

    /*
    {
      "責務": { "evaluate": "特徴量と重みの内積に切片を加え、±500000 の整数にする" },
      "引数": { "position": "評価する局面" },
      "戻り値": { "score": "手番側の評価値" },
      "エラー": { "SearchCancelled": "中断要求がある場合" }
    }
    */
    [[nodiscard]] int evaluate(const shogi::Position& position) const override {
        if (cancel_.load(std::memory_order_relaxed)) {
            throw SearchCancelled{};
        }
        const std::vector<double> features = shogi_features(position);
        double value = weights_.back();
        for (std::size_t i = 0; i < features.size(); ++i) {
            value += weights_[i] * features[i];
        }
        return static_cast<int>(std::clamp(std::round(value * kCentipawnScale), -500000.0, 500000.0));
    }

  private:
    const std::vector<double>& weights_;
    const std::atomic<bool>& cancel_;
};

/*
{
  "責務": { "TimedEngine": "Engine を包み、1手の時間とノード数を記録する" },
  "フィールド": { "inner_": "測る Engine", "times_ms": "各手の時間", "nodes": "ノード数の合計" }
}
*/
class TimedEngine final : public shogi::Engine {
  public:
    std::vector<double> times_ms{};
    std::uint64_t nodes = 0;

    /*
    {
      "責務": { "TimedEngine": "測る Engine の参照を受け取る" },
      "引数": { "inner": "測る Engine" }
    }
    */
    explicit TimedEngine(shogi::Engine& inner) : inner_(inner) {}

    /*
    {
      "責務": { "name": "内側の Engine の名前を返す" },
      "戻り値": { "name": "名前" }
    }
    */
    [[nodiscard]] std::string name() const override {
        return inner_.name();
    }

    /*
    {
      "責務": { "search": "内側の探索を呼び、時間とノード数を記録する" },
      "引数": { "position": "局面", "limits": "上限" },
      "戻り値": { "result": "内側の結果" }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override {
        const auto started = std::chrono::steady_clock::now();
        shogi::SearchResult result = inner_.search(position, limits);
        times_ms.push_back(
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
        nodes += result.nodes;
        return result;
    }

  private:
    shogi::Engine& inner_;
};

/*
{
  "責務": { "number_text": "実数を往復可能な17桁の文字列にする" },
  "引数": { "value": "実数" },
  "戻り値": { "text": "文字列" }
}
*/
std::string number_text(double value) {
    std::ostringstream out;
    out.precision(17);
    out << value;
    return out.str();
}

/*
{
  "責務": { "position_key": "手数を除いた局面の同一性の鍵を作る" },
  "引数": { "position": "局面" },
  "戻り値": { "key": "SFEN の盤面・手番・持ち駒" }
}
*/
std::string position_key(const shogi::Position& position) {
    const std::string sfen = position.to_sfen();
    return sfen.substr(0, sfen.rfind(' '));
}

} // namespace

std::vector<double> shogi_features(const shogi::Position& position) {
    std::vector<double> features(kShogiFeatureCount, 0.0);
    const shogi::Color own = position.side_to_move();
    for (const shogi::Piece& piece : position.board()) {
        if (piece.empty() || piece.type == shogi::PieceType::King) {
            continue;
        }
        /* 生駒は 0..6、成駒は 7..12（PieceType の並びで玉を飛ばす）。 */
        const auto type = static_cast<std::size_t>(piece.type);
        const std::size_t index = type < static_cast<std::size_t>(shogi::PieceType::King) ? type - 1 : type - 2;
        features[index] += piece.color == own ? 0.25 : -0.25;
    }
    for (std::size_t i = 0; i < 7; ++i) {
        const auto type = static_cast<shogi::PieceType>(i + 1);
        const int diff = static_cast<int>(position.hand_count(own, type)) -
                         static_cast<int>(position.hand_count(shogi::opposite(own), type));
        features[13 + i] = 0.25 * diff;
    }
    const alpha_beta::MaterialEvaluator material;
    const alpha_beta::KingSafetyEvaluator king_safety;
    features[20] = (king_safety.evaluate(position) - material.evaluate(position)) / 100.0;
    return features;
}

GenerationData make_generation_data(const GenerationRecipe& recipe) {
    if (recipe.generation == 0 || recipe.train_positions == 0 || recipe.holdout_positions == 0 ||
        recipe.min_plies > recipe.max_plies || recipe.teacher_depth < 1) {
        throw std::invalid_argument("dormant_library の recipe の値が範囲外");
    }
    const shogi::Position start =
        recipe.start_sfen.empty() ? shogi::Position::startpos() : shogi::Position::from_sfen(recipe.start_sfen);
    const alpha_beta::MaterialEvaluator material;
    const alpha_beta::KingSafetyEvaluator king_safety;
    const alpha_beta::Evaluator& teacher = recipe.teacher == TeacherKind::material
                                               ? static_cast<const alpha_beta::Evaluator&>(material)
                                               : static_cast<const alpha_beta::Evaluator&>(king_safety);
    const alpha_beta::AlphaBetaSearch searcher(teacher);
    alpha_beta::SearchOptions options;
    options.max_depth = recipe.teacher_depth;

    std::mt19937_64 rng(recipe.seed);
    const std::size_t wanted = recipe.train_positions + recipe.holdout_positions;
    std::set<std::string> seen;
    GenerationData data;
    /* 重複局面が多い recipe で止まらなくなることを避けるため、試行回数に上限を置く。 */
    for (std::size_t attempt = 0; seen.size() < wanted && attempt < wanted * 20; ++attempt) {
        const unsigned plies =
            recipe.min_plies + static_cast<unsigned>(rng() % (recipe.max_plies - recipe.min_plies + 1U));
        shogi::Position position = start;
        for (unsigned i = 0; i < plies; ++i) {
            const std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);
            if (moves.empty()) {
                break;
            }
            position = position.after_move(moves[static_cast<std::size_t>(rng() % moves.size())]);
        }
        if (shogi::generate_legal_moves(position).empty() || !seen.insert(position_key(position)).second) {
            continue;
        }
        const double score = searcher.search(position, options).score / kCentipawnScale;
        Sample sample{shogi_features(position), std::clamp(score, -3.0, 3.0), recipe.generation};
        auto& target = data.holdout.size() < recipe.holdout_positions ? data.holdout : data.train;
        target.push_back(std::move(sample));
    }
    if (seen.size() < wanted) {
        throw std::invalid_argument("dormant_library の recipe から必要な数の局面を作れない");
    }
    return data;
}

std::string serialize_recipes(const std::vector<GenerationRecipe>& recipes) {
    std::ostringstream out;
    out << "kadoka.dormant_library.recipe.v1\n";
    for (const GenerationRecipe& recipe : recipes) {
        out << recipe.generation << '\t' << recipe.seed << '\t' << recipe.train_positions << '\t'
            << recipe.holdout_positions << '\t' << recipe.min_plies << '\t' << recipe.max_plies << '\t'
            << recipe.start_sfen << '\t' << (recipe.teacher == TeacherKind::material ? "material" : "king_safety")
            << '\t' << recipe.teacher_depth << '\n';
    }
    return out.str();
}

std::string_view variant_name(Variant variant) noexcept {
    switch (variant) {
    case Variant::full:
        return "full";
    case Variant::no_isolation:
        return "no_isolation";
    case Variant::no_distill:
        return "no_distill";
    case Variant::no_replay:
        return "no_replay";
    case Variant::pure:
        return "pure";
    }
    return "unknown";
}

std::string serialize_model(const DormantModel& model) {
    std::ostringstream out;
    out << kModelFormatId << '\n'
        << "feature_schema=" << kShogiFeatureSchemaId << '\n'
        << "variant=" << variant_name(model.variant) << '\n'
        << "replay_capacity=" << model.config.replay_capacity_per_generation << '\n'
        << "replay_batch=" << model.config.replay_batch_size << '\n'
        << "learning_rate=" << number_text(model.config.learning_rate) << '\n'
        << "distill_weight=" << number_text(model.config.distill_weight) << '\n'
        << "epochs=" << model.config.epochs << '\n'
        << "seed=" << model.config.seed << '\n'
        << "generations=" << model.generations << '\n'
        << "recipe_hash=" << model.recipe_hash << '\n'
        << "weights=";
    for (const double weight : model.weights) {
        out << number_text(weight) << ' ';
    }
    out << "\nowner=";
    for (const std::uint32_t owner : model.owner) {
        out << owner << ' ';
    }
    out << '\n';
    return out.str();
}

DormantModel deserialize_model(const std::string& text) {
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line != kModelFormatId) {
        throw std::invalid_argument("dormant_library モデルの版が違う");
    }
    std::map<std::string, std::string> fields;
    while (std::getline(in, line)) {
        const std::size_t split = line.find('=');
        if (split == std::string::npos || !fields.emplace(line.substr(0, split), line.substr(split + 1)).second) {
            throw std::invalid_argument("dormant_library モデルの行が不正");
        }
    }
    const auto field = [&fields](const char* key) {
        const auto found = fields.find(key);
        if (found == fields.end()) {
            throw std::invalid_argument("dormant_library モデルの項目が足りない");
        }
        return found->second;
    };
    const auto number = [](const std::string& value) {
        std::size_t used = 0;
        double parsed = 0.0;
        try {
            parsed = std::stod(value, &used);
        } catch (const std::out_of_range&) {
            throw std::invalid_argument("dormant_library モデルの数値が範囲外");
        }
        if (used != value.size() || !std::isfinite(parsed)) {
            throw std::invalid_argument("dormant_library モデルの数値が不正");
        }
        return parsed;
    };
    const auto count = [](const std::string& value) {
        if (value.empty() || value.size() > 19 || value.find_first_not_of("0123456789") != std::string::npos) {
            throw std::invalid_argument("dormant_library モデルの整数が不正");
        }
        return static_cast<std::uint64_t>(std::stoull(value));
    };
    if (field("feature_schema") != kShogiFeatureSchemaId) {
        throw std::invalid_argument("dormant_library モデルの特徴 schema が違う");
    }
    DormantModel model;
    const std::string variant = field("variant");
    bool known = false;
    for (const Variant candidate :
         {Variant::full, Variant::no_isolation, Variant::no_distill, Variant::no_replay, Variant::pure}) {
        if (variant == variant_name(candidate)) {
            model.variant = candidate;
            known = true;
        }
    }
    if (!known) {
        throw std::invalid_argument("dormant_library モデルの variant が不明");
    }
    model.config.dimension = kShogiFeatureCount;
    model.config.replay_capacity_per_generation = count(field("replay_capacity"));
    model.config.replay_batch_size = count(field("replay_batch"));
    model.config.learning_rate = number(field("learning_rate"));
    model.config.distill_weight = number(field("distill_weight"));
    model.config.epochs = count(field("epochs"));
    model.config.seed = count(field("seed"));
    model.generations = static_cast<std::uint32_t>(count(field("generations")));
    model.recipe_hash = field("recipe_hash");
    std::istringstream weights(field("weights"));
    for (std::string item; weights >> item;) {
        model.weights.push_back(number(item));
    }
    std::istringstream owners(field("owner"));
    for (std::string item; owners >> item;) {
        model.owner.push_back(static_cast<std::uint32_t>(count(item)));
    }
    if (model.weights.size() != kShogiFeatureCount + 1 || model.owner.size() != model.weights.size()) {
        throw std::invalid_argument("dormant_library モデルの重みの個数が違う");
    }
    return model;
}

TrainingReport train_generations(DormantConfig config, const std::vector<GenerationRecipe>& recipes, Variant variant) {
    if (recipes.empty()) {
        throw std::invalid_argument("dormant_library の recipe が空");
    }
    config.dimension = kShogiFeatureCount;
    const std::size_t budget_batch = config.replay_batch_size;
    if (variant == Variant::no_distill || variant == Variant::pure) {
        config.distill_weight = 0.0;
    }
    const bool replays = variant != Variant::no_replay && variant != Variant::pure && budget_batch > 0;
    if (!replays) {
        config.replay_batch_size = 0;
    }
    const bool isolates = variant != Variant::no_isolation && variant != Variant::pure;

    DormantLibrary library(config);
    TrainingReport report;
    std::vector<std::vector<Sample>> holdouts;
    for (std::size_t i = 0; i < recipes.size(); ++i) {
        GenerationData data = make_generation_data(recipes[i]);
        std::size_t free_weights = 0;
        for (std::size_t k = 0; k < kShogiFeatureCount; ++k) {
            free_weights += library.owner(k) == 0U ? 1U : 0U;
        }
        /* 運用候補の次元の 1/4（#557）。未所有が足りなければ残り全部。 */
        const std::size_t claim = isolates ? std::min(free_weights, kShogiFeatureCount / 4) : 0U;
        library.begin_generation(recipes[i].generation, claim);
        const std::size_t updates_per_example = i == 0 ? 1U : 1U + budget_batch;
        std::vector<Sample> train = data.train;
        if (!replays) {
            for (std::size_t r = 1; r < updates_per_example; ++r) {
                train.insert(train.end(), data.train.begin(), data.train.end());
            }
        }
        library.train_generation(train);
        library.end_generation();
        report.update_steps += config.epochs * data.train.size() * updates_per_example;
        holdouts.push_back(std::move(data.holdout));
        std::vector<double> errors;
        for (const std::vector<Sample>& holdout : holdouts) {
            errors.push_back(library.mse(holdout));
            if (!std::isfinite(errors.back())) {
                throw std::invalid_argument("dormant_library の学習が発散した。学習率を下げること");
            }
        }
        report.holdout_mse.push_back(std::move(errors));
    }
    for (std::size_t j = 0; j < recipes.size(); ++j) {
        report.forgetting.push_back(forgetting_amount(report.holdout_mse[j][j], report.holdout_mse.back()[j]));
    }
    report.replay_bytes = replays ? library.replay_size() * (sizeof(Sample) + kShogiFeatureCount * sizeof(double)) : 0U;
    report.model.variant = variant;
    report.model.config = config;
    report.model.generations = static_cast<std::uint32_t>(recipes.size());
    report.model.recipe_hash = best::compute_config_hash({{"recipe", serialize_recipes(recipes)}});
    report.model.weights = library.weights();
    for (std::size_t k = 0; k < report.model.weights.size(); ++k) {
        report.model.owner.push_back(library.owner(k));
    }
    return report;
}

DormantEngine::DormantEngine(DormantModel model) : model_(std::move(model)) {
    if (model_.weights.size() != kShogiFeatureCount + 1 ||
        !std::all_of(model_.weights.begin(), model_.weights.end(), [](double w) { return std::isfinite(w); })) {
        throw std::invalid_argument("dormant_library モデルの重みが不正");
    }
}

std::string DormantEngine::name() const {
    return std::string(kDormantRegistryId);
}

shogi::SearchResult DormantEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    if ((limits.depth_limit && *limits.depth_limit == 0) || (limits.node_limit && *limits.node_limit == 0) ||
        (limits.time_limit && limits.time_limit->count() <= 0)) {
        throw std::invalid_argument("dormant_library の上限は 1 以上であること");
    }
    const auto started = std::chrono::steady_clock::now();
    const int max_depth = static_cast<int>(std::min(limits.depth_limit.value_or(2U), 1000U)); // 既定値（#557）
    std::uint64_t remaining = limits.node_limit.value_or(100000U);                            // 既定値（#557）
    const std::vector<shogi::Move> legal = shogi::generate_legal_moves(position);
    shogi::SearchResult result;
    if (!legal.empty()) {
        result.best_move = legal.front();
    }
    const ModelEvaluator evaluator(model_.weights, cancel_);
    const alpha_beta::AlphaBetaSearch searcher(evaluator);
    std::string stop = legal.empty() ? "no_legal_moves" : "depth";
    for (int depth = 1; !legal.empty() && depth <= max_depth; ++depth) {
        alpha_beta::SearchOptions options;
        options.max_depth = depth;
        options.node_limit = static_cast<std::int64_t>(std::min<std::uint64_t>(remaining, 1ULL << 62));
        if (limits.time_limit) {
            const auto left = *limits.time_limit - std::chrono::duration_cast<std::chrono::milliseconds>(
                                                       std::chrono::steady_clock::now() - started);
            if (left.count() <= 0) {
                stop = "time";
                break;
            }
            options.time_limit_ms = left.count();
        }
        if (cancel_.load(std::memory_order_relaxed)) {
            stop = "cancel";
            break;
        }
        alpha_beta::SearchResult found;
        try {
            found = searcher.search(position, options);
        } catch (const SearchCancelled&) {
            stop = "cancel";
            break;
        }
        result.nodes += found.nodes;
        if (found.depth_reached < depth || !found.best_move) {
            stop = "limit";
            break;
        }
        result.best_move = *found.best_move;
        result.score_cp = found.score;
        result.depth = static_cast<unsigned>(depth);
        if (found.nodes >= remaining) {
            stop = depth < max_depth ? "nodes" : "depth";
            break;
        }
        remaining -= found.nodes;
    }
    result.info = std::string(kDormantRegistryId) + " stop=" + stop;
    return result;
}

void DormantEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

void DormantEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

best::Participant make_dormant_participant(const DormantModel& model, const pure_cma_es::MatchBudget& budget) {
    const std::string text = serialize_model(model);
    const std::string time = budget.time_limit_ms ? std::to_string(*budget.time_limit_ms) : "none";
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = std::string(kDormantRegistryId);
    participant.layer = best::LayerType::full;
    participant.model_id = std::string(kDormantRegistryId) + "." + std::string(variant_name(model.variant));
    /* "sha256:" の7文字を除いた先頭16桁をモデル版にする。 */
    participant.model_version = "m1-" + best::compute_config_hash({{"model", text}}).substr(7, 16);
    participant.search_config_hash = best::compute_config_hash(
        {{"model", text}, {"depth", std::to_string(budget.depth)}, {"node_limit", std::to_string(budget.node_limit)}});
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "headless_match"}});
    participant.time_control_config_hash =
        best::compute_config_hash({{"time_limit_ms", time}, {"max_plies", std::to_string(budget.max_plies)}});
    participant.id = best::participant_id(participant);
    return participant;
}

Measurement measure_against(shogi::Engine& subject, shogi::Engine& opponent, const MeasureConfig& config) {
    TimedEngine timed(subject);
    Measurement measurement;
    measurement.stats = pure_cma_es::play_paired_matches(timed, opponent, config.budget, config.seed, config.pairs,
                                                         config.opening_plies);
    measurement.moves = timed.times_ms.size();
    for (const double ms : timed.times_ms) {
        measurement.mean_ms += ms / static_cast<double>(timed.times_ms.size());
    }
    measurement.p95_ms = pure_cma_es::percentile95(timed.times_ms);
    measurement.nodes = timed.nodes;
    return measurement;
}

std::vector<GenerationRecipe> default_recipes() {
    std::vector<GenerationRecipe> recipes(3);
    for (std::size_t i = 0; i < recipes.size(); ++i) {
        recipes[i].generation = static_cast<std::uint32_t>(i + 1);
        recipes[i].seed = 557U + i; // 既定値（#557）
    }
    recipes[1].teacher = TeacherKind::king_safety;
    /* 角を持ち合った戦型の局面。 */
    recipes[2].start_sfen = "lnsgkgsnl/1r7/ppppppppp/9/9/9/PPPPPPPPP/7R1/LNSGKGSNL b Bb 1";
    return recipes;
}

} // namespace kadoka::dormant
