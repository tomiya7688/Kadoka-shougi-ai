#pragma once

/* {"責務": "Random Family（Issue #352）の記録と比較を提供する。random 手と強い再解析・対局結果を分けた学習データの記録、MINOR など他の探索方式との被覆比較、画面（#323）へ渡す JSON を作る", "依存": ["kadoka_shogi_random_family（選択の記録と指標）"], "補足": "設計は doc/ai/RANDOM_FAMILY_V1.md。MINOR の棋譜（#351）と画面の描画（#323）は呼び出し側で、本ヘッダは入出力の口だけを持つ"} */

#include "kadoka/random_family/random_family.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::random_family {

/* {"責務": "Reanalysis: 後から行う強い再解析の結果（random 手とは別の教師ラベル）を保持する", "フィールド": {"evaluator": "再解析した評価器の名前", "best_move": "再解析の最善手", "score": "その評価値（手番側の視点）"}} */
struct Reanalysis {
    std::string evaluator;
    Move best_move{};
    int score = 0;
};

/* {"責務": "TrajectoryRecord: 1手の探索の記録を、打った手・再解析・対局結果に分けて保持する", "フィールド": {"participant_id": "参加者番号", "game_id": "対局番号", "trace": "選択の記録（打った手・候補・確率・評価）", "reanalysis": "後からの強い再解析（未実施は空）", "result": "対局結果（未確定は空）"}} */
struct TrajectoryRecord {
    std::uint64_t participant_id = 0;
    std::uint64_t game_id = 0;
    DecisionTrace trace{};
    std::optional<Reanalysis> reanalysis{};
    std::optional<std::string> result{};
};

/* {"責務": "trajectory_to_json: 記録を1行の JSON にする（random 手は正解扱いせず、再解析と結果を別の項目にする）", "引数": {"record": "記録"}, "戻り値": {"json": "1行の JSON"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::string trajectory_to_json(const TrajectoryRecord& record);

/* {"責務": "RelabelCounts: 再解析の件数の集計を保持する", "フィールド": {"relabeled": "再解析した件数", "changed": "最善手が打った手と違った件数"}} */
struct RelabelCounts {
    std::size_t relabeled = 0;
    std::size_t changed = 0;
};
/* {"責務": "count_relabel_changes: 再解析した記録のうち、最善手が打った手と違う件数を数える（relabel_utility_score の入力）", "引数": {"records": "記録の列"}, "戻り値": {"counts": "再解析した件数と、手が変わった件数"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] RelabelCounts count_relabel_changes(std::span<const TrajectoryRecord> records);

/* {"責務": "ExplorationRun: 1つの探索方式（Random Family の方式や #351 の MINOR）が生んだ対局の辺を保持する", "フィールド": {"method": "方式の名前", "games": "対局ごとの（局面, 手）の鍵の列", "nodes": "使った探索ノード数"}} */
struct ExplorationRun {
    std::string method;
    std::vector<std::vector<DatasetCoverageRecord>> games{};
    std::uint64_t nodes = 0;
};

/* {"責務": "ExplorationRow: 被覆の比較の指標を保持する", "フィールド": {"method": "方式の名前", "new_edges_per_1k_games": "1000対局あたりの新しい辺", "useful_rare_edges": "有用と指定された稀な辺のうち見つけた数", "golden_discoveries": "golden と指定された辺のうち見つけた数", "duplicate_ratio": "重複した辺の割合", "new_edges_per_million_nodes": "100万ノードあたりの新しい辺（ノードが0なら空）"}} */
struct ExplorationRow {
    std::string method;
    double new_edges_per_1k_games = 0.0;
    std::size_t useful_rare_edges = 0;
    std::size_t golden_discoveries = 0;
    double duplicate_ratio = 0.0;
    std::optional<double> new_edges_per_million_nodes{};
};

/* {"責務": "compare_exploration: 同じ基準に対する複数方式の被覆の指標を求める（coverage 指向と確率的探索の比較）", "処理": ["1: 方式ごとに全対局の辺を集める", "2: 基準に無い一意な辺と、指定集合との一致を数える"], "引数": {"runs": "方式ごとの辺", "reference": "既にある辺", "useful": "有用と判定する辺", "golden": "golden の辺"}, "戻り値": {"rows": "runs と同じ順の指標"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::vector<ExplorationRow> compare_exploration(std::span<const ExplorationRun> runs,
                                                              std::span<const DatasetCoverageRecord> reference,
                                                              std::span<const DatasetCoverageRecord> useful,
                                                              std::span<const DatasetCoverageRecord> golden);

/* {"責務": "selected_rank: 選んだ手の評価順位（1が最善、同点は同順位）を返す", "引数": {"trace": "記録"}, "戻り値": {"rank": "順位（手が無いか評価が未確定なら空）"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::optional<std::size_t> selected_rank(const DecisionTrace& trace);

/* {"責務": "dashboard_json: #323 の画面へ渡す、方式1つ分の集計と決定ごとの JSON を作る", "処理": ["1: 決定ごとに記録・エントロピー・順位を並べる", "2: RandomnessBudget と段階ごとの平均エントロピー、指標の行、DatasetValue を添える"], "引数": {"row": "指標の行（rating と coverage_gain を含む）", "traces": "決定の記録の列", "dataset": "DatasetValue の各項目"}, "戻り値": {"json": "1行の JSON"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] std::string dashboard_json(const FamilyBenchmarkRow& row, std::span<const DecisionTrace> traces,
                                         const DatasetValueInputs& dataset);

} // namespace kadoka::random_family
