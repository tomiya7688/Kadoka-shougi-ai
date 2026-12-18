#include "kadoka/yuki/yuki_expert.hpp"

#include "kadoka/usi.hpp"

#include <sstream>

namespace kadoka::yuki {

namespace {

/*
{
  "責務": {
    "quote": "JSON の文字列を囲んでエスケープする"
  },
  "処理": [
    "JSON の文字列を囲んでエスケープする"
  ],
  "引数": {
    "text": "文字列"
  },
  "戻り値": {
    "値": "引用符つきの文字列"
  }
}
*/
std::string quote(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\')
            out += '\\';
        out += c;
    }
    return out + "\"";
}

/*
{
  "責務": {
    "quote_array": "文字列配列を JSON にする"
  },
  "処理": [
    "文字列配列を JSON にする"
  ],
  "引数": {
    "items": "配列"
  },
  "戻り値": {
    "値": "JSON"
  }
}
*/
std::string quote_array(const std::vector<std::string>& items) {
    std::string out = "[";
    for (std::size_t i = 0; i < items.size(); ++i)
        out += (i ? "," : "") + quote(items[i]);
    return out + "]";
}

} // namespace

const char* score_type_name(ScoreType type) noexcept {
    switch (type) {
    case ScoreType::Exact:
        return "exact";
    case ScoreType::LowerBound:
        return "lower";
    case ScoreType::UpperBound:
        return "upper";
    case ScoreType::Estimate:
        return "estimate";
    }
    return "estimate";
}

YukiExpert::YukiExpert(const NnueEvaluator& evaluator, std::string model_version, YukiOptions options,
                       bool use_tier_profile)
    : evaluator_(evaluator), model_version_(std::move(model_version)), base_options_(options),
      use_tier_profile_(use_tier_profile) {}

ExpertManifest YukiExpert::manifest() const {
    ExpertManifest m;
    m.id = "yuki";
    m.ai_name = "雪の村の死神ユキムラ";
    m.version = "0.2.0";
    m.feature_set = kFeatureSetName;
    m.device = "cpu";
    m.memory_bytes = static_cast<std::uint64_t>(base_options_.tt_mb) * 1024U * 1024U +
                     evaluator_.network().feature_weights.size() * 2U;
    m.score_scale = "centipawn";
    m.perspective = "side_to_move";
    m.supported_tiers = {"ultra_short", "normal", "long"};
    m.best_for = {"low_time", "tactical_perfect_information", "fixed_budget_alpha_beta"};
    return m;
}

RootEvidence YukiExpert::run(const ExpertRequest& request) {
    RootEvidence ev;
    ev.expert_id = "yuki";
    ev.expert_version = manifest().version;
    ev.model_version = model_version_;
    ev.seed = request.seed;
    std::int64_t budget_ms = 0;
    if (request.limits.hard_ms)
        budget_ms = *request.limits.hard_ms;
    else if (request.limits.soft_ms)
        budget_ms = *request.limits.soft_ms;
    else
        budget_ms = 10000;
    const TimeTier tier = tier_for_budget_ms(budget_ms);
    ev.tier = tier == TimeTier::UltraShort ? "ultra_short" : (tier == TimeTier::Normal ? "normal" : "long");
    YukiOptions options = use_tier_profile_ ? options_for_tier(tier) : base_options_;
    if (use_tier_profile_) {
        // 呼び出し側が構成を固定している項目（置換表の大きさ・枝刈り）は基本構成を優先する。
        options.tt_mb = base_options_.tt_mb;
        options.null_move = base_options_.null_move;
        options.futility = base_options_.futility;
    }
    YukiSearch search(evaluator_, options);
    const SearchResult r = search.search(request.history, request.limits);
    ev.move = r.best_move;
    if (r.best_move)
        ev.move_usi = shogi::move_to_usi(*r.best_move);
    for (const auto& m : r.pv)
        ev.pv_usi.push_back(shogi::move_to_usi(m));
    ev.score_cp = r.score_cp;
    ev.score_type = (r.score_cp >= kMateScore - 1000 || r.score_cp <= -kMateScore + 1000) && !r.fallback
                        ? ScoreType::Exact
                        : ScoreType::Estimate;
    ev.completed_depth = r.depth_reached;
    ev.nodes = r.nodes;
    ev.time_ms = r.elapsed_ms;
    ev.stop = r.stop;
    ev.fallback = r.fallback;
    ev.partial_used = r.partial_used;
    return ev;
}

std::string to_json(const ExpertManifest& m) {
    std::ostringstream o;
    o << "{\"id\":" << quote(m.id) << ",\"ai_name\":" << quote(m.ai_name) << ",\"version\":" << quote(m.version)
      << ",\"feature_set\":" << quote(m.feature_set)
      << ",\"supports_history\":" << (m.supports_history ? "true" : "false")
      << ",\"cancelable\":" << (m.cancelable ? "true" : "false") << ",\"anytime\":" << (m.anytime ? "true" : "false")
      << ",\"device\":" << quote(m.device) << ",\"memory_bytes\":" << m.memory_bytes
      << ",\"cancel_check_nodes\":" << m.cancel_check_nodes << ",\"score_scale\":" << quote(m.score_scale)
      << ",\"perspective\":" << quote(m.perspective) << ",\"supported_tiers\":" << quote_array(m.supported_tiers)
      << ",\"best_for\":" << quote_array(m.best_for) << "}";
    return o.str();
}

std::string to_json(const RootEvidence& e) {
    std::ostringstream o;
    o << "{\"expert_id\":" << quote(e.expert_id) << ",\"expert_version\":" << quote(e.expert_version)
      << ",\"model_version\":" << quote(e.model_version) << ",\"move\":" << (e.move ? quote(e.move_usi) : "null")
      << ",\"pv\":" << quote_array(e.pv_usi) << ",\"score_cp\":" << e.score_cp
      << ",\"score_type\":" << quote(score_type_name(e.score_type))
      << ",\"perspective\":\"side_to_move\",\"completed_depth\":" << e.completed_depth << ",\"nodes\":" << e.nodes
      << ",\"time_ms\":" << e.time_ms << ",\"stop_reason\":" << quote(stop_reason_name(e.stop))
      << ",\"fallback\":" << (e.fallback ? "true" : "false")
      << ",\"partial_used\":" << (e.partial_used ? "true" : "false") << ",\"tier\":" << quote(e.tier)
      << ",\"seed\":" << e.seed << "}";
    return o.str();
}

} // namespace kadoka::yuki
