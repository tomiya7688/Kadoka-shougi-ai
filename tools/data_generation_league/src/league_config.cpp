#include "kadoka/datagen/league_config.hpp"

#include "kadoka/best/manifest.hpp"

#include <cmath>
#include <cstddef>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace kadoka::datagen {
namespace {

/* {
  "責務": "kFamilyMultiplier: 対象特徴に掛ける重み（pilot前の仮値、#500）を保持する",
  "補足": "#500 の初期案は2〜4倍。pilot の結果で確定するまで中央値3を仮に使う（仮値: #500）"
} */
inline constexpr double kFamilyMultiplier = 3.0;

/* {
  "責務": "FamilyEntry: family 名と強める特徴の対応を保持する",
  "フィールド": {
    "name": "family 名",
    "target": "強める特徴。std::nullopt は balanced"
  }
} */
struct FamilyEntry {
    std::string_view name;
    std::optional<EvalFeature> target;
};

/* {
  "責務": "kFamilies: 12 family の固定表を保持する",
  "処理": "保存形式の順で family を並べる。dg_defense は玉の安全を強める特徴を共有する（相手強制手の特徴は未定義、#500）"
} */
constexpr std::array<FamilyEntry, 12> kFamilies{{
    {"dg_material", EvalFeature::material},
    {"dg_king_safety", EvalFeature::king_safety},
    {"dg_mobility", EvalFeature::mobility},
    {"dg_control", EvalFeature::control},
    {"dg_tactical", EvalFeature::tactical},
    {"dg_balanced", std::nullopt},
    {"dg_attack", EvalFeature::attack},
    {"dg_defense", EvalFeature::king_safety},
    {"dg_promotion", EvalFeature::promotion},
    {"dg_development", EvalFeature::development},
    {"dg_drop", EvalFeature::drop},
    {"dg_endgame", EvalFeature::endgame},
}};

/* {
  "責務": "special_name: 特殊規則の正式名を返す",
  "引数": "rule: 特殊規則",
  "戻り値": "保存形式で使う dg_ 付きの名前。未知の値は std::invalid_argument",
  "処理": "enum値を固定名へ対応付ける"
} */
std::string_view special_name(SpecialRule rule) {
    switch (rule) {
    case SpecialRule::opening_mix:
        return "dg_opening_mix";
    case SpecialRule::opening_break:
        return "dg_opening_break";
    case SpecialRule::sacrifice:
        return "dg_sacrifice";
    case SpecialRule::counterattack:
        return "dg_counterattack";
    case SpecialRule::exchange:
        return "dg_exchange";
    case SpecialRule::contact_avoid:
        return "dg_contact_avoid";
    case SpecialRule::comeback:
        return "dg_comeback";
    case SpecialRule::conversion:
        return "dg_conversion";
    case SpecialRule::rare_move:
        return "dg_rare_move";
    case SpecialRule::disagreement:
        return "dg_disagreement";
    case SpecialRule::frontier:
        return "dg_frontier";
    case SpecialRule::weight_mix:
        return "dg_weight_mix";
    }
    throw std::invalid_argument("unknown special rule");
}

/* {
  "責務": "level_name: 選択段階の保存名を返す",
  "引数": "level: 選択段階",
  "戻り値": "r0 から r3 の文字列。未知の値は std::invalid_argument",
  "処理": "enum値を固定名へ対応付ける"
} */
std::string_view level_name(SelectorLevel level) {
    switch (level) {
    case SelectorLevel::r0:
        return "r0";
    case SelectorLevel::r1:
        return "r1";
    case SelectorLevel::r2:
        return "r2";
    case SelectorLevel::r3:
        return "r3";
    }
    throw std::invalid_argument("unknown selector level");
}

/* {
  "責務": "splitmix64_next: 再現可能な64bit擬似乱数を1つ進める",
  "引数": "state: 状態（更新される）",
  "戻り値": "64bitの乱数",
  "処理": "splitmix64 の定数で状態を進め、混合して返す"
} */
std::uint64_t splitmix64_next(std::uint64_t& state) {
    state += 0x9e3779b97f4a7c15ULL;
    std::uint64_t value = state;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

/* {
  "責務": "uniform_unit: seed から [0,1) の一様乱数を1つ作る",
  "引数": "seed: 抽出の再現用seed",
  "戻り値": "0以上1未満の値（上位53bitを使う）",
  "処理": "splitmix64 を1回進め、53bitを2^53で割る"
} */
double uniform_unit(std::uint64_t seed) {
    std::uint64_t state = seed;
    const std::uint64_t bits = splitmix64_next(state) >> 11;
    return static_cast<double>(bits) * (1.0 / 9007199254740992.0);
}

/* {
  "責務": "ConfigHashes: 参加者設定から作った実行設定の hash 群を保持する",
  "フィールド": {
    "search": "評価器 family と重みの版",
    "orchestrator": "選択段階・帯・温度・特殊規則",
    "time_control": "予算の仮値（固定node数、#500）"
  }
} */
struct ConfigHashes {
    std::string search;
    std::string orchestrator;
    std::string time_control;
};

/* {
  "責務": "config_hash_for: 参加者設定から実行設定の hash 群を作る",
  "引数": "config: 参加者設定",
  "戻り値": "search・orchestrator・time_control の3つの sha256 hash",
  "処理": "family・重み・段階・特殊規則を各 hash の入力にする。予算は固定node数の仮値（#500）"
} */
ConfigHashes config_hash_for(const LeagueParticipantConfig& config) {
    const auto params = selector_params(config.selector);
    const std::string special = config.special ? std::string(special_name(*config.special)) : std::string("none");
    ConfigHashes hashes;
    hashes.search = kadoka::best::compute_config_hash({
        {"family", config.family},
        {"feature_weight_version", "v1"},
        {"multiplier", std::to_string(kFamilyMultiplier)},
    });
    hashes.orchestrator = kadoka::best::compute_config_hash({
        {"selector", std::string(level_name(config.selector))},
        {"band", std::to_string(params.band)},
        {"temperature", std::to_string(params.temperature)},
        {"special", special},
    });
    // 仮値: 固定node数の予算。実測後に決める（#500）
    hashes.time_control = kadoka::best::compute_config_hash({
        {"budget", "fixed_node_provisional"}, // 仮値 #500
        {"node_limit", "10000"},
    });
    return hashes;
}

} // namespace

/* {
  "責務": "league_configs: データ生成リーグの60参加者（基本48体と特殊12体）の設定を固定順で返す",
  "引数": "なし",
  "戻り値": "60件の設定。順序は基本48体（family順・R0〜R3順）の後に特殊12体",
  "処理": "family表と特殊表から組み合わせを作る",
  "補足": "基本48体は12 family × 4 selector、特殊12体は balanced と R2 を基準にする（#500）"
} */
std::vector<LeagueParticipantConfig> league_configs() {
    std::vector<LeagueParticipantConfig> configs;
    configs.reserve(60);
    const std::array<SelectorLevel, 4> levels{SelectorLevel::r0, SelectorLevel::r1, SelectorLevel::r2,
                                              SelectorLevel::r3};
    for (const auto& family : kFamilies) {
        for (const SelectorLevel level : levels) {
            LeagueParticipantConfig config;
            config.name = std::string(family.name) + "_" + std::string(level_name(level));
            config.family = std::string(family.name);
            config.selector = level;
            configs.push_back(std::move(config));
        }
    }
    const std::array<SpecialRule, 12> specials{
        SpecialRule::opening_mix, SpecialRule::opening_break, SpecialRule::sacrifice, SpecialRule::counterattack,
        SpecialRule::exchange,    SpecialRule::contact_avoid, SpecialRule::comeback,  SpecialRule::conversion,
        SpecialRule::rare_move,   SpecialRule::disagreement,  SpecialRule::frontier,  SpecialRule::weight_mix,
    };
    for (const SpecialRule rule : specials) {
        LeagueParticipantConfig config;
        config.name = std::string(special_name(rule));
        config.family = "dg_balanced";
        config.selector = SelectorLevel::r2;
        config.special = rule;
        configs.push_back(std::move(config));
    }
    return configs;
}

/* {
  "責務": "selector_params: 選択段階に対応する初期帯幅と温度を返す",
  "引数": "level: 選択段階",
  "戻り値": "R0 は帯0、R1 は Δ0.5 / T0.2、R2 は Δ1.5 / T0.7、R3 は Δ3.0 の初期案（#500）",
  "処理": "段階ごとの定数表を引く"
} */
SelectorParams selector_params(SelectorLevel level) noexcept {
    switch (level) {
    case SelectorLevel::r0:
        return {SelectorLevel::r0, 0.0, 1.0};
    case SelectorLevel::r1:
        return {SelectorLevel::r1, 0.5, 0.2}; // 初期案。正規化scoreの校正後に確定（#500）
    case SelectorLevel::r2:
        return {SelectorLevel::r2, 1.5, 0.7}; // 初期案。正規化scoreの校正後に確定（#500）
    case SelectorLevel::r3:
        return {SelectorLevel::r3, 3.0, 1.0}; // 初期案。一様抽出のため温度は使わない（#500）
    }
    return {SelectorLevel::r0, 0.0, 1.0};
}

/* {
  "責務": "family_weights: 評価器 family の特徴重みを返す",
  "引数": "family: family 名",
  "戻り値": "balanced は全特徴1。対象特徴は3倍（pilot で2〜4倍を決める、#500）。未知の family は std::invalid_argument",
  "処理": "family名から対象特徴を引き、重みを組み立てる"
} */
std::array<double, kEvalFeatureCount> family_weights(std::string_view family) {
    for (const auto& entry : kFamilies) {
        if (entry.name != family)
            continue;
        std::array<double, kEvalFeatureCount> weights{};
        weights.fill(1.0);
        if (entry.target)
            weights[static_cast<std::size_t>(*entry.target)] = kFamilyMultiplier; // 仮値（#500）
        return weights;
    }
    throw std::invalid_argument("unknown evaluator family");
}

/* {
  "責務": "weighted_score: 特徴ベクトルと重みの内積で候補の正規化scoreを計算する",
  "引数": "features: 候補の特徴値 / weights: family_weights の結果",
  "戻り値": "重み付き和。NaN や無限大を含む入力は std::invalid_argument",
  "処理": "各特徴が有限か確かめ、重みを掛けて合計する"
} */
double weighted_score(const FeatureVector& features, const std::array<double, kEvalFeatureCount>& weights) {
    double total = 0.0;
    for (std::size_t index = 0; index < kEvalFeatureCount; ++index) {
        if (!std::isfinite(features[index]))
            throw std::invalid_argument("feature value must be finite");
        total += features[index] * weights[index];
    }
    return total;
}

/* {
  "責務": "select_move_index: 正規化scoreの列から1候補の添字を選ぶ",
  "引数": "scores: 候補の正規化score（合法性の確定後の候補だけを渡す） / params: 段階と帯・温度 / calibrated: scoreが歩1相当に校正済みか / seed: 抽出の再現用seed",
  "戻り値": "scores 上の添字。R0 は最大値（同点は最小添字）",
  "処理": "R0 は argmax。R1〜R3 は最善との差が帯以内の候補に softmax（R3 は一様）を適用し、seed から決めた一様乱数で抽出する",
  "補足": "候補空・NaN・無限大・帯や温度が不正・未校正で R1〜R3 を使う場合は std::invalid_argument（#500）"
} */
std::size_t select_move_index(const std::vector<double>& scores, const SelectorParams& params, bool calibrated,
                              std::uint64_t seed) {
    if (scores.empty())
        throw std::invalid_argument("candidate scores must not be empty");
    std::size_t best = 0;
    for (std::size_t index = 0; index < scores.size(); ++index) {
        if (!std::isfinite(scores[index]))
            throw std::invalid_argument("candidate score must be finite");
        if (scores[index] > scores[best])
            best = index;
    }
    if (params.level == SelectorLevel::r0)
        return best;
    if (!calibrated)
        throw std::invalid_argument("R1-R3 require calibrated scores");
    if (!std::isfinite(params.band) || params.band < 0.0)
        throw std::invalid_argument("band must be a finite non-negative value");
    const bool uniform = params.level == SelectorLevel::r3;
    if (!uniform && !(std::isfinite(params.temperature) && params.temperature > 0.0))
        throw std::invalid_argument("temperature must be positive for softmax selection");

    const double top = scores[best];
    std::vector<std::size_t> members;
    std::vector<double> weights;
    for (std::size_t index = 0; index < scores.size(); ++index) {
        if (top - scores[index] > params.band)
            continue;
        members.push_back(index);
        weights.push_back(uniform ? 1.0 : std::exp((scores[index] - top) / params.temperature));
    }
    double total = 0.0;
    for (const double weight : weights)
        total += weight;
    const double target = uniform_unit(seed) * total;
    double cumulative = 0.0;
    for (std::size_t position = 0; position < members.size(); ++position) {
        cumulative += weights[position];
        if (target < cumulative)
            return members[position];
    }
    return members.back();
}

/* {
  "責務": "selection_probabilities: select_move_index が各候補を選ぶ確率を、最終候補集合の上で返す",
  "引数": "scores: 候補の正規化score（合法性の確定後の候補だけを渡す） / params: 段階と帯・温度 / calibrated: scoreが歩1相当に校正済みか",
  "戻り値": "scores と同じ長さの確率列。総和は1。R0 は argmax（同点は最小添字）の1点に1を与える",
  "処理": "select_move_index と同じ帯・softmax・一様の規則で重みを作り、総和で割る。帯の外の候補は0",
  "補足": "選択確率は保存用の記録に使う（#500）。入力の検査は select_move_index と同じ条件で std::invalid_argument"
} */
std::vector<double> selection_probabilities(const std::vector<double>& scores, const SelectorParams& params,
                                            bool calibrated) {
    if (scores.empty())
        throw std::invalid_argument("candidate scores must not be empty");
    std::size_t best = 0;
    for (std::size_t index = 0; index < scores.size(); ++index) {
        if (!std::isfinite(scores[index]))
            throw std::invalid_argument("candidate score must be finite");
        if (scores[index] > scores[best])
            best = index;
    }
    std::vector<double> probabilities(scores.size(), 0.0);
    if (params.level == SelectorLevel::r0) {
        probabilities[best] = 1.0;
        return probabilities;
    }
    if (!calibrated)
        throw std::invalid_argument("R1-R3 require calibrated scores");
    if (!std::isfinite(params.band) || params.band < 0.0)
        throw std::invalid_argument("band must be a finite non-negative value");
    const bool uniform = params.level == SelectorLevel::r3;
    if (!uniform && !(std::isfinite(params.temperature) && params.temperature > 0.0))
        throw std::invalid_argument("temperature must be positive for softmax selection");

    const double top = scores[best];
    double total = 0.0;
    for (std::size_t index = 0; index < scores.size(); ++index) {
        if (top - scores[index] > params.band)
            continue;
        probabilities[index] = uniform ? 1.0 : std::exp((scores[index] - top) / params.temperature);
        total += probabilities[index];
    }
    for (double& probability : probabilities)
        probability /= total;
    return probabilities;
}

/* {
  "責務": "to_participant: 参加者設定を ParticipantRegistry に登録できる個体へ変換する",
  "引数": "config: 参加者設定",
  "戻り値": "kind=experimental、layer=raw、設定hash付きの個体（IDは計算済み）",
  "処理": "family・selector・特殊規則から設定hashを作り、participant_id で ID を作る",
  "補足": "実行予算の hash は固定node数の仮値（#500）。学習は必須ではないため layer は raw"
} */
kadoka::best::Participant to_participant(const LeagueParticipantConfig& config) {
    const auto hashes = config_hash_for(config);
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::experimental;
    participant.family = config.name;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = "datagen.lightweight_eval";
    participant.model_version = "v1";
    participant.search_config_hash = hashes.search;
    participant.orchestrator_config_hash = hashes.orchestrator;
    participant.time_control_config_hash = hashes.time_control;
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

/* {
  "責務": "register_league: 60参加者を登録済みの Registry へ追加する",
  "引数": "registry: 追加先の Registry",
  "戻り値": "なし。ID重複は std::invalid_argument",
  "処理": "league_configs の各設定を to_participant で変換し登録する"
} */
void register_league(kadoka::best::ParticipantRegistry& registry) {
    for (const auto& config : league_configs())
        registry.register_participant(to_participant(config));
}

} // namespace kadoka::datagen
