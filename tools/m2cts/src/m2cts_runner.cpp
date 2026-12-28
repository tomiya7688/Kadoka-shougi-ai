#include "kadoka/m2cts/m2cts_runner.hpp"

#include "kadoka/runtime/headless_match.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::shogi::m2cts {

namespace {

/*
{
  "責務": { "RecordingEngine": "M2ctsEngine を対局へ渡しながら、探索の記録を AblationResult へ集計する" },
  "フィールド": { "engine_": "対局する Engine", "record_": "集計先" }
}
*/
class RecordingEngine final : public Engine {
  public:
    /*
    {
      "責務": { "RecordingEngine": "方式の設定から Engine を作る" },
      "引数": { "arm": "方式", "record": "集計先" }
    }
    */
    RecordingEngine(const AblationArm& arm, AblationResult& record)
        : engine_(arm.config, arm.bundle, arm.router), record_(record) {}

    /*
    {
      "責務": { "name": "Engine 名を返す" },
      "戻り値": { "name": "内側の Engine 名" }
    }
    */
    [[nodiscard]] std::string name() const override {
        return engine_.name();
    }

    /*
    {
      "責務": { "search": "局面だけを履歴として探索し、記録する" },
      "引数": { "position": "局面", "limits": "上限" },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override {
        const Position history[1] = {position};
        return search(SearchRequest{position, limits, SearchHistoryView{history}});
    }

    /*
    {
      "責務": { "history_aware": "履歴を使うことを返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override {
        return true;
    }

    /*
    {
      "責務": { "search": "履歴つきで探索し、利用分布・評価回数・実時間・メモリを加算する" },
      "引数": { "request": "探索要求" },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override {
        const M2ctsOutcome outcome = engine_.search_with_outcome(request);
        ExpertUsage& total = record_.usage;
        const ExpertUsage& add = outcome.usage;
        for (std::size_t expert = 0; expert < kExpertCount; ++expert) {
            total.node_counts[expert] += add.node_counts[expert];
            total.cost[expert] += add.cost[expert];
        }
        total.evaluated_nodes += add.evaluated_nodes;
        total.multi_expert_nodes += add.multi_expert_nodes;
        total.exact_nodes += add.exact_nodes;
        total.fallback_nodes += add.fallback_nodes;
        total.proven_nodes += add.proven_nodes;
        total.batches += add.batches;
        total.max_batch = std::max(total.max_batch, add.max_batch);
        total.abandoned += add.abandoned;
        record_.searches += 1;
        record_.nodes += outcome.result.nodes;
        record_.elapsed_ms += outcome.elapsed_ms;
        record_.max_elapsed_ms = std::max(record_.max_elapsed_ms, outcome.elapsed_ms);
        record_.max_memory_bytes = std::max(record_.max_memory_bytes, outcome.approx_memory_bytes);
        return outcome.result;
    }

  private:
    M2ctsEngine engine_;
    AblationResult& record_;
};

/*
{
  "責務": { "add_game": "1局の結果を候補の色から見て tally へ加える" },
  "処理": ["千日手（指し直し）と引き分けは引き分け、未決着は unfinished へ数える"],
  "引数": { "result": "集計先", "domain": "開始局面の領域", "outcome": "対局結果", "candidate": "候補の色" }
}
*/
void add_game(AblationResult& result, PhaseDomain domain, const runtime::GameOutcome& outcome, Color candidate) {
    if (outcome.result == runtime::GameResult::Unresolved) {
        result.unfinished += 1;
        return;
    }
    MatchTally& by_domain = result.domains.at(static_cast<std::size_t>(domain));
    if (!outcome.winner) {
        result.tally.draws += 1;
        by_domain.draws += 1;
    } else if (*outcome.winner == candidate) {
        result.tally.wins += 1;
        by_domain.wins += 1;
    } else {
        result.tally.losses += 1;
        by_domain.losses += 1;
    }
}

} // namespace

/*
{
  "責務": { "run_router_learning": "分割・教師生成・学習・評価を一続きで行う" },
  "引数": { "positions": "学習に使う局面", "bundle": "専門家の組", "options": "設定" },
  "戻り値": { "report": "学習結果" },
  "エラー": { "std::invalid_argument": "履歴が空、ID の重複、設定の不正、学習集合が空" }
}
*/
RouterLearningReport run_router_learning(std::span<const RouterLearningPosition> positions, const ExpertBundle& bundle,
                                         const RouterLearningOptions& options) {
    std::vector<PositionEntry> entries;
    for (const RouterLearningPosition& item : positions) {
        if (item.history.empty()) {
            throw std::invalid_argument("m2cts router learning needs a non-empty history");
        }
        entries.push_back(PositionEntry{item.position_id, item.group_key});
    }
    RouterLearningReport report;
    report.split = split_holdout_positions(entries, options.ratios, options.seed);
    if (report.split.train.empty()) {
        throw std::invalid_argument("m2cts router learning has no training position");
    }
    // 分割の集合に含まれる局面だけの教師を作る（分割の ID は昇順）
    const auto samples_of = [&](const std::vector<std::uint64_t>& ids) {
        std::vector<CounterfactualSample> samples;
        for (const RouterLearningPosition& item : positions) {
            if (std::binary_search(ids.begin(), ids.end(), item.position_id)) {
                samples.push_back(make_counterfactual_sample(item.history.back(), item.history, options.search, bundle,
                                                             options.counterfactual));
            }
        }
        return samples;
    };
    report.table = train_bucket_router(samples_of(report.split.train), options.training);
    const BucketRouter learned(bundle.version, report.table);
    const FixedPhaseRouter baseline(bundle.version);
    const std::vector<CounterfactualSample> select = samples_of(report.split.select);
    const std::vector<CounterfactualSample> holdout = samples_of(report.split.holdout);
    report.select_regret = router_regret(select, learned, options.training);
    report.select_baseline_regret = router_regret(select, baseline, options.training);
    report.holdout_regret = router_regret(holdout, learned, options.training);
    report.holdout_baseline_regret = router_regret(holdout, baseline, options.training);
    report.adopted = !select.empty() && report.select_regret < report.select_baseline_regret;
    return report;
}

/*
{
  "責務": { "run_ablation": "同じ予算・開始局面の先後交換対局を比較方式ごとに行う" },
  "引数": { "candidate": "候補", "opponents": "比較方式", "openings": "開始局面", "options": "対局条件" },
  "戻り値": { "results": "比較方式ごとの結果" },
  "エラー": { "std::invalid_argument": "予算なし、比較方式か開始局面が空、bundle か Router が空" }
}
*/
std::vector<AblationResult> run_ablation(const AblationArm& candidate, std::span<const AblationArm> opponents,
                                         std::span<const AblationOpening> openings, const AblationOptions& options) {
    if ((!options.limits.node_limit && !options.limits.time_limit) || opponents.empty() || openings.empty()) {
        throw std::invalid_argument("m2cts ablation needs a budget, opponents and openings");
    }
    const auto complete = [](const AblationArm& arm) { return arm.bundle && arm.router; };
    if (!complete(candidate) || !std::all_of(opponents.begin(), opponents.end(), complete)) {
        throw std::invalid_argument("m2cts ablation arm needs a bundle and a router");
    }
    runtime::MatchLimits limits;
    limits.black_search = options.limits;
    limits.white_search = options.limits;
    limits.max_plies = options.max_plies;

    std::vector<AblationResult> results;
    for (const AblationArm& opponent : opponents) {
        AblationResult result;
        result.label = opponent.label;
        AblationResult unused;
        RecordingEngine first(candidate, result);
        RecordingEngine second(opponent, unused);
        for (const AblationOpening& opening : openings) {
            for (const Color color : {Color::Black, Color::White}) {
                const bool black = color == Color::Black;
                const runtime::MatchResult played = runtime::run_headless_match(
                    black ? first : second, black ? second : first, opening.position, limits);
                result.illegal_outputs += played.black_illegal_outputs + played.white_illegal_outputs;
                add_game(result, opening.domain, played.outcome, color);
            }
        }
        const double games = static_cast<double>(result.tally.wins + result.tally.draws + result.tally.losses);
        if (games > 0.0) {
            const double points =
                static_cast<double>(result.tally.wins) + 0.5 * static_cast<double>(result.tally.draws);
            result.score = points / games;
            result.wilson_lower = wilson_lower_bound(points, games);
        }
        results.push_back(std::move(result));
    }
    return results;
}

} // namespace kadoka::shogi::m2cts
