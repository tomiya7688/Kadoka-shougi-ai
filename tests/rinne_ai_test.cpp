/* {"責務": "図書委員のリンネの探索接続・蔵書を使う着手・対局後研究・再学習・対局比較・Dashboard・Pure登録を検証する", "依存": "kadoka_shogi_rinne_ai"} */

#include "kadoka/rinne_library/rinne_ai.hpp"
#include "kadoka/usi.hpp"

#include <cstdio>
#include <string>
#include <vector>

using namespace kadoka;
using namespace kadoka::rinne_library;

namespace {

/* {"責務": "g_failures: 失敗した確認の数", "補足": "main の終了コードに使う"} */
int g_failures = 0;

/* {"責務": "check: 条件が偽なら失敗を記録する", "処理": ["1: 偽なら表示して数える"], "引数": {"ok": "条件", "name": "確認名"}, "戻り値": {}, "副作用": "g_failures を増やす", "エラー": "なし"} */
void check(const bool ok, const char* name) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", name);
        ++g_failures;
    }
}

/* {"責務": "BlindEvaluator: 常に0を返す評価器（再学習の比較元）", "補足": "試験専用"} */
class BlindEvaluator final : public alpha_beta::Evaluator {
  public:
    /* {"責務": "evaluate: 0を返す", "処理": ["1: 0を返す"], "引数": {"position": "使わない"}, "戻り値": {"score": "0"}, "副作用": "なし", "エラー": "なし"} */
    int evaluate(const shogi::Position&) const override {
        return 0;
    }
};

} // namespace

/* {"責務": "main: 各観点を順に確かめる", "処理": ["1: 抽出と局面キー", "2: 着手の使い分け", "3: 対局後研究", "4: 再学習", "5: 対局比較と Dashboard と登録"], "引数": {}, "戻り値": {"code": "失敗が無ければ0"}, "副作用": "失敗を表示する", "エラー": "例外は異常終了"} */
int main() {
    const alpha_beta::MaterialEvaluator material;
    const shogi::Position start = shogi::Position::startpos();
    SearchConfig config;

    check(history_key(start) != history_key(start, {start}), "history separates key");
    check(position_from_key(history_key(start)).to_sfen() == start.to_sfen(), "key roundtrip");

    const Extraction extraction = extract_evidence(start, {}, material, config);
    check(extraction.stop_reason == "completed" && extraction.entry.has_value(), "extract completed");
    check(extraction.entry->candidates.size() == 30 && extraction.entry->depth == 2, "all legal moves");

    SearchConfig cancelled = config;
    cancelled.is_cancelled = [] { return true; };
    const Extraction stopped = extract_evidence(start, {}, material, cancelled);
    check(!stopped.entry && stopped.stop_reason == "cancelled", "cancel stores nothing");

    const shogi::Position mate_in_one = shogi::Position::from_sfen("4k4/9/4P4/9/9/9/9/9/4K4 b G 1");
    const Extraction mate = extract_evidence(mate_in_one, {}, material, config);
    check(mate.entry && mate.entry->proven && mate.entry->value == 1.0, "mate is proven");

    LibraryStore store;
    RetrievalStats stats;
    const Decision first = decide_with_library(PlayMode::kFull, start, {}, material, config, store, stats, true);
    check(first.source == "search" && !first.exact_hit && store.size() == 1, "online store");
    const Decision second = decide_with_library(PlayMode::kFull, start, {}, material, config, store, stats);
    check(second.source == "library" && second.move == first.move && second.nodes == 0, "trusted reuse");
    SearchConfig newer = config;
    newer.evaluator_id = "material_v2";
    const Decision third = decide_with_library(PlayMode::kFull, start, {}, material, newer, store, stats);
    check(third.source == "search" && third.exact_hit, "old evaluator entry only orders");
    const Decision raw = decide_with_library(PlayMode::kRaw, start, {}, material, config, store, stats);
    check(!raw.exact_hit && stats.lookups == 3 && stats.direct_reuses == 1, "raw skips library");
    const Decision none =
        decide_with_library(PlayMode::kFull, shogi::Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1"), {},
                            material, config, store, stats);
    check(none.move.empty() && none.stop_reason == "terminal", "terminal has no move");

    const std::vector<std::string> game = {"7g7f", "3c3d", "8h2b+", "3a2b"};
    LibraryStore research;
    const PostGameReport report = research_game(start, game, shogi::Color::White, material, config, 3, research);
    check(report.examined == 5 && report.researched == 3 && report.accepted >= 1, "post game");
    check(research.size() == report.accepted, "post game stored");
    bool rejected = false;
    try {
        research_game(start, {"1a1b"}, std::nullopt, material, config, 1, research);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "illegal record rejected");

    const BlindEvaluator blind;
    LibraryStore self_only;
    self_only.put(*extraction.entry);
    const LibraryDataset own = build_library_dataset(self_only, "material_v1");
    check(own.train.empty(), "self evidence not trained");

    LibraryStore teacher;
    shogi::Position position = start;
    for (const std::string& text :
         {"7g7f", "3c3d", "8h2b+", "3a2b", "B*4e", "B*8e", "4e6c+", "8e5h+", "5i5h", "8b8c"}) {
        Extraction step = extract_evidence(position, {}, material, config);
        if (step.entry)
            teacher.put(*step.entry, {1.0, 1.0, 0.0});
        const auto move = shogi::move_from_usi(position, text);
        if (!move)
            break;
        position = position.after_move(*move);
    }
    // held-out に入る局面を必ず含めるため、持ち駒の違う局面を足す。
    for (int golds = 0; golds <= 2; ++golds) {
        for (int pawns = 1; pawns <= 18; ++pawns) {
            const std::string hand = std::to_string(pawns) + "P" + (golds > 0 ? std::to_string(golds) + "G" : "");
            const Extraction step = extract_evidence(
                shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b " + hand + " 1"), {}, material, config);
            teacher.put(*step.entry, {1.0, 1.0, 0.0});
        }
    }
    const RetrainResult retrained = retrain_evaluator(teacher, "blind_v1", blind);
    check(retrained.train_count > 0 && retrained.validation_count > 0, "dataset split");
    check(retrained.adopted && retrained.trained_loss < retrained.baseline_loss, "retrain improves held-out");
    check(retrained.evaluator &&
              retrained.evaluator->evaluate(shogi::Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b 9P 1")) > 0,
          "new evaluator");

    const std::string before = store.snapshot_id();
    const BenchmarkResult bench = benchmark_library_gain({start}, material, config, store, 4);
    check(bench.games_per_pair == 2 && bench.library_score == 0.5 && bench.full_score == 0.5, "bench draws");
    check(bench.gains.library_gain == 0.0 && bench.gains.search_gain == 0.0, "bench gains");
    check(bench.snapshot_id == before && store.snapshot_id() == before, "bench keeps store");
    check(bench.stats.exact_hits > 0, "bench uses library");

    DashboardInput input;
    input.now = 100;
    const DashboardMetrics metrics = collect_dashboard(store, stats, input);
    check(metrics.total == 1 && metrics.new_today == 1 && metrics.saved_nodes > 0, "dashboard");
    check(dashboard_json(metrics).find("\"library_gain\":null") != std::string::npos, "dashboard json");
    check(pure_library_entries().size() == 6, "pure entries");

    return g_failures == 0 ? 0 : 1;
}
