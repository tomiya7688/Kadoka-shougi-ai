#include "kadoka/m2cts/m2cts.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::m2cts {

namespace {

// 同一局面が 4 回出現するには少なくとも 13 局面の履歴が要る（Core の千日手判定の前提）
constexpr std::size_t kRepetitionMinHistory = 13;

// 出力の合計が 1 から外れてよい許容差
constexpr double kPolicySumTolerance = 1e-6;

/*
{
  "責務": { "clamp_unit": "値を [-1,1] へ丸める" },
  "引数": { "value": "丸める値" },
  "戻り値": { "clamped": "丸めた値" }
}
*/
double clamp_unit(double value) {
    return std::clamp(value, -1.0, 1.0);
}

/*
{
  "責務": { "SearchRng": "seed から決まる乱数列で一様な添字を返す。同点の選択に使う" },
  "処理": ["std::mt19937_64 の値を使い、剰余の偏りを避けるため端の値を棄却する"],
  "フィールド": { "engine_": "乱数の状態" },
  "補足": ["std::uniform_int_distribution は処理系依存のため使わず、決定性を保つ（#435）"]
}
*/
class SearchRng {
  public:
    /*
    {
      "責務": { "SearchRng": "seed で初期化する" },
      "引数": { "seed": "乱数の種" }
    }
    */
    explicit SearchRng(std::uint64_t seed) : engine_(seed) {}

    /*
    {
      "責務": { "next_index": "[0,count) の一様な添字を返す" },
      "引数": { "count": "1 以上の個数" },
      "戻り値": { "index": "添字" },
      "副作用": { "engine_": "乱数列を進める" }
    }
    */
    [[nodiscard]] std::size_t next_index(std::size_t count) {
        const std::uint64_t range = static_cast<std::uint64_t>(count);
        const std::uint64_t threshold = (0ULL - range) % range;
        while (true) {
            const std::uint64_t value = engine_();
            if (value >= threshold) {
                return static_cast<std::size_t>(value % range);
            }
        }
    }

  private:
    std::mt19937_64 engine_;
};

/*
{
  "責務": { "material_cp": "固定の駒価値評価を手番側視点のcpで返す" },
  "引数": { "position": "局面" },
  "戻り値": { "cp": "手番側視点の評価値" }
}
*/
std::int32_t material_cp(const Position& position) {
    const kadoka::alpha_beta::MaterialEvaluator evaluator;
    return evaluator.evaluate(position);
}

/*
{
  "責務": { "king_safety_cp": "玉安全を含む評価を手番側視点のcpで返す" },
  "引数": { "position": "局面" },
  "戻り値": { "cp": "手番側視点の評価値" }
}
*/
std::int32_t king_safety_cp(const Position& position) {
    const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
    return evaluator.evaluate(position);
}

/*
{
  "責務": { "terminal_value_root": "Core の終端判定を根視点の値 [-1,1] へ変換する" },
  "引数": { "terminal": "終端判定", "root": "根の手番" },
  "戻り値": { "value": "勝ちは +1、負けは -1、勝敗なしは 0" }
}
*/
double terminal_value_root(const TerminalPositionResult& terminal, Color root) {
    if (terminal.winner) {
        return *terminal.winner == root ? 1.0 : -1.0;
    }
    if (terminal.loser) {
        return *terminal.loser == root ? -1.0 : 1.0;
    }
    return 0.0;
}

/*
{
  "責務": { "repetition_value_root": "Core の千日手判定を根視点の値 [-1,1] へ変換する" },
  "引数": { "status": "千日手判定", "root": "根の手番" },
  "戻り値": { "value": "連続王手の反則側が負け。通常の千日手は 0" }
}
*/
double repetition_value_root(RepetitionStatus status, Color root) {
    switch (status) {
    case RepetitionStatus::None:
    case RepetitionStatus::Draw:
        return 0.0;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return root == Color::Black ? -1.0 : 1.0;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return root == Color::White ? -1.0 : 1.0;
    }
    return 0.0;
}

} // namespace

/*
{
  "責務": { "expert_name": "専門家IDを固定名へ変換する" },
  "引数": { "id": "専門家ID" },
  "戻り値": { "name": "eldest・second・third" }
}
*/
const char* expert_name(ExpertId id) noexcept {
    switch (id) {
    case ExpertId::Eldest:
        return "eldest";
    case ExpertId::Second:
        return "second";
    case ExpertId::Third:
        return "third";
    }
    return "unknown";
}

/*
{
  "責務": { "calibrate_value": "手番側視点のcpを共通の勝敗尺度 [-1,1] へ校正する" },
  "引数": { "cp_mover_view": "手番側視点の評価値", "calibration": "校正設定" },
  "戻り値": { "value": "校正済みの値" },
  "エラー": { "std::invalid_argument": "scale_cp が 1 未満、または bias が有限でない" }
}
*/
double calibrate_value(std::int32_t cp_mover_view, const ValueCalibration& calibration) {
    if (calibration.scale_cp < 1 || !std::isfinite(calibration.bias)) {
        throw std::invalid_argument("m2cts value calibration is invalid");
    }
    return clamp_unit(static_cast<double>(cp_mover_view) / static_cast<double>(calibration.scale_cp) +
                      calibration.bias);
}

/*
{
  "責務": { "HeuristicExpert": "ID・バンドル版・設定から専門家を作る" },
  "引数": { "id": "専門家ID", "bundle_version": "バンドル版", "config": "設定" },
  "エラー": { "std::invalid_argument": "バンドル版が空、温度が1未満、校正が不正、費用が負" }
}
*/
HeuristicExpert::HeuristicExpert(ExpertId id, std::string bundle_version, HeuristicExpertConfig config)
    : id_(id), bundle_version_(std::move(bundle_version)), config_(config) {
    if (bundle_version_.empty() || config_.policy_temperature_cp < 1 || !(config_.cost_per_evaluation >= 0.0) ||
        !std::isfinite(config_.cost_per_evaluation)) {
        throw std::invalid_argument("m2cts heuristic expert config is invalid");
    }
    // 校正設定の妥当性を構築時に確かめる
    (void)calibrate_value(0, config_.calibration);
}

/*
{
  "責務": { "id": "専門家IDを返す" },
  "戻り値": { "id": "ExpertId" }
}
*/
ExpertId HeuristicExpert::id() const {
    return id_;
}

/*
{
  "責務": { "bundle_version": "バンドル版を返す" },
  "戻り値": { "version": "バンドル版" }
}
*/
std::string HeuristicExpert::bundle_version() const {
    return bundle_version_;
}

/*
{
  "責務": { "evaluate": "校正済み value と合法手マスク済み policy を返す" },
  "処理": [
    "現局面の評価を校正し、根視点へ符号を合わせる",
    "各合法手の1手先の評価（手番側視点）を softmax にして正規化する"
  ],
  "引数": { "query": "局面・根手番・合法手" },
  "戻り値": { "output": "出力。局面が無い、または合法手が空なら空" }
}
*/
std::optional<ExpertOutput> HeuristicExpert::evaluate(const ExpertQuery& query) const {
    if (query.position == nullptr || query.legal_moves.empty()) {
        return std::nullopt;
    }
    const auto eval = [this](const Position& position) {
        return config_.kind == HeuristicExpertKind::Material ? material_cp(position) : king_safety_cp(position);
    };
    ExpertOutput output;
    output.id = id_;
    output.bundle_version = bundle_version_;
    const double mover_value = calibrate_value(eval(*query.position), config_.calibration);
    output.value_root = query.position->side_to_move() == query.root ? mover_value : -mover_value;

    // 1手先の評価（手番側視点は符号を反転した値）を温度つき softmax にする
    std::vector<double> scores;
    scores.reserve(query.legal_moves.size());
    for (const Move& move : query.legal_moves) {
        const double score = -static_cast<double>(eval(query.position->after_move(move)));
        scores.push_back(score / static_cast<double>(config_.policy_temperature_cp));
    }
    const double top = *std::max_element(scores.begin(), scores.end());
    double total = 0.0;
    for (double& score : scores) {
        score = std::exp(score - top);
        total += score;
    }
    for (double& score : scores) {
        score /= total;
    }
    output.policy = std::move(scores);
    output.cost = config_.cost_per_evaluation * static_cast<double>(1 + query.legal_moves.size());
    return output;
}

/*
{
  "責務": { "make_default_bundle": "固定評価器ベースの専門家3体を持つ既定の bundle を作る" },
  "引数": { "version": "bundle の版" },
  "戻り値": { "bundle": "3体が揃った bundle" },
  "補足": ["校正尺度・温度は暫定の初期設定で、学習済みモデルへの置換は #435 の後続"]
}
*/
ExpertBundle make_default_bundle(const std::string& version) {
    ExpertBundle bundle;
    bundle.version = version;
    HeuristicExpertConfig eldest;
    eldest.kind = HeuristicExpertKind::Material;
    eldest.calibration = {1000, 0.0};
    eldest.policy_temperature_cp = 300;
    HeuristicExpertConfig second;
    second.kind = HeuristicExpertKind::KingSafety;
    second.calibration = {1200, 0.0};
    second.policy_temperature_cp = 200;
    HeuristicExpertConfig third;
    third.kind = HeuristicExpertKind::KingSafety;
    third.calibration = {800, 0.0};
    third.policy_temperature_cp = 100;
    bundle.experts[expert_index(ExpertId::Eldest)] =
        std::make_shared<const HeuristicExpert>(ExpertId::Eldest, version, eldest);
    bundle.experts[expert_index(ExpertId::Second)] =
        std::make_shared<const HeuristicExpert>(ExpertId::Second, version, second);
    bundle.experts[expert_index(ExpertId::Third)] =
        std::make_shared<const HeuristicExpert>(ExpertId::Third, version, third);
    return bundle;
}

/*
{
  "責務": { "extract_router_features": "局面と探索状態から Router の入力特徴を作る" },
  "引数": { "position": "局面", "depth": "根からの深度", "budget_fraction": "使った予算の割合", "progress_plies": "進行度が 1 になる手数" },
  "戻り値": { "features": "特徴" },
  "エラー": { "std::invalid_argument": "progress_plies が 0" }
}
*/
RouterFeatures extract_router_features(const Position& position, std::uint32_t depth, double budget_fraction,
                                       std::uint32_t progress_plies) {
    if (progress_plies == 0) {
        throw std::invalid_argument("m2cts progress_plies must be positive");
    }
    RouterFeatures features;
    features.progress = std::min(1.0, static_cast<double>(position.ply()) / static_cast<double>(progress_plies));
    unsigned hand_total = 0;
    for (std::uint8_t count : position.hands().black) {
        hand_total += count;
    }
    for (std::uint8_t count : position.hands().white) {
        hand_total += count;
    }
    features.exchange_tension = std::min(1.0, static_cast<double>(hand_total) / 10.0);
    const std::int32_t material = material_cp(position);
    features.material_gap = std::min(1.0, std::abs(static_cast<double>(material)) / 1000.0);
    const std::int32_t safety = king_safety_cp(position) - material;
    features.king_safety_gap = std::min(1.0, std::abs(static_cast<double>(safety)) / 240.0);
    features.depth = depth;
    features.budget_fraction = std::clamp(budget_fraction, 0.0, 1.0);
    return features;
}

/*
{
  "責務": { "SingleExpertRouter": "専門家と bundle 版から Router を作る" },
  "引数": { "expert": "常に選ぶ専門家", "bundle_version": "対応 bundle 版" }
}
*/
SingleExpertRouter::SingleExpertRouter(ExpertId expert, std::string bundle_version)
    : expert_(expert), bundle_version_(std::move(bundle_version)) {}

/*
{
  "責務": { "version": "Router 版を返す" },
  "戻り値": { "version": "single-<専門家名>" }
}
*/
std::string SingleExpertRouter::version() const {
    return std::string("single-") + expert_name(expert_);
}

/*
{
  "責務": { "bundle_version": "対応 bundle 版を返す" },
  "戻り値": { "version": "bundle 版" }
}
*/
std::string SingleExpertRouter::bundle_version() const {
    return bundle_version_;
}

/*
{
  "責務": { "route": "選んだ専門家だけに重み 1 を返す" },
  "引数": { "features": "使わない" },
  "戻り値": { "decision": "one-hot の重み" }
}
*/
RouterDecision SingleExpertRouter::route(const RouterFeatures&) const {
    RouterDecision decision;
    decision.weights[expert_index(expert_)] = 1.0;
    return decision;
}

/*
{
  "責務": { "FixedPhaseRouter": "境界と bundle 版から Router を作る" },
  "引数": { "bundle_version": "対応 bundle 版", "first_boundary": "長女→次女の進行度", "second_boundary": "次女→三女の進行度" },
  "エラー": { "std::invalid_argument": "境界が 0<first<second<=1 を満たさない" }
}
*/
FixedPhaseRouter::FixedPhaseRouter(std::string bundle_version, double first_boundary, double second_boundary)
    : bundle_version_(std::move(bundle_version)), first_boundary_(first_boundary), second_boundary_(second_boundary) {
    if (!(first_boundary_ > 0.0) || !(first_boundary_ < second_boundary_) || !(second_boundary_ <= 1.0)) {
        throw std::invalid_argument("m2cts fixed phase boundaries must satisfy 0 < first < second <= 1");
    }
}

/*
{
  "責務": { "version": "Router 版を返す" },
  "戻り値": { "version": "fixed-phase-v1" }
}
*/
std::string FixedPhaseRouter::version() const {
    return "fixed-phase-v1";
}

/*
{
  "責務": { "bundle_version": "対応 bundle 版を返す" },
  "戻り値": { "version": "bundle 版" }
}
*/
std::string FixedPhaseRouter::bundle_version() const {
    return bundle_version_;
}

/*
{
  "責務": { "route": "進行度に応じた専門家へ重み 1 を返す" },
  "引数": { "features": "progress を使う" },
  "戻り値": { "decision": "one-hot の重み" }
}
*/
RouterDecision FixedPhaseRouter::route(const RouterFeatures& features) const {
    RouterDecision decision;
    if (features.progress < first_boundary_) {
        decision.weights[expert_index(ExpertId::Eldest)] = 1.0;
    } else if (features.progress < second_boundary_) {
        decision.weights[expert_index(ExpertId::Second)] = 1.0;
    } else {
        decision.weights[expert_index(ExpertId::Third)] = 1.0;
    }
    return decision;
}

/*
{
  "責務": { "UniformRouter": "bundle 版から Router を作る" },
  "引数": { "bundle_version": "対応 bundle 版" }
}
*/
UniformRouter::UniformRouter(std::string bundle_version) : bundle_version_(std::move(bundle_version)) {}

/*
{
  "責務": { "version": "Router 版を返す" },
  "戻り値": { "version": "uniform-v1" }
}
*/
std::string UniformRouter::version() const {
    return "uniform-v1";
}

/*
{
  "責務": { "bundle_version": "対応 bundle 版を返す" },
  "戻り値": { "version": "bundle 版" }
}
*/
std::string UniformRouter::bundle_version() const {
    return bundle_version_;
}

/*
{
  "責務": { "route": "3体へ等しい重みを返す" },
  "引数": { "features": "使わない" },
  "戻り値": { "decision": "各 1/3 の重み" }
}
*/
RouterDecision UniformRouter::route(const RouterFeatures&) const {
    RouterDecision decision;
    decision.weights.fill(1.0 / static_cast<double>(kExpertCount));
    return decision;
}

/*
{
  "責務": { "bucket_index": "特徴を局面バケットへ写す" },
  "引数": { "features": "局面特徴" },
  "戻り値": { "index": "バケット番号" }
}
*/
std::size_t bucket_index(const RouterFeatures& features) noexcept {
    const std::size_t progress_bin = features.progress < 0.25   ? 0
                                     : features.progress < 0.5  ? 1
                                     : features.progress < 0.75 ? 2
                                                                : 3;
    const double tension = std::max(features.exchange_tension, features.material_gap);
    const std::size_t tension_bin = tension < 0.2 ? 0 : tension < 0.6 ? 1 : 2;
    const std::size_t depth_bin = features.depth < 4 ? 0 : 1;
    return (progress_bin * 3 + tension_bin) * 2 + depth_bin;
}

/*
{
  "責務": { "BucketRouter": "表と bundle 版から Router を作る" },
  "引数": { "bundle_version": "対応 bundle 版", "table": "バケット表" },
  "エラー": { "std::invalid_argument": "学習済みバケットの重みが非負でない、または合計が 1 でない" }
}
*/
BucketRouter::BucketRouter(std::string bundle_version, BucketRouterTable table)
    : table_(std::move(table)), fallback_(bundle_version), bundle_version_(std::move(bundle_version)) {
    for (std::size_t bucket = 0; bucket < kBucketCount; ++bucket) {
        if (!table_.trained[bucket]) {
            continue;
        }
        double sum = 0.0;
        for (double weight : table_.weights[bucket]) {
            if (!std::isfinite(weight) || weight < 0.0) {
                throw std::invalid_argument("m2cts bucket router weights must be finite and non-negative");
            }
            sum += weight;
        }
        if (std::abs(sum - 1.0) > 1e-6) {
            throw std::invalid_argument("m2cts bucket router weights must sum to 1");
        }
    }
}

/*
{
  "責務": { "version": "Router 版を返す" },
  "戻り値": { "version": "表の版" }
}
*/
std::string BucketRouter::version() const {
    return table_.version;
}

/*
{
  "責務": { "bundle_version": "対応 bundle 版を返す" },
  "戻り値": { "version": "bundle 版" }
}
*/
std::string BucketRouter::bundle_version() const {
    return bundle_version_;
}

/*
{
  "責務": { "route": "バケットの重みを返す。教師が無いバケットは固定位相へ戻す" },
  "引数": { "features": "局面特徴" },
  "戻り値": { "decision": "専門家ごとの重み" }
}
*/
RouterDecision BucketRouter::route(const RouterFeatures& features) const {
    const std::size_t bucket = bucket_index(features);
    if (!table_.trained[bucket]) {
        return fallback_.route(features);
    }
    RouterDecision decision;
    decision.weights = table_.weights[bucket];
    return decision;
}

/*
{
  "責務": { "finalize_weights": "重みを欠損でマスクし、合計 1 に正規化する" },
  "引数": { "raw": "Router の重み", "available": "専門家ごとの有効フラグ" },
  "戻り値": { "weights": "合計 1 の重み。全欠損なら空" }
}
*/
std::optional<std::array<double, kExpertCount>> finalize_weights(const std::array<double, kExpertCount>& raw,
                                                                 const std::array<bool, kExpertCount>& available) {
    std::array<double, kExpertCount> weights{};
    double sum = 0.0;
    std::size_t available_count = 0;
    for (std::size_t index = 0; index < kExpertCount; ++index) {
        if (!available[index]) {
            continue;
        }
        ++available_count;
        // 非有限・負の重みは 0 として扱う
        const double weight = std::isfinite(raw[index]) && raw[index] > 0.0 ? raw[index] : 0.0;
        weights[index] = weight;
        sum += weight;
    }
    if (available_count == 0) {
        return std::nullopt;
    }
    for (std::size_t index = 0; index < kExpertCount; ++index) {
        if (!available[index]) {
            continue;
        }
        weights[index] = sum > 0.0 ? weights[index] / sum : 1.0 / static_cast<double>(available_count);
    }
    return weights;
}

/*
{
  "責務": { "select_expert_set": "マスク済みの重みと選択方式から、node で評価する専門家を決める純粋関数（#435）" },
  "処理": [
    "並べ替え: 有効な専門家を先に、そのうち重みの大きい順（同点は添字が小さい方）",
    "有効な専門家が無ければ全て false",
    "Top1 と AllExperts は先頭または有効な全員を返す",
    "AdaptiveTopK は次点以降の有効な専門家を、曖昧さ・最小重み・期待改善と費用の比較で足す"
  ],
  "引数": {
    "weights": "欠損でマスク済みの合計 1 の重み",
    "available": "専門家ごとの有効フラグ",
    "config": "選択方式と閾値・費用の設定"
  },
  "戻り値": { "chosen": "評価する専門家のフラグ" }
}
*/
std::array<bool, kExpertCount> select_expert_set(const std::array<double, kExpertCount>& weights,
                                                 const std::array<bool, kExpertCount>& available,
                                                 const M2ctsConfig& config) {
    std::array<bool, kExpertCount> chosen{};
    std::array<std::size_t, kExpertCount> order{};
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](std::size_t lhs, std::size_t rhs) {
        if (available[lhs] != available[rhs]) {
            return available[lhs];
        }
        return weights[lhs] > weights[rhs];
    });
    // 有効な専門家は先頭に並ぶため、先頭が無効なら有効な専門家は1体も無い
    if (!available[order[0]]) {
        return chosen;
    }
    chosen[order[0]] = true;
    if (config.mode == SelectionMode::Top1) {
        return chosen;
    }
    if (config.mode == SelectionMode::AllExperts) {
        for (std::size_t index = 0; index < kExpertCount; ++index) {
            chosen[index] = available[index];
        }
        return chosen;
    }
    const double top = weights[order[0]];
    for (std::size_t rank = 1; rank < kExpertCount; ++rank) {
        const std::size_t index = order[rank];
        if (!available[index]) {
            continue;
        }
        const bool ambiguous = top > 0.0 && weights[index] >= config.ambiguity_ratio * top;
        const bool heavy = weights[index] >= config.min_extra_weight;
        const bool worth =
            weights[index] * config.extra_gain_scale > config.extra_cost_weight * config.expert_cost_estimate[index];
        if (ambiguous && heavy && worth) {
            chosen[index] = true;
        }
    }
    return chosen;
}

namespace {

// 探索木の node の状態
enum class NodeState : std::uint8_t { Unexpanded, Pending, Expanded, Exact };

/*
{
  "責務": { "Node": "探索木の1 node。評価は一度だけ行い、確定後は上書きしない" },
  "フィールド": {
    "parent": "親の添字（根は -1）",
    "move": "親からこの node への着手",
    "prior": "親の混合 policy が与えた事前確率",
    "visits": "backup 済みの訪問回数",
    "virtual_visits": "バッチ中の選択で予約として足した訪問回数",
    "value_sum": "根視点の value の合計",
    "state": "node の状態",
    "first_child": "最初の子の添字",
    "child_count": "子の数",
    "proven": "勝敗が確定している場合の根視点の値",
    "has_position": "position が計算済みか",
    "depth": "根からの深度",
    "position": "node の局面"
  }
}
*/
struct Node {
    int parent{-1};
    Move move{};
    double prior{0.0};
    std::uint64_t visits{0};
    std::uint32_t virtual_visits{0};
    double value_sum{0.0};
    NodeState state{NodeState::Unexpanded};
    int first_child{-1};
    std::uint32_t child_count{0};
    std::optional<double> proven{};
    bool has_position{false};
    std::uint32_t depth{0};
    Position position{};
};

/*
{
  "責務": { "PendingRequest": "専門家の推論待ちの leaf を保持する" },
  "フィールド": {
    "node": "leaf の添字",
    "moves": "leaf の合法手",
    "chosen": "評価に使う専門家",
    "weights": "選んだ専門家へ渡す重み（欠損でマスク前）",
    "router_weights": "Router 由来の最終重み（利用記録用）",
    "outputs": "専門家ごとの出力。欠損・未選択は空"
  }
}
*/
struct PendingRequest {
    int node{-1};
    std::vector<Move> moves;
    std::array<bool, kExpertCount> chosen{};
    std::array<double, kExpertCount> weights{};
    std::array<std::optional<ExpertOutput>, kExpertCount> outputs{};
};

/*
{
  "責務": { "Searcher": "1回の M2CTS 探索の状態を持ち、選択・バッチ推論・展開・backup を行う" },
  "処理": ["探索の入力と設定は参照で持ち、木・集計・乱数は探索ごとに作り直す"],
  "フィールド": {
    "position_": "根局面", "history_": "対局履歴", "config_": "設定", "bundle_": "固定した bundle", "router_": "固定した Router",
    "cancel_": "中断旗", "started_": "開始時刻", "time_limit_": "時間上限", "budget_": "評価回数の上限", "root_": "根の手番",
    "rng_": "同点の乱数", "arena_": "node の配列", "pending_": "推論待ちの leaf", "usage_": "利用集計", "traces_": "node の記録",
    "done_": "backup が済んだ評価回数", "issued_": "選択した評価回数（推論待ちを含む）"
  }
}
*/
class Searcher {
  public:
    /*
    {
      "責務": { "Searcher": "探索の入力を受けて状態を初期化する" },
      "引数": { "position": "根局面", "history": "履歴", "limits": "上限", "config": "設定", "bundle": "bundle", "router": "Router", "cancel": "中断旗" }
    }
    */
    Searcher(const Position& position, std::span<const Position> history, const SearchLimits& limits,
             const M2ctsConfig& config, const ExpertBundle& bundle, const Router& router,
             const std::atomic<bool>& cancel)
        : position_(position), history_(history), config_(config), bundle_(bundle), router_(router), cancel_(cancel),
          started_(std::chrono::steady_clock::now()), time_limit_(limits.time_limit),
          budget_(limits.node_limit.value_or(config.playouts)), root_(position.side_to_move()), rng_(config.seed) {
        for (std::size_t index = 0; index < kExpertCount; ++index) {
            available_[index] = bundle_.experts[index] != nullptr;
        }
    }

    /*
    {
      "責務": { "run": "探索を実行し、結果と診断記録を返す" },
      "戻り値": { "outcome": "探索結果" }
    }
    */
    M2ctsOutcome run();

  private:
    bool timed_out() const;
    bool stop_requested(std::string& reason) const;
    void ensure_position(int index);
    void add_virtual(const std::vector<int>& path);
    void remove_virtual(const std::vector<int>& path);
    int choose_child(int parent);
    void backup(const std::vector<int>& path, double value);
    void update_proof(int index);
    void record_trace(NodeTrace trace);
    std::optional<double> exact_value(int index);
    std::array<bool, kExpertCount> select_experts(const std::array<double, kExpertCount>& weights) const;
    bool enqueue_leaf(int index, const std::vector<int>& path);
    bool flush();
    void abandon_pending();
    double expand(PendingRequest& request);
    M2ctsOutcome finish(const std::string& stop, const std::vector<Move>& root_moves);

    const Position& position_;
    std::span<const Position> history_;
    const M2ctsConfig& config_;
    const ExpertBundle& bundle_;
    const Router& router_;
    const std::atomic<bool>& cancel_;
    std::chrono::steady_clock::time_point started_;
    std::optional<std::chrono::milliseconds> time_limit_;
    std::uint64_t budget_;
    Color root_;
    SearchRng rng_;
    std::array<bool, kExpertCount> available_{};
    std::vector<Node> arena_;
    std::vector<std::vector<int>> pending_paths_;
    std::vector<PendingRequest> pending_;
    ExpertUsage usage_{};
    std::vector<NodeTrace> traces_;
    std::uint64_t done_{0};
    std::uint64_t issued_{0};
};

/*
{
  "責務": { "Searcher::timed_out": "時間上限を超えたかを返す" },
  "戻り値": { "over": "上限があり経過が上限以上なら true" }
}
*/
bool Searcher::timed_out() const {
    return time_limit_ && std::chrono::steady_clock::now() - started_ >= *time_limit_;
}

/*
{
  "責務": { "Searcher::stop_requested": "中断旗か時間上限で止めるべきかを返す" },
  "引数": { "reason": "止める時の理由を書き込む" },
  "戻り値": { "stop": "止めるべきなら true" }
}
*/
bool Searcher::stop_requested(std::string& reason) const {
    if (cancel_.load(std::memory_order_relaxed)) {
        reason = "cancel";
        return true;
    }
    if (timed_out()) {
        reason = "time_limit";
        return true;
    }
    return false;
}

/*
{
  "責務": { "Searcher::ensure_position": "node の局面が未計算なら親の局面から作る" },
  "引数": { "index": "node の添字" },
  "副作用": { "arena_": "node の position を設定する" }
}
*/
void Searcher::ensure_position(int index) {
    Node& node = arena_[static_cast<std::size_t>(index)];
    if (node.has_position) {
        return;
    }
    const Position next = arena_[static_cast<std::size_t>(node.parent)].position.after_move(node.move);
    Node& target = arena_[static_cast<std::size_t>(index)];
    target.position = next;
    target.has_position = true;
}

/*
{
  "責務": { "Searcher::add_virtual": "選択した経路へ予約訪問を足し、同じバッチ内の重複選択を避ける" },
  "引数": { "path": "根から leaf までの添字" },
  "副作用": { "arena_": "virtual_visits が増える" }
}
*/
void Searcher::add_virtual(const std::vector<int>& path) {
    for (int index : path) {
        arena_[static_cast<std::size_t>(index)].virtual_visits += 1;
    }
}

/*
{
  "責務": { "Searcher::remove_virtual": "経路の予約訪問を取り除く" },
  "引数": { "path": "根から leaf までの添字" },
  "副作用": { "arena_": "virtual_visits が減る" }
}
*/
void Searcher::remove_virtual(const std::vector<int>& path) {
    for (int index : path) {
        Node& node = arena_[static_cast<std::size_t>(index)];
        if (node.virtual_visits > 0) {
            node.virtual_visits -= 1;
        }
    }
}

/*
{
  "責務": { "Searcher::choose_child": "PUCT で親の子を1つ選ぶ。同点は seed の乱数で選ぶ" },
  "処理": [
    "親の手番から見た平均値に、予約訪問を負け扱いで反映する",
    "勝ちが証明された子は +1、負けが証明された子は -1 とする",
    "未訪問の子は親の平均値から fpu_reduction を引いた値とする"
  ],
  "引数": { "parent": "展開済みの親の添字" },
  "戻り値": { "child": "選んだ子の添字" }
}
*/
int Searcher::choose_child(int parent) {
    const Node& node = arena_[static_cast<std::size_t>(parent)];
    const double sign = node.position.side_to_move() == root_ ? 1.0 : -1.0;
    const double parent_q = node.visits > 0 ? sign * node.value_sum / static_cast<double>(node.visits) : 0.0;
    const double parent_n = static_cast<double>(node.visits + node.virtual_visits);
    const double root_n = std::sqrt(std::max(1.0, parent_n));
    double best_score = -std::numeric_limits<double>::infinity();
    std::vector<int> best;
    for (std::uint32_t offset = 0; offset < node.child_count; ++offset) {
        const int child_index = node.first_child + static_cast<int>(offset);
        const Node& child = arena_[static_cast<std::size_t>(child_index)];
        const double n = static_cast<double>(child.visits + child.virtual_visits);
        double q = 0.0;
        if (child.proven) {
            q = sign * *child.proven;
        } else if (n == 0.0) {
            q = parent_q - config_.fpu_reduction;
        } else {
            q = (sign * child.value_sum - static_cast<double>(child.virtual_visits)) / n;
        }
        const double score = q + config_.c_puct * child.prior * root_n / (1.0 + n);
        if (score > best_score) {
            best_score = score;
            best.assign(1, child_index);
        } else if (score == best_score) {
            best.push_back(child_index);
        }
    }
    return best.size() == 1 ? best.front() : best[rng_.next_index(best.size())];
}

/*
{
  "責務": { "Searcher::backup": "根視点の value を経路へ足し、予約訪問を取り除き、確定した勝敗を親へ伝える" },
  "引数": { "path": "根から leaf までの添字", "value": "根視点の value" },
  "副作用": { "arena_": "訪問回数・value_sum・証明が更新される", "done_": "1 増える" }
}
*/
void Searcher::backup(const std::vector<int>& path, double value) {
    for (int index : path) {
        Node& node = arena_[static_cast<std::size_t>(index)];
        node.visits += 1;
        node.value_sum += value;
        if (node.virtual_visits > 0) {
            node.virtual_visits -= 1;
        }
    }
    // 確定した勝敗は leaf の親から根へ伝える
    for (std::size_t offset = path.size(); offset-- > 0;) {
        if (arena_[static_cast<std::size_t>(path[offset])].state == NodeState::Expanded) {
            update_proof(path[offset]);
        }
    }
    done_ += 1;
}

/*
{
  "責務": { "Searcher::update_proof": "子の確定値から node の勝敗を証明する" },
  "処理": [
    "手番側にとって勝ちの子があれば、node はその勝ちで確定",
    "全ての子が確定していれば、手番側にとって最良の値で確定"
  ],
  "引数": { "index": "展開済み node の添字" },
  "副作用": { "arena_": "proven を設定する", "usage_": "証明した node の数を増やす" }
}
*/
void Searcher::update_proof(int index) {
    Node& node = arena_[static_cast<std::size_t>(index)];
    if (node.proven || node.child_count == 0) {
        return;
    }
    const double sign = node.position.side_to_move() == root_ ? 1.0 : -1.0;
    bool all_proven = true;
    double best = -std::numeric_limits<double>::infinity();
    std::optional<double> win;
    for (std::uint32_t offset = 0; offset < node.child_count; ++offset) {
        const Node& child = arena_[static_cast<std::size_t>(node.first_child) + offset];
        if (!child.proven) {
            all_proven = false;
            continue;
        }
        const double mover_view = sign * *child.proven;
        if (mover_view >= 1.0) {
            win = *child.proven;
        }
        best = std::max(best, mover_view);
    }
    if (win) {
        node.proven = win;
    } else if (all_proven) {
        node.proven = sign * best;
    } else {
        return;
    }
    usage_.proven_nodes += 1;
}

/*
{
  "責務": { "Searcher::record_trace": "node の記録を上限まで保存する" },
  "引数": { "trace": "記録" },
  "副作用": { "traces_": "上限未満なら追加する" }
}
*/
void Searcher::record_trace(NodeTrace trace) {
    if (traces_.size() < config_.max_trace_nodes) {
        traces_.push_back(std::move(trace));
    }
}

/*
{
  "責務": { "Searcher::exact_value": "leaf が終局・千日手なら根視点の確定値を返す。専門家の推定より優先する" },
  "処理": ["Core の終端判定、次に履歴つきの千日手判定を使う"],
  "引数": { "index": "局面が計算済みの leaf の添字" },
  "戻り値": { "value": "確定値。確定しなければ空" }
}
*/
std::optional<double> Searcher::exact_value(int index) {
    const Node& leaf = arena_[static_cast<std::size_t>(index)];
    const TerminalPositionResult terminal = adjudicate_terminal_position(leaf.position);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        return terminal_value_root(terminal, root_);
    }
    if (history_.size() + leaf.depth < kRepetitionMinHistory) {
        return std::nullopt;
    }
    // 根までの履歴と、根から leaf までの局面を並べて千日手を判定する
    std::vector<int> chain;
    for (int cursor = index; cursor > 0; cursor = arena_[static_cast<std::size_t>(cursor)].parent) {
        chain.push_back(cursor);
    }
    std::vector<Position> path(history_.begin(), history_.end());
    for (std::size_t offset = chain.size(); offset-- > 0;) {
        path.push_back(arena_[static_cast<std::size_t>(chain[offset])].position);
    }
    const RepetitionResult repetition = adjudicate_repetition(path);
    if (repetition.status != RepetitionStatus::None) {
        return repetition_value_root(repetition.status, root_);
    }
    return std::nullopt;
}

/*
{
  "責務": { "Searcher::select_experts": "Router の重みと選択方式から、node で評価する専門家を決める" },
  "処理": [
    "Top1: 重みが最大の1体（同点は添字が小さい方）",
    "AllExperts: 有効な全員",
    "AdaptiveTopK: 最大の次点以降のうち、重みの比が ambiguity_ratio 以上・最小重み以上で、期待改善（重み×尺度）が追加費用を上回る専門家を足す"
  ],
  "引数": { "weights": "欠損でマスク済みの合計 1 の重み" },
  "戻り値": { "chosen": "評価する専門家のフラグ" }
}
*/
std::array<bool, kExpertCount> Searcher::select_experts(const std::array<double, kExpertCount>& weights) const {
    return select_expert_set(weights, available_, config_);
}

/*
{
  "責務": { "Searcher::enqueue_leaf": "未展開の leaf を処理する。確定なら即 backup、それ以外は専門家を選んで推論待ちに積む" },
  "引数": { "index": "leaf の添字", "path": "根から leaf までの添字（予約訪問は付与済み）" },
  "戻り値": { "queued": "推論待ちに積んだら true。確定して backup した場合は false" },
  "副作用": { "arena_": "leaf の状態が Exact か Pending になる", "pending_": "積む", "usage_": "確定した leaf を数える" }
}
*/
bool Searcher::enqueue_leaf(int index, const std::vector<int>& path) {
    ensure_position(index);
    if (const std::optional<double> value = exact_value(index)) {
        Node& leaf = arena_[static_cast<std::size_t>(index)];
        leaf.state = NodeState::Exact;
        leaf.proven = *value;
        usage_.exact_nodes += 1;
        NodeTrace trace;
        trace.depth = leaf.depth;
        trace.bundle_version = bundle_.version;
        trace.router_version = router_.version();
        trace.mixed_value = *value;
        trace.exact = true;
        record_trace(std::move(trace));
        backup(path, *value);
        return false;
    }
    PendingRequest request;
    request.node = index;
    request.moves = generate_legal_moves(arena_[static_cast<std::size_t>(index)].position);
    if (request.moves.empty()) {
        // 合法手が無い未終端は Core の判定と矛盾するため、安全側の引分として確定する
        Node& leaf = arena_[static_cast<std::size_t>(index)];
        leaf.state = NodeState::Exact;
        leaf.proven = 0.0;
        usage_.exact_nodes += 1;
        backup(path, 0.0);
        return false;
    }
    const double fraction = budget_ > 0 ? static_cast<double>(issued_) / static_cast<double>(budget_) : 1.0;
    const RouterFeatures features =
        extract_router_features(arena_[static_cast<std::size_t>(index)].position,
                                arena_[static_cast<std::size_t>(index)].depth, fraction, config_.progress_plies);
    const RouterDecision decision = router_.route(features);
    // finalize_weights は有効な専門家が1体以上ある前提で呼ぶ（run の開始時に確認済み）
    const std::array<double, kExpertCount> weights = *finalize_weights(decision.weights, available_);
    request.chosen = select_experts(weights);
    std::array<bool, kExpertCount> chosen = request.chosen;
    request.weights = *finalize_weights(weights, chosen);
    arena_[static_cast<std::size_t>(index)].state = NodeState::Pending;
    pending_.push_back(std::move(request));
    pending_paths_.push_back(path);
    return true;
}

/*
{
  "責務": { "Searcher::abandon_pending": "推論待ちの leaf を破棄し、予約訪問と状態を戻す" },
  "副作用": { "arena_": "状態が Unexpanded に戻る", "usage_": "破棄した数を増やす", "pending_": "空になる" }
}
*/
void Searcher::abandon_pending() {
    for (std::size_t offset = 0; offset < pending_.size(); ++offset) {
        arena_[static_cast<std::size_t>(pending_[offset].node)].state = NodeState::Unexpanded;
        remove_virtual(pending_paths_[offset]);
        usage_.abandoned += 1;
    }
    pending_.clear();
    pending_paths_.clear();
}

/*
{
  "責務": { "Searcher::flush": "推論待ちを専門家別にまとめて評価し、node を展開して backup する" },
  "処理": [
    "専門家ごとに、その専門家を使う leaf をまとめて評価する",
    "各評価の前に中断旗と時間上限を確かめ、超過なら全てを破棄する",
    "出力の bundle 版が固定版と違えば拒否する",
    "全専門家の評価が済んでから、leaf を順に展開して backup する"
  ],
  "戻り値": { "completed": "全て処理できたら true。期限超過・中断で破棄したら false" },
  "エラー": { "std::invalid_argument": "専門家の出力の bundle 版・ID が固定版と一致しない" }
}
*/
bool Searcher::flush() {
    if (pending_.empty()) {
        return true;
    }
    usage_.batches += 1;
    usage_.max_batch = std::max<std::uint64_t>(usage_.max_batch, pending_.size());
    for (std::size_t expert = 0; expert < kExpertCount; ++expert) {
        for (PendingRequest& request : pending_) {
            if (!request.chosen[expert]) {
                continue;
            }
            std::string reason;
            if (stop_requested(reason)) {
                abandon_pending();
                return false;
            }
            const Node& leaf = arena_[static_cast<std::size_t>(request.node)];
            const ExpertQuery query{&leaf.position, root_, std::span<const Move>(request.moves)};
            std::optional<ExpertOutput> output = bundle_.experts[expert]->evaluate(query);
            if (!output) {
                continue;
            }
            // 版の混在と取り違えは拒否する
            if (output->bundle_version != bundle_.version || output->id != static_cast<ExpertId>(expert)) {
                throw std::invalid_argument(
                    "m2cts expert output bundle version or id does not match the pinned bundle");
            }
            // 形式が不正な出力は欠損として扱い、探索の値に混ぜない
            double policy_sum = 0.0;
            bool valid = output->policy.size() == request.moves.size() && std::isfinite(output->value_root) &&
                         std::isfinite(output->cost) && output->cost >= 0.0;
            for (double probability : output->policy) {
                valid = valid && std::isfinite(probability) && probability >= 0.0;
                policy_sum += probability;
            }
            valid = valid && std::abs(policy_sum - 1.0) <= kPolicySumTolerance;
            if (valid) {
                output->value_root = clamp_unit(output->value_root);
                request.outputs[expert] = std::move(output);
            }
        }
    }
    std::vector<PendingRequest> requests = std::move(pending_);
    std::vector<std::vector<int>> paths = std::move(pending_paths_);
    pending_.clear();
    pending_paths_.clear();
    for (std::size_t offset = 0; offset < requests.size(); ++offset) {
        backup(paths[offset], expand(requests[offset]));
    }
    return true;
}

/*
{
  "責務": { "Searcher::expand": "専門家の出力を混合して leaf を展開し、node の記録を固定する" },
  "処理": [
    "出力を返した専門家だけで重みを再正規化し、value と policy を混合する",
    "policy は合法手マスク後に正規化し、全て 0 なら一様にする",
    "全専門家が出力できなければ固定の駒価値評価と一様 policy へ戻す",
    "子を作り、node の状態を Expanded に固定する（再評価で上書きしない）"
  ],
  "引数": { "request": "推論済みの leaf" },
  "戻り値": { "value": "混合後の根視点 value。呼び出し側の backup が使う" },
  "副作用": { "arena_": "子 node を追加し、leaf を Expanded にする", "usage_": "利用集計を更新する" }
}
*/
double Searcher::expand(PendingRequest& request) {
    const std::size_t move_count = request.moves.size();
    std::array<bool, kExpertCount> returned{};
    for (std::size_t expert = 0; expert < kExpertCount; ++expert) {
        returned[expert] = request.outputs[expert].has_value();
    }
    NodeTrace trace;
    trace.bundle_version = bundle_.version;
    trace.router_version = router_.version();
    std::vector<double> policy(move_count, 0.0);
    double value = 0.0;
    const std::optional<std::array<double, kExpertCount>> mix = finalize_weights(request.weights, returned);
    // 重みが全て 0 の場合は、出力を返した専門家の一様な平均になる
    if (mix) {
        std::size_t used = 0;
        for (std::size_t expert = 0; expert < kExpertCount; ++expert) {
            if (!returned[expert]) {
                continue;
            }
            const ExpertOutput& output = *request.outputs[expert];
            trace.weights[expert] = (*mix)[expert];
            trace.values[expert] = output.value_root;
            trace.cost += output.cost;
            value += (*mix)[expert] * output.value_root;
            for (std::size_t move = 0; move < move_count; ++move) {
                policy[move] += (*mix)[expert] * output.policy[move];
            }
            usage_.node_counts[expert] += 1;
            usage_.cost[expert] += output.cost;
            ++used;
        }
        usage_.evaluated_nodes += 1;
        if (used >= 2) {
            usage_.multi_expert_nodes += 1;
        }
    } else {
        // 全専門家が出力できない時は、固定の駒価値評価と一様 policy へ戻す
        const Position& position = arena_[static_cast<std::size_t>(request.node)].position;
        const double mover = clamp_unit(static_cast<double>(material_cp(position)) / 1000.0);
        value = position.side_to_move() == root_ ? mover : -mover;
        std::fill(policy.begin(), policy.end(), 1.0 / static_cast<double>(move_count));
        trace.fallback = true;
        usage_.fallback_nodes += 1;
    }
    // 合法手マスク後に正規化する。全て 0 なら一様にする
    double sum = 0.0;
    for (double probability : policy) {
        sum += probability;
    }
    for (double& probability : policy) {
        probability = sum > 0.0 ? probability / sum : 1.0 / static_cast<double>(move_count);
    }
    trace.depth = arena_[static_cast<std::size_t>(request.node)].depth;
    trace.mixed_value = clamp_unit(value);
    record_trace(trace);

    const int first = static_cast<int>(arena_.size());
    for (std::size_t move = 0; move < move_count; ++move) {
        Node child;
        child.parent = request.node;
        child.move = request.moves[move];
        child.prior = policy[move];
        child.depth = arena_[static_cast<std::size_t>(request.node)].depth + 1;
        arena_.push_back(std::move(child));
    }
    Node& leaf = arena_[static_cast<std::size_t>(request.node)];
    leaf.first_child = first;
    leaf.child_count = static_cast<std::uint32_t>(move_count);
    leaf.state = NodeState::Expanded;
    return clamp_unit(value);
}

/*
{
  "責務": { "Searcher::finish": "木から結果を作る。勝ちの証明を優先し、次に最多訪問の手を選ぶ" },
  "処理": [
    "根の子ごとの訪問・平均値・事前確率・証明を集める",
    "根の手番にとって勝ちが証明された子があれば最優先",
    "それ以外は訪問回数が最大の子。同点は平均値、さらに同点は seed の乱数"
  ],
  "引数": { "stop": "停止理由", "root_moves": "根の合法手（根が未展開の時の fallback に使う）" },
  "戻り値": { "outcome": "探索結果" }
}
*/
M2ctsOutcome Searcher::finish(const std::string& stop, const std::vector<Move>& root_moves) {
    M2ctsOutcome outcome;
    outcome.stop = stop;
    outcome.usage = usage_;
    outcome.traces = traces_;
    outcome.bundle_version = bundle_.version;
    outcome.router_version = router_.version();
    outcome.elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started_).count();
    outcome.nodes_allocated = arena_.size();
    outcome.approx_memory_bytes = static_cast<std::uint64_t>(arena_.size()) * sizeof(Node);
    outcome.result.nodes = done_;
    outcome.result.depth = 1;
    const Node& root = arena_[0];
    if (root.state != NodeState::Expanded && root.state != NodeState::Exact) {
        // 根が1度も評価できなかった時は、合法な最初の手を返す
        outcome.result.best_move = root_moves.front();
        outcome.stop = stop == "node_limit" ? "fallback_first_legal" : stop;
        outcome.result.info = "m2cts stop=" + outcome.stop + " playouts=0 bundle=" + bundle_.version;
        for (const Move& move : root_moves) {
            RootMoveStats stats;
            stats.move = move;
            outcome.root_moves.push_back(stats);
        }
        return outcome;
    }
    outcome.root_value = root.visits > 0 ? root.value_sum / static_cast<double>(root.visits) : 0.0;
    std::size_t best = 0;
    bool have_best = false;
    std::vector<std::size_t> ties;
    const auto better_key = [&](const Node& node) {
        const bool win = node.proven && *node.proven >= 1.0;
        const double q = node.visits > 0 ? node.value_sum / static_cast<double>(node.visits) : -2.0;
        return std::array<double, 3>{win ? 1.0 : 0.0, static_cast<double>(node.visits), q};
    };
    for (std::uint32_t offset = 0; offset < root.child_count; ++offset) {
        const Node& child = arena_[static_cast<std::size_t>(root.first_child) + offset];
        RootMoveStats stats;
        stats.move = child.move;
        stats.prior = child.prior;
        stats.visits = child.visits;
        stats.value_mover = child.visits > 0 ? child.value_sum / static_cast<double>(child.visits) : 0.0;
        stats.proven = child.proven;
        outcome.root_moves.push_back(stats);
        if (!have_best || better_key(child) > better_key(arena_[static_cast<std::size_t>(root.first_child) + best])) {
            best = offset;
            have_best = true;
            ties.assign(1, offset);
        } else if (better_key(child) == better_key(arena_[static_cast<std::size_t>(root.first_child) + best])) {
            ties.push_back(offset);
        }
    }
    if (ties.size() > 1) {
        best = ties[rng_.next_index(ties.size())];
    }
    const Node& chosen = arena_[static_cast<std::size_t>(root.first_child) + best];
    outcome.result.best_move = chosen.move;
    const double q = chosen.visits > 0 ? chosen.value_sum / static_cast<double>(chosen.visits) : outcome.root_value;
    outcome.result.score_cp = static_cast<std::int32_t>(std::lround(q * static_cast<double>(config_.score_scale_cp)));
    outcome.result.info = "m2cts stop=" + stop + " playouts=" + std::to_string(done_) +
                          " batches=" + std::to_string(usage_.batches) + " bundle=" + bundle_.version +
                          " router=" + router_.version() + " eldest=" + std::to_string(usage_.node_counts[0]) +
                          " second=" + std::to_string(usage_.node_counts[1]) +
                          " third=" + std::to_string(usage_.node_counts[2]);
    return outcome;
}

/*
{
  "責務": { "Searcher::run": "根を作り、選択・バッチ推論・backup を予算まで繰り返す" },
  "処理": [
    "根が終端・合法手なしなら指さずに終える",
    "選択した leaf が推論待ちなら先にバッチを処理する",
    "予算に達する前に中断・時間超過があれば推論待ちを破棄して止める",
    "根の勝ちが証明されたら早期に止める"
  ],
  "戻り値": { "outcome": "探索結果" }
}
*/
M2ctsOutcome Searcher::run() {
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position_);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        M2ctsOutcome outcome;
        outcome.stop = "terminal";
        outcome.result.info = "m2cts stop=terminal";
        outcome.bundle_version = bundle_.version;
        outcome.router_version = router_.version();
        return outcome;
    }
    const std::vector<Move> root_moves = generate_legal_moves(position_);
    if (root_moves.empty()) {
        M2ctsOutcome outcome;
        outcome.stop = "no_legal_moves";
        outcome.result.info = "m2cts stop=no_legal_moves";
        outcome.bundle_version = bundle_.version;
        outcome.router_version = router_.version();
        return outcome;
    }
    Node root;
    root.position = position_;
    root.has_position = true;
    arena_.push_back(std::move(root));

    std::string stop = "node_limit";
    while (issued_ < budget_) {
        if (stop_requested(stop)) {
            abandon_pending();
            break;
        }
        if (arena_[0].proven) {
            stop = "proven";
            break;
        }
        // 根から PUCT で leaf まで降り、経路へ予約訪問を付ける
        std::vector<int> path{0};
        while (arena_[static_cast<std::size_t>(path.back())].state == NodeState::Expanded &&
               !arena_[static_cast<std::size_t>(path.back())].proven) {
            const int child = choose_child(path.back());
            ensure_position(child);
            path.push_back(child);
        }
        const int leaf = path.back();
        add_virtual(path);
        const NodeState state = arena_[static_cast<std::size_t>(leaf)].state;
        if (state == NodeState::Pending) {
            // 同じ leaf が推論待ちなら、先にバッチを処理してからやり直す
            remove_virtual(path);
            if (!flush()) {
                stop_requested(stop);
                break;
            }
            continue;
        }
        issued_ += 1;
        if (state == NodeState::Exact || arena_[static_cast<std::size_t>(leaf)].proven) {
            // 確定済みの node は、確定値をそのまま backup する
            backup(path, *arena_[static_cast<std::size_t>(leaf)].proven);
            continue;
        }
        if (enqueue_leaf(leaf, path) && pending_.size() >= config_.batch_size) {
            if (!flush()) {
                stop_requested(stop);
                break;
            }
        }
    }
    if (!pending_.empty()) {
        if (stop == "node_limit" || stop == "proven") {
            if (!flush()) {
                stop_requested(stop);
            }
        } else {
            abandon_pending();
        }
    }
    return finish(stop, root_moves);
}

} // namespace

/*
{
  "責務": { "run_m2cts": "共通 PUCT 探索の各 leaf で Router が専門家を選び、校正済み出力を混合する探索本体" },
  "引数": { "position": "根局面", "history": "履歴", "limits": "上限", "config": "設定", "bundle": "bundle", "router": "Router", "cancel": "中断旗" },
  "戻り値": { "outcome": "結果と診断記録" },
  "エラー": { "std::invalid_argument": "履歴の不一致、設定の不正、bundle と Router の版の不一致、有効な専門家が無い" }
}
*/
M2ctsOutcome run_m2cts(const Position& position, std::span<const Position> history, const SearchLimits& limits,
                       const M2ctsConfig& config, const ExpertBundle& bundle, const Router& router,
                       const std::atomic<bool>& cancel) {
    if (history.empty() || !detail::same_position(history.back(), position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    if (config.batch_size < 1 || !std::isfinite(config.c_puct) || config.c_puct < 0.0 ||
        !std::isfinite(config.fpu_reduction) || !(config.ambiguity_ratio > 0.0 && config.ambiguity_ratio <= 1.0) ||
        config.score_scale_cp < 1 || config.progress_plies == 0) {
        throw std::invalid_argument("m2cts config is invalid");
    }
    if (bundle.version.empty() || router.bundle_version() != bundle.version) {
        throw std::invalid_argument("m2cts router bundle version does not match the pinned bundle version");
    }
    bool any = false;
    for (std::size_t index = 0; index < kExpertCount; ++index) {
        const std::shared_ptr<const Expert>& expert = bundle.experts[index];
        if (!expert) {
            continue;
        }
        if (expert->bundle_version() != bundle.version || expert->id() != static_cast<ExpertId>(index)) {
            throw std::invalid_argument("m2cts expert bundle version or id does not match the pinned bundle");
        }
        any = true;
    }
    if (!any) {
        throw std::invalid_argument("m2cts bundle has no available expert");
    }
    Searcher searcher(position, history, limits, config, bundle, router, cancel);
    return searcher.run();
}

/*
{
  "責務": { "M2ctsEngine": "設定・bundle・Router から Engine を作る" },
  "引数": { "config": "探索設定", "bundle": "専門家の組。空なら既定", "router": "Router。空なら固定位相" },
  "エラー": { "std::invalid_argument": "設定が不正、bundle と Router の版が不一致" }
}
*/
M2ctsEngine::M2ctsEngine(M2ctsConfig config, std::shared_ptr<const ExpertBundle> bundle,
                         std::shared_ptr<const Router> router)
    : config_(config), bundle_(std::move(bundle)), router_(std::move(router)) {
    if (!bundle_) {
        bundle_ = std::make_shared<const ExpertBundle>(make_default_bundle());
    }
    if (!router_) {
        router_ = std::make_shared<const FixedPhaseRouter>(bundle_->version);
    }
    if (router_->bundle_version() != bundle_->version) {
        throw std::invalid_argument("m2cts router bundle version does not match the pinned bundle version");
    }
    if (config_.batch_size < 1 || config_.score_scale_cp < 1) {
        throw std::invalid_argument("m2cts config is invalid");
    }
}

/*
{
  "責務": { "name": "Engine 名を返す" },
  "戻り値": { "name": "ryumon_m2cts" }
}
*/
std::string M2ctsEngine::name() const {
    return "ryumon_m2cts";
}

/*
{
  "責務": { "search": "履歴なしの探索。局面だけを履歴とみなす" },
  "引数": { "position": "探索対象の局面", "limits": "上限" },
  "戻り値": { "result": "探索結果" }
}
*/
SearchResult M2ctsEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(single, 1)}};
    return search(request);
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool M2ctsEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理する" },
  "引数": { "request": "局面・上限・履歴" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
}
*/
SearchResult M2ctsEngine::search(const SearchRequest& request) {
    return search_with_outcome(request).result;
}

/*
{
  "責務": { "search_with_outcome": "履歴つき探索を行い、診断記録つきの結果を返す" },
  "引数": { "request": "局面・上限・履歴" },
  "戻り値": { "outcome": "結果と診断記録" }
}
*/
M2ctsOutcome M2ctsEngine::search_with_outcome(const SearchRequest& request) {
    return run_m2cts(request.position, request.history.positions, request.limits, config_, *bundle_, *router_, cancel_);
}

/*
{
  "責務": { "pinned_bundle_version": "対局開始時に固定した bundle 版を返す" },
  "戻り値": { "version": "bundle 版" }
}
*/
std::string M2ctsEngine::pinned_bundle_version() const {
    return bundle_->version;
}

/*
{
  "責務": { "pinned_router_version": "対局開始時に固定した Router 版を返す" },
  "戻り値": { "version": "Router 版" }
}
*/
std::string M2ctsEngine::pinned_router_version() const {
    return router_->version();
}

/*
{
  "責務": { "request_cancel": "探索の中断を要求する" },
  "副作用": { "cancel_": "true になる" }
}
*/
void M2ctsEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void M2ctsEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "立っていれば true" }
}
*/
bool M2ctsEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

} // namespace kadoka::shogi::m2cts
