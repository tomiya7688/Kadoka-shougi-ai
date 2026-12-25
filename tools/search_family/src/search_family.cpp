/* {
  "責務": {"search_family.cpp": "探索ファミリの共通設定・停止条件の判定と反復実行を実装する"},
  "依存": ["標準ライブラリのみ"]
}
*/

#include "kadoka/search_family/search_family.hpp"

#include "kadoka/ai_technique/contract.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::search_family {

namespace {

/* {
  "責務": {"require_unit_interval": "値が0以上1以下の有限値か確かめ、違えば例外にする"},
  "処理": ["1: 有限かつ0以上1以下か確かめる", "2: 違えば invalid_argument を投げる"],
  "引数": {"value": "検査する値", "name": "エラー文に出す項目名"},
  "戻り値": {},
  "副作用": "なし",
  "エラー": {"invalid_argument": "有限でないか、0未満か1を超える"}
}
*/
void require_unit_interval(const double value, const char* name) {
    /* 有限性を先に確かめる。NaN は比較が偽になるため、範囲判定だけでは通ってしまう */
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + " must be a finite value in [0, 1]");
}

} // namespace

std::string family_name(const SearchFamily family) {
    switch (family) {
    case SearchFamily::AlphaBeta:
        return "alpha_beta";
    case SearchFamily::Mcts:
        return "mcts";
    case SearchFamily::Expectimax:
        return "expectimax";
    case SearchFamily::Beam:
        return "beam";
    }
    throw std::invalid_argument("unknown search family");
}

std::string stop_reason_name(const StopReason reason) {
    switch (reason) {
    case StopReason::Continue:
        return "continue";
    case StopReason::NodeBudgetExhausted:
        return "node_budget_exhausted";
    case StopReason::DepthLimitReached:
        return "depth_limit_reached";
    case StopReason::ConfidenceReached:
        return "confidence_reached";
    }
    throw std::invalid_argument("unknown stop reason");
}

void validate_config(const FamilyConfig& config) {
    /* 既知の探索ファミリだけを受け付ける（名前の取得で未知の値は例外になる） */
    (void)family_name(config.family);
    if (config.max_nodes == 0)
        throw std::invalid_argument("max_nodes must be at least 1");
    if (config.max_depth.has_value() && *config.max_depth == 0)
        throw std::invalid_argument("max_depth must be at least 1 when set");
    if (config.min_confidence.has_value())
        require_unit_interval(*config.min_confidence, "min_confidence");
}

void validate_progress(const Progress& progress) {
    require_unit_interval(progress.confidence, "confidence");
}

StopReason decide_stop(const FamilyConfig& config, const Progress& progress) {
    validate_config(config);
    validate_progress(progress);
    /* 計算予算を最優先にする。予算を超えた探索は他の条件を見ずに止める */
    if (progress.nodes_used >= config.max_nodes)
        return StopReason::NodeBudgetExhausted;
    if (config.max_depth.has_value() && progress.depth_reached >= *config.max_depth)
        return StopReason::DepthLimitReached;
    if (config.min_confidence.has_value() && progress.confidence >= *config.min_confidence)
        return StopReason::ConfidenceReached;
    return StopReason::Continue;
}

double visit_share_confidence(const std::uint64_t best_visits, const std::uint64_t total_visits) {
    if (total_visits == 0)
        throw std::invalid_argument("total_visits must be at least 1");
    if (best_visits > total_visits)
        throw std::invalid_argument("best_visits must not exceed total_visits");
    return static_cast<double>(best_visits) / static_cast<double>(total_visits);
}

std::vector<std::size_t> beam_top_indices(const std::vector<double>& scores, const std::size_t width) {
    if (width == 0)
        throw std::invalid_argument("beam width must be at least 1");
    for (const double score : scores) {
        /* NaN は比較の並びを壊すため、並べる前に拒否する */
        if (!std::isfinite(score))
            throw std::invalid_argument("beam scores must be finite");
    }
    std::vector<std::size_t> order(scores.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    const std::size_t keep = std::min(width, scores.size());
    /* 評価の降順に並べ、同点は位置の小さい順にして結果を決まったものにする */
    std::partial_sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(keep), order.end(),
                      [&scores](const std::size_t a, const std::size_t b) {
                          if (scores[a] != scores[b])
                              return scores[a] > scores[b];
                          return a < b;
                      });
    order.resize(keep);
    return order;
}

StopResult run_until_stop(const FamilyConfig& config, const StepFunction& step) {
    validate_config(config);
    if (!step)
        throw std::invalid_argument("step must be callable");
    Progress progress;
    std::uint64_t iteration = 0;
    while (true) {
        /* 先に停止条件を判定し、止めるなら現在の経過を結果にする */
        const StopReason reason = decide_stop(config, progress);
        if (reason != StopReason::Continue)
            return StopResult{reason, iteration, progress};

        const Progress next = step(iteration);
        validate_progress(next);
        /* ノード数が増えない反復は予算に近づかないため、無限ループを防ぐため拒否する */
        if (next.nodes_used <= progress.nodes_used)
            throw std::invalid_argument("step must increase nodes_used");
        if (next.depth_reached < progress.depth_reached)
            throw std::invalid_argument("depth_reached must not decrease");
        progress = next;
        ++iteration;
    }
}

/* {
  "責務": {"default_family_config": "探索ファミリの仮の共通設定を返す（#210。代表ゲームの baseline 後に置き換える）"},
  "処理": ["1: 探索ファミリごとに仮の計算予算・深さ・信頼度の閾値を選ぶ（#210）", "2: 選んだ設定が validate_config を満たすことを確かめる"],
  "引数": {"family": "探索ファミリ"},
  "戻り値": {"config": "その探索ファミリの仮の設定（#210）"},
  "副作用": "なし",
  "エラー": {"invalid_argument": "未知の探索ファミリ"},
  "補足": ["各数値は #210 の仮の値。退けた案と理由は設計書 SEARCH_FAMILY_V1 の既定値の節に書く"]
}
*/
FamilyConfig default_family_config(const SearchFamily family) {
    FamilyConfig config;
    config.family = family;
    switch (family) {
    case SearchFamily::AlphaBeta:
        config.max_nodes = 2'000'000; // #210 仮
        config.max_depth = 6;         // #210 仮
        break;
    case SearchFamily::Mcts:
        config.max_nodes = 20'000;   // #210 仮
        config.min_confidence = 0.9; // #210 仮（最善の子の訪問割合）
        break;
    case SearchFamily::Expectimax:
        config.max_nodes = 500'000; // #210 仮
        config.max_depth = 4;       // #210 仮
        break;
    case SearchFamily::Beam:
        config.max_nodes = 100'000; // #210 仮
        config.max_depth = 8;       // #210 仮
        break;
    default:
        throw std::invalid_argument("unknown search family");
    }
    validate_config(config);
    return config;
}

/* {
  "責務": {"family_technique_id": "探索ファミリを ai_technique の 'family.technique@version' 形式の識別子にする"},
  "処理": ["1: family を 'search'、technique を family_name の値として組み立てる", "2: 識別子が is_valid_technique_id を満たすか確かめる"],
  "引数": {"family": "探索ファミリ", "version": "手法の版（英数字・'.'・'_'・'-' のみ）"},
  "戻り値": {"id": "例: search.alpha_beta@1"},
  "副作用": "なし",
  "エラー": {"invalid_argument": "未知の探索ファミリ、または版の形式が不正"}
}
*/
std::string family_technique_id(const SearchFamily family, const std::string_view version) {
    std::string id = "search." + family_name(family) + "@" + std::string(version);
    if (!ai_technique::is_valid_technique_id(id))
        throw std::invalid_argument("invalid technique version: " + std::string(version));
    return id;
}

} // namespace kadoka::search_family
