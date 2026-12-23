#include "kadoka/maze/maze_complexity.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::maze {

namespace {

// 合法応手数がこの値以上で有力手が1つ以下なら、見かけだけの複雑さ（FAKE_COMPLEXITY）とみなす（既定値 #326）
constexpr std::uint32_t kFakeLegalMoveThreshold = 20;

// 時間の希少さの下限と上限（既定値 #326）。相手の残りが基準の4分の1から4倍の範囲に収める
constexpr double kMinTimeScarcity = 0.25; // 既定値 #326
constexpr double kMaxTimeScarcity = 4.0;  // 既定値 #326

// 根手が安全帯の内側かを、自分の負けの確定を除いて判定する共通の補助
/*
{
  "責務": {
    "is_forced": "根手の負けが確定しているかを判定する"
  },
  "引数": {
    "sample": "根手の入力",
    "config": "閾値"
  },
  "戻り値": {
    "forced": "負けが確定していれば true"
  }
}
*/
bool is_forced(const RootCandidateSample& sample, const SafetyConfig& config) {
    return sample.forced_loss || sample.score_cp <= config.forced_loss_score_cp;
}

} // namespace

/*
{
  "責務": {
    "variant_registry_id": "変種の Registry ID（個体 ID の元になる名前）を返す"
  },
  "引数": {
    "variant": "変種"
  },
  "戻り値": {
    "id": "固定の識別子"
  }
}
*/
std::string_view variant_registry_id(MazeVariant variant) {
    switch (variant) {
    case MazeVariant::Official:
        return "maze_entrance";
    case MazeVariant::PureComplexityMaximizer:
        return "pure_position_complexity_maximizer_v1";
    case MazeVariant::PureSafeComplexitySelector:
        return "pure_safe_complexity_selector_v1";
    case MazeVariant::PureAsymmetricSearchComplexity:
        return "pure_asymmetric_search_complexity_v1";
    }
    return "unknown";
}

/*
{
  "責務": {
    "failure_name": "失敗分類の名前を返す"
  },
  "引数": {
    "failure": "失敗分類"
  },
  "戻り値": {
    "name": "固定の英語名"
  }
}
*/
std::string_view failure_name(MazeFailure failure) {
    switch (failure) {
    case MazeFailure::None:
        return "NONE";
    case MazeFailure::SelfLostInMaze:
        return "SELF_LOST_IN_MAZE";
    case MazeFailure::UnsoundComplexity:
        return "UNSOUND_COMPLEXITY";
    case MazeFailure::FakeComplexity:
        return "FAKE_COMPLEXITY";
    case MazeFailure::EasyForOpponent:
        return "EASY_FOR_OPPONENT";
    case MazeFailure::ComplexityOverpay:
        return "COMPLEXITY_OVERPAY";
    case MazeFailure::DrawMaze:
        return "DRAW_MAZE";
    case MazeFailure::MazeCollapse:
        return "MAZE_COLLAPSE";
    case MazeFailure::CacheStale:
        return "CACHE_STALE";
    case MazeFailure::OpponentOverfit:
        return "OPPONENT_OVERFIT";
    case MazeFailure::ComputeNegative:
        return "COMPUTE_NEGATIVE";
    case MazeFailure::WinConversionLoss:
        return "WIN_CONVERSION_LOSS";
    }
    return "UNKNOWN";
}

/*
{
  "責務": {
    "tolerance_for_budget": "予算ごとに、最善手からどれだけ下がる根手まで複雑化の候補にするかを返す"
  },
  "引数": {
    "budget": "予算"
  },
  "戻り値": {
    "tolerance_cp": "許容する評価の下げ幅（cp）"
  }
}
*/
int tolerance_for_budget(MazeBudget budget) {
    switch (budget) {
    case MazeBudget::Ahead:
        return 100; // 既定値 #326
    case MazeBudget::Equal:
        return 200; // 既定値 #326
    case MazeBudget::Behind:
        return 300; // 既定値 #326
    case MazeBudget::ProvenWin:
        return 0; // 決着済みの勝ちは変換を優先する（既定値 #326）
    }
    return 0;
}

/*
{
  "責務": {
    "budget_for_score": "根の最善評価から予算を決める"
  },
  "引数": {
    "best_score_cp": "根の最善評価（手番側の視点）",
    "config": "安全帯と勝ち帯の閾値"
  },
  "戻り値": {
    "budget": "予算"
  }
}
*/
MazeBudget budget_for_score(int best_score_cp, const SafetyConfig& config) {
    if (best_score_cp >= config.proven_win_cp) {
        return MazeBudget::ProvenWin;
    }
    if (best_score_cp >= config.winning_cp) {
        return MazeBudget::Ahead;
    }
    if (best_score_cp <= -config.winning_cp) {
        return MazeBudget::Behind;
    }
    return MazeBudget::Equal;
}

/*
{
  "責務": {
    "safety_mask": "各根手が安全帯と勝ち帯に入るかを決める"
  },
  "処理": [
    "1: 負けが確定した根手を除く",
    "2: 最善の評価を求める",
    "3: 許容幅と安全上限の小さい方の内側に残す",
    "4: 残りが無ければ評価の最大の根手だけを残す"
  ],
  "引数": {
    "samples": "根手の入力",
    "budget": "予算",
    "config": "閾値"
  },
  "戻り値": {
    "mask": "候補として使えるかの一覧。少なくとも1つは true"
  }
}
*/
std::vector<bool> safety_mask(const std::vector<RootCandidateSample>& samples, MazeBudget budget,
                              const SafetyConfig& config) {
    if (samples.empty()) {
        throw std::invalid_argument("safety_mask needs at least one sample");
    }
    bool any_safe = false;
    int best = 0;
    for (const RootCandidateSample& sample : samples) {
        if (is_forced(sample, config)) {
            continue;
        }
        if (!any_safe || sample.score_cp > best) {
            best = sample.score_cp;
        }
        any_safe = true;
    }
    const int tolerance = std::min(tolerance_for_budget(budget), config.safety_cap_cp);
    std::vector<bool> mask(samples.size(), false);
    bool any = false;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (!is_forced(samples[i], config) && samples[i].score_cp >= best - tolerance) {
            mask[i] = true;
            any = true;
        }
    }
    if (!any) {
        // 全て負けが確定している時は、評価の最大の根手だけを残す（合法手を返すため）
        std::size_t index = 0;
        for (std::size_t i = 1; i < samples.size(); ++i) {
            if (samples[i].score_cp > samples[index].score_cp) {
                index = i;
            }
        }
        mask[index] = true;
    }
    return mask;
}

/*
{
  "責務": {
    "effective_branching": "評価値を温度つきの softmax にした分布の実効分岐（exp(エントロピー)）を求める"
  },
  "引数": {
    "scores_cp": "候補の評価値（cp）",
    "temperature_cp": "温度（cp）"
  },
  "戻り値": {
    "branching": "1以上の実効分岐。空なら0"
  }
}
*/
double effective_branching(const std::vector<int>& scores_cp, double temperature_cp) {
    if (!(temperature_cp > 0.0)) {
        throw std::invalid_argument("temperature_cp must be positive");
    }
    if (scores_cp.empty()) {
        return 0.0;
    }
    const int best = *std::max_element(scores_cp.begin(), scores_cp.end());
    double total = 0.0;
    std::vector<double> weights;
    weights.reserve(scores_cp.size());
    for (const int score : scores_cp) {
        const double weight = std::exp((static_cast<double>(score) - best) / temperature_cp);
        weights.push_back(weight);
        total += weight;
    }
    double entropy = 0.0;
    for (const double weight : weights) {
        const double p = weight / total;
        if (p > 0.0) {
            entropy -= p * std::log(p);
        }
    }
    return std::exp(entropy);
}

/*
{
  "責務": {
    "plausible_count": "最善の評価から許容幅以内の候補数を数える"
  },
  "引数": {
    "scores_cp": "候補の評価値（cp）",
    "tolerance_cp": "許容幅（cp）"
  },
  "戻り値": {
    "count": "有力な候補数（最善を含む）。空なら0"
  }
}
*/
std::size_t plausible_count(const std::vector<int>& scores_cp, int tolerance_cp) {
    if (tolerance_cp < 0) {
        throw std::invalid_argument("tolerance_cp must not be negative");
    }
    if (scores_cp.empty()) {
        return 0;
    }
    const int best = *std::max_element(scores_cp.begin(), scores_cp.end());
    return static_cast<std::size_t>(
        std::count_if(scores_cp.begin(), scores_cp.end(), [&](int score) { return score >= best - tolerance_cp; }));
}

/*
{
  "責務": {
    "complexity_of": "根手1つの入力から複雑性ベクトルを作る"
  },
  "処理": [
    "1: 相手の分岐・評価の揺れ・別手法・戦術を重みつきで足す",
    "2: 未分析の子局面なら自分の負荷を足す",
    "3: 相手から自分を引く"
  ],
  "引数": {
    "sample": "根手の入力",
    "weights": "線形モデルの重み"
  },
  "戻り値": {
    "vector": "成分ごとの複雑性"
  }
}
*/
ComplexityVector complexity_of(const RootCandidateSample& sample, const PredictorWeights& weights) {
    ComplexityVector out;
    out.branch = weights.opponent_plausible * static_cast<double>(sample.opponent_plausible) +
                 weights.opponent_replies * static_cast<double>(sample.opponent_replies);
    out.evaluation = weights.reply_instability * sample.reply_score_stddev;
    out.method = weights.method_disagreement * static_cast<double>(sample.method_disagreement);
    out.tactical = weights.tactical * static_cast<double>(sample.tactical);
    out.opponent_difficulty = out.branch + out.evaluation + out.method + out.tactical;
    out.self_difficulty = sample.cached ? 0.0 : weights.self_per_reply * static_cast<double>(sample.opponent_replies);
    out.asymmetric = out.opponent_difficulty - out.self_difficulty;
    return out;
}

/*
{
  "責務": {
    "choose_candidate": "安全帯の中で、変種の目的を最大にする根手を選ぶ"
  },
  "処理": [
    "1: 入力を検証する",
    "2: 安全帯の内側の候補ごとに変種の目的値を作る",
    "3: 同点は評価の高い方、さらに同点は添字の小さい方を選ぶ"
  ],
  "引数": {
    "samples": "根手の入力",
    "mask": "安全帯の一覧",
    "variant": "変種",
    "best_score_cp": "根の最善評価",
    "weights": "重み"
  },
  "戻り値": {
    "index": "選んだ根手の添字"
  }
}
*/
std::size_t choose_candidate(const std::vector<RootCandidateSample>& samples, const std::vector<bool>& mask,
                             MazeVariant variant, int best_score_cp, const PredictorWeights& weights) {
    if (samples.empty()) {
        throw std::invalid_argument("choose_candidate needs at least one sample");
    }
    if (mask.size() != samples.size()) {
        throw std::invalid_argument("mask size must match samples");
    }
    bool found = false;
    std::size_t chosen = 0;
    double chosen_value = 0.0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (!mask[i]) {
            continue;
        }
        const RootCandidateSample& sample = samples[i];
        const ComplexityVector complexity = complexity_of(sample, weights);
        double value = 0.0;
        switch (variant) {
        case MazeVariant::Official: {
            // 評価を下げ過ぎる複雑化は支払いとして差し引く
            const double overpay = std::max(0, best_score_cp - sample.score_cp) / 100.0;
            value = complexity.asymmetric - overpay * weights.overpay_per_100cp;
            break;
        }
        case MazeVariant::PureComplexityMaximizer:
            value = static_cast<double>(sample.opponent_replies);
            break;
        case MazeVariant::PureSafeComplexitySelector:
            value = static_cast<double>(sample.opponent_plausible);
            break;
        case MazeVariant::PureAsymmetricSearchComplexity:
            value = static_cast<double>(sample.opponent_plausible) - complexity.self_difficulty;
            break;
        }
        const bool better =
            !found || value > chosen_value || (value == chosen_value && sample.score_cp > samples[chosen].score_cp);
        if (better) {
            found = true;
            chosen = i;
            chosen_value = value;
        }
    }
    if (!found) {
        throw std::invalid_argument("choose_candidate needs at least one true mask entry");
    }
    return chosen;
}

/*
{
  "責務": {
    "classify_failure": "迷宮の1回の記録を失敗分類へ振り分ける"
  },
  "処理": [
    "1: 勝ちの局面からの負けや引き分けを先に分類する",
    "2: 自分の負けを分類する",
    "3: 評価の下げ過ぎ・偽の複雑さ・収束・計算の損得・キャッシュ・過適合の順に判定する"
  ],
  "引数": {
    "episode": "1回の記録"
  },
  "戻り値": {
    "failure": "該当する分類。該当が無ければ None"
  }
}
*/
MazeFailure classify_failure(const MazeEpisode& episode) {
    if (episode.won_before && episode.self_lost) {
        return MazeFailure::WinConversionLoss;
    }
    if (episode.won_before && episode.drew_from_winning) {
        return MazeFailure::DrawMaze;
    }
    if (episode.self_lost) {
        return episode.self_extra_nodes > episode.opponent_extra_nodes ? MazeFailure::SelfLostInMaze
                                                                       : MazeFailure::UnsoundComplexity;
    }
    if (episode.score_drop_cp > episode.overpay_threshold_cp) {
        return MazeFailure::ComplexityOverpay;
    }
    if (episode.legal_moves >= kFakeLegalMoveThreshold && episode.plausible_moves <= 1) {
        return MazeFailure::FakeComplexity;
    }
    if (episode.collapsed) {
        return MazeFailure::MazeCollapse;
    }
    if (episode.opponent_extra_nodes < episode.self_extra_nodes) {
        return MazeFailure::ComputeNegative;
    }
    if (episode.high_complexity && episode.opponent_extra_nodes <= 0.0) {
        return MazeFailure::EasyForOpponent;
    }
    if (episode.cache_lookups > 0 && episode.cache_hits == 0) {
        return MazeFailure::CacheStale;
    }
    if (episode.overfit_only_one_method) {
        return MazeFailure::OpponentOverfit;
    }
    return MazeFailure::None;
}

/*
{
  "責務": {
    "compute_exchange_rate": "相手の余計な計算を自分の余計な計算で割った計算交換率を求める"
  },
  "引数": {
    "opponent_extra_nodes": "相手の余計なノード数（推定）",
    "self_extra_nodes": "自分の余計なノード数"
  },
  "戻り値": {
    "rate": "自分の余計な計算が0なら空。それ以外は割った値"
  }
}
*/
std::optional<double> compute_exchange_rate(double opponent_extra_nodes, double self_extra_nodes) {
    if (opponent_extra_nodes < 0.0 || self_extra_nodes < 0.0) {
        throw std::invalid_argument("extra nodes must not be negative");
    }
    if (self_extra_nodes == 0.0) {
        return std::nullopt;
    }
    return opponent_extra_nodes / self_extra_nodes;
}

/*
{
  "責務": {
    "conversion_rate": "指定した複雑性の区分で勝った割合（複雑性から勝ちへの変換率）を求める"
  },
  "引数": {
    "samples": "記録",
    "high_complexity": "true なら上位の区分の割合を求める"
  },
  "戻り値": {
    "rate": "該当する記録が無ければ空。それ以外は勝った割合"
  }
}
*/
std::optional<double> conversion_rate(const std::vector<ConversionSample>& samples, bool high_complexity) {
    std::size_t total = 0;
    std::size_t wins = 0;
    for (const ConversionSample& sample : samples) {
        if (sample.high_complexity != high_complexity) {
            continue;
        }
        ++total;
        wins += sample.won ? 1 : 0;
    }
    if (total == 0) {
        return std::nullopt;
    }
    return static_cast<double>(wins) / static_cast<double>(total);
}

/*
{
  "責務": { "opponent_time_scarcity": "相手の残り時間から、時間の希少さ（OpponentTimeScarcity）を求める。残りが基準より少ないほど大きい" },
  "処理": [
    "残り時間を1ms以上に切り上げる",
    "基準時間を残り時間で割る",
    "既定の下限と上限の間に収める"
  ],
  "引数": {
    "opponent_remaining_ms": "相手の残り時間（ミリ秒。0以上）",
    "reference_ms": "希少さが1になる基準時間（ミリ秒。正の値）"
  },
  "戻り値": { "scarcity": "下限以上・上限以下の希少さ" },
  "副作用": { "なし": true },
  "エラー": { "残り時間が負・基準時間が0以下": "std::invalid_argument" }
}
*/
double opponent_time_scarcity(std::int64_t opponent_remaining_ms, std::int64_t reference_ms) {
    if (opponent_remaining_ms < 0) {
        throw std::invalid_argument("opponent remaining time must not be negative");
    }
    if (reference_ms <= 0) {
        throw std::invalid_argument("reference time must be positive");
    }
    // 残り時間が0でも割れるように、1ms 以上に切り上げてから比を取る
    const auto remaining = static_cast<double>(std::max<std::int64_t>(opponent_remaining_ms, 1));
    const double ratio = static_cast<double>(reference_ms) / remaining;
    return std::clamp(ratio, kMinTimeScarcity, kMaxTimeScarcity);
}

/*
{
  "責務": { "maze_pressure": "非対称な複雑性に相手の時間の希少さを掛け、迷宮の圧力（MazePressure）を求める" },
  "処理": [
    "希少さが正の有限値かを確かめる",
    "複雑性と希少さの積を返す"
  ],
  "引数": {
    "asymmetric": "非対称な複雑性（ComplexityVector::asymmetric）",
    "scarcity": "相手の時間の希少さ（時計を使わない時は 1.0）"
  },
  "戻り値": { "pressure": "迷宮の圧力" },
  "副作用": { "なし": true },
  "エラー": { "希少さが0以下または有限でない": "std::invalid_argument" }
}
*/
double maze_pressure(double asymmetric, double scarcity) {
    if (!(scarcity > 0.0) || !std::isfinite(scarcity)) {
        throw std::invalid_argument("time scarcity must be positive and finite");
    }
    return asymmetric * scarcity;
}

} // namespace kadoka::maze
