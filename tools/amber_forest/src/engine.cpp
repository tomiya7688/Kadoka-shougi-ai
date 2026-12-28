#include "kadoka/amber_forest/engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numeric>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::amber_forest {
namespace {

constexpr const char* kBundleHeader = "amber_forest_bundle v1";
constexpr double kScoreScale = 1000.0;

// {"責務": {"Stopped": "探索の途中で時間切れか取消になったことを伝える内部の例外"}}
struct Stopped {};

/*
{
  "責務": { "StoppableEvaluator": "葉の評価のたびに打ち切りを確かめる αβ 用の評価関数" },
  "フィールド": { "engine": "評価を持つ Engine", "stop": "打ち切りの判定" }
}
*/
class StoppableEvaluator final : public alpha_beta::Evaluator {
  public:
    // {"責務": {"StoppableEvaluator": "参照を保持する"}, "引数": {"engine": "Engine", "stop": "判定"}}
    StoppableEvaluator(const AmberForestEngine& engine, const std::function<bool()>& stop)
        : engine_(engine), stop_(stop) {}

    // {"責務": {"evaluate": "打ち切りなら Stopped を投げ、そうでなければ評価する"}, "引数": {"position": "局面"}, "戻り値": {"score": "評価値"}}
    [[nodiscard]] int evaluate(const shogi::Position& position) const override {
        if (stop_()) {
            throw Stopped{};
        }
        return engine_.evaluate(position);
    }

  private:
    const AmberForestEngine& engine_;
    const std::function<bool()>& stop_;
};

/*
{
  "責務": { "require_token": "識別子が非空で空白を含まないことを確かめる" },
  "引数": { "value": "識別子" },
  "エラー": { "std::invalid_argument": "条件に反する" }
}
*/
void require_token(const std::string& value) {
    if (value.empty() || value.find_first_of(" \t\r\n") != std::string::npos) {
        throw std::invalid_argument("識別子は空白を含まない非空の文字列である必要があります");
    }
}

/*
{
  "責務": { "read_field": "「キー 値」の 1 行を読んで値を返す" },
  "引数": { "in": "入力", "key": "期待するキー" },
  "戻り値": { "value": "値" },
  "エラー": { "std::invalid_argument": "行が無い、キー違い、語数が違う" }
}
*/
std::string read_field(std::istream& in, const std::string& key) {
    std::string line;
    std::string name;
    std::string value;
    std::string extra;
    if (std::getline(in, line)) {
        std::istringstream words(line);
        if (words >> name >> value && name == key && !(words >> extra)) {
            return value;
        }
    }
    throw std::invalid_argument("bundle の項目が不正です: " + key);
}

/*
{
  "責務": { "parse_number": "文字列全体を数値として読む" },
  "引数": { "text": "数値の文字列" },
  "戻り値": { "value": "有限の実数" },
  "エラー": { "std::invalid_argument": "数値でない、または非有限" }
}
*/
double parse_number(const std::string& text) {
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    if (text.empty() || end != text.c_str() + text.size() || !std::isfinite(value)) {
        throw std::invalid_argument("bundle の数値が不正です");
    }
    return value;
}

} // namespace

std::string serialize_bundle(const AmberForestConfig& config, const AmberForestModel& model) {
    require_token(config.model_version);
    require_token(config.data_recipe);
    const std::string body = model.serialize();
    std::ostringstream out;
    out << kBundleHeader << '\n'
        << "features " << kFeatureSchema << '\n'
        << "model_version " << config.model_version << '\n'
        << "data_recipe " << config.data_recipe << '\n'
        << "temperature " << std::hexfloat << config.temperature << std::defaultfloat << '\n'
        << "quantized " << config.quantized << '\n'
        << "use_rank " << config.use_rank << '\n'
        << "use_wdl " << config.use_wdl << '\n'
        << "depth " << config.depth << '\n'
        << "node_limit " << config.node_limit << '\n'
        << "model " << body.size() << '\n'
        << body;
    return out.str();
}

AmberForestBundle deserialize_bundle(const std::string& text) {
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line != kBundleHeader || read_field(in, "features") != kFeatureSchema) {
        throw std::invalid_argument("bundle の形式または特徴の版が不正です");
    }
    // {"責務": {"integer": "0 以上 limit 以下の整数の項目を読む"}, "引数": {"key": "キー", "limit": "上限"}, "戻り値": {"value": "整数"}}
    const auto integer = [&in](const char* key, double limit) {
        const double value = parse_number(read_field(in, key));
        if (value < 0.0 || value > limit || value != std::floor(value)) {
            throw std::invalid_argument(std::string("bundle の整数が不正です: ") + key);
        }
        return static_cast<std::uint64_t>(value);
    };
    AmberForestConfig config;
    config.model_version = read_field(in, "model_version");
    config.data_recipe = read_field(in, "data_recipe");
    config.temperature = parse_number(read_field(in, "temperature"));
    config.quantized = integer("quantized", 1) != 0;
    config.use_rank = integer("use_rank", 1) != 0;
    config.use_wdl = integer("use_wdl", 1) != 0;
    config.depth = static_cast<unsigned>(integer("depth", 64));
    config.node_limit = integer("node_limit", 1e12);
    const std::uint64_t bytes = integer("model", static_cast<double>(text.size()));
    const auto begin = static_cast<std::size_t>(in.tellg());
    if (!in || text.size() - begin != bytes) {
        throw std::invalid_argument("bundle のモデルの長さが不正です");
    }
    return AmberForestBundle{config, AmberForestModel::deserialize(text.substr(begin))};
}

AmberForestEngine::AmberForestEngine(AmberForestModel model, AmberForestConfig config, std::function<bool()> cancelled)
    : config_(std::move(config)), model_(std::move(model)), cancelled_(std::move(cancelled)) {
    if (model_.wdl_win().feature_count() != kPositionFeatureCount ||
        model_.rank().feature_count() != kMoveFeatureCount) {
        throw std::invalid_argument("モデルの特徴の次元が特徴の版と一致しません");
    }
    if (config_.depth == 0 || config_.node_limit == 0) {
        throw std::invalid_argument("depth と node_limit は 1 以上である必要があります");
    }
    static_cast<void>(apply_temperature(WdlOutput{}, config_.temperature));
    if (config_.quantized) {
        quantized_.reserve(4);
        for (const auto* part : {&model_.wdl_win(), &model_.wdl_draw(), &model_.wdl_loss(), &model_.rank()}) {
            quantized_.emplace_back(*part);
        }
    }
}

std::string AmberForestEngine::name() const {
    return "amber_forest:" + config_.model_version;
}

WdlOutput AmberForestEngine::wdl(const shogi::Position& position) const {
    const FeatureVector x = position_features(position, position.side_to_move());
    WdlOutput raw;
    if (config_.quantized) {
        const double win = std::max(0.0, quantized_[0].predict(x));
        const double draw = std::max(0.0, quantized_[1].predict(x));
        const double loss = std::max(0.0, quantized_[2].predict(x));
        const double sum = win + draw + loss;
        if (sum > 0.0) {
            raw = WdlOutput{win / sum, draw / sum, loss / sum};
        }
    } else {
        raw = model_.predict_wdl(to_real(x));
    }
    return apply_temperature(raw, config_.temperature);
}

int AmberForestEngine::evaluate(const shogi::Position& position) const {
    if (!config_.use_wdl) {
        return alpha_beta::MaterialEvaluator{}.evaluate(position);
    }
    const WdlOutput output = wdl(position);
    return static_cast<int>(std::lround((output.win - output.loss) * kScoreScale));
}

double AmberForestEngine::rank_score(const shogi::Position& position, const shogi::Move& move) const {
    const FeatureVector x = move_features(position, move);
    return config_.quantized ? quantized_[3].predict(x) : model_.predict_rank(to_real(x));
}

shogi::SearchResult AmberForestEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    using Clock = std::chrono::steady_clock;
    shogi::SearchResult result;
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        result.action = shogi::EngineAction::Resign;
        result.score_cp = -alpha_beta::kMateScore;
        return result;
    }
    result.best_move = moves.front();

    const std::uint64_t node_limit = limits.node_limit.value_or(config_.node_limit);
    const unsigned max_depth = limits.depth_limit.value_or(config_.depth);
    std::optional<Clock::time_point> deadline;
    if (limits.time_limit) {
        deadline = Clock::now() + *limits.time_limit;
    }
    const std::function<bool()> stop = [this, &deadline] {
        return (cancelled_ && cancelled_()) || (deadline && Clock::now() >= *deadline);
    };

    std::vector<std::size_t> order(moves.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    if (config_.use_rank) {
        std::vector<double> scores;
        for (const auto& move : moves) {
            if (stop()) {
                break;
            }
            scores.push_back(rank_score(position, move));
        }
        // 途中で打ち切った場合は、採点できた範囲の最良手を返せるようにする。
        order.resize(scores.size());
        std::stable_sort(order.begin(), order.end(),
                         [&scores](std::size_t a, std::size_t b) { return scores[a] > scores[b]; });
        if (!order.empty()) {
            result.best_move = moves[order.front()];
        }
        if (order.size() < moves.size()) {
            return result;
        }
    }

    const StoppableEvaluator evaluator(*this, stop);
    const alpha_beta::AlphaBetaSearch search(evaluator);
    try {
        for (unsigned depth = 1; depth <= max_depth; ++depth) {
            int best_score = 0;
            std::optional<std::size_t> best;
            for (const std::size_t index : order) {
                if (stop() || result.nodes >= node_limit) {
                    throw Stopped{};
                }
                const shogi::Position child = position.after_move(moves[index]);
                int score = 0;
                if (depth == 1) {
                    ++result.nodes;
                    score = shogi::generate_legal_moves(child).empty() ? alpha_beta::kMateScore
                                                                       : -evaluator.evaluate(child);
                } else {
                    alpha_beta::SearchOptions options;
                    options.max_depth = static_cast<int>(depth - 1);
                    options.node_limit = static_cast<std::int64_t>(node_limit - result.nodes);
                    const auto reply = search.search(child, options);
                    result.nodes += reply.nodes;
                    // 応手があるのに深さが足りなければ、ノード上限で打ち切られている。
                    if (reply.best_move && reply.depth_reached != options.max_depth) {
                        throw Stopped{};
                    }
                    score = -reply.score;
                }
                if (!best || score > best_score) {
                    best = index;
                    best_score = score;
                }
            }
            result.best_move = moves[*best];
            result.score_cp = best_score;
            result.depth = depth;
        }
    } catch (const Stopped&) {
        // 完了した深さの結果（無ければ順位の最良手）を返す。
    }
    return result;
}

} // namespace kadoka::amber_forest
