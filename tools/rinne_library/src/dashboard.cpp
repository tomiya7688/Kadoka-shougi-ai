#include "kadoka/rinne_library/dashboard.hpp"

#include <algorithm>
#include <array>
#include <sstream>

namespace kadoka::rinne_library {
namespace {

/* {"責務": "kDaySeconds: 1日の秒数", "補足": "経過時間の区分に使う"} */
constexpr std::uint64_t kDaySeconds = 86400;

/* {"責務": "kTopReused: 再利用の上位として出す件数", "補足": "5件は #406 の暫定値"} */
constexpr std::size_t kTopReused = 5;

/* {"責務": "kPureEntries: Pure/Reference の静的な登録表", "補足": "機械名は #406 の Pure / Reference の一覧と一致させる"} */
constexpr std::array<PureLibraryEntry, 6> kPureEntries{{
    {"pure_search_library_v1", "Tomiya pure search library AI", "decide_with_library(full, store_online)"},
    {"pure_exact_library_retrieval_v1", "Tomiya pure exact library retrieval AI", "decide_with_library(library)"},
    {"pure_library_warmstart_v1", "Tomiya pure library warm-start AI", "decide_with_library(full)"},
    {"pure_quality_judge_v1", "Tomiya pure quality judge AI", "QualityJudge"},
    {"pure_active_research_scheduler_v1", "Tomiya pure active research scheduler AI", "select_research_frontier"},
    {"pure_library_trained_evaluator_v1", "Tomiya pure library trained evaluator AI", "retrain_evaluator"},
}};

/* {"責務": "json_string: 文字列を JSON の文字列表記にする", "処理": ["1: 引用符と逆斜線を退避する"], "引数": {"text": "制御文字を含まない文字列"}, "戻り値": {"json": "引用符付きの表記"}, "副作用": "なし", "エラー": "なし"} */
std::string json_string(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\')
            out += '\\';
        out += c;
    }
    return out + "\"";
}

} // namespace

/* {"責務": "collect_dashboard: 蔵書と検索実績から指標を集計する", "処理": ["1: 棚・経過時間・ノード数を数える", "2: 矛盾の履歴を数える", "3: 一致率と上位を求める"], "引数": {"store": "蔵書", "stats": "検索実績", "input": "外から与える値"}, "戻り値": {"metrics": "指標"}, "副作用": "なし", "エラー": "なし"} */
DashboardMetrics collect_dashboard(const LibraryStore& store, const RetrievalStats& stats,
                                   const DashboardInput& input) {
    DashboardMetrics m;
    m.input = input;
    for (const StoredEntry& stored : store.entries()) {
        ++m.total;
        m.verified += stored.shelf == Shelf::kVerified;
        m.strong += stored.shelf == Shelf::kStrong;
        m.working += stored.shelf == Shelf::kWorkingNotes;
        const std::uint64_t created = stored.entry.created_at;
        const std::uint64_t age = input.now > created ? input.now - created : 0;
        if (age < kDaySeconds)
            ++m.age_under_day;
        else if (age < 7 * kDaySeconds)
            ++m.age_under_week;
        else
            ++m.age_older;
        m.research_nodes += stored.entry.nodes;
    }
    m.new_today = m.age_under_day;
    for (const KnowledgeRevision& revision : store.revisions()) {
        ++m.revisions;
        if (revision.resolution == "replaced_by_deeper") {
            ++m.archived;
            m.research_nodes += revision.old_entry.nodes;
        } else {
            m.research_nodes += revision.new_entry.nodes;
        }
    }
    m.storage_bytes = store.serialize().size();
    if (stats.lookups > 0)
        m.exact_hit_rate = static_cast<double>(stats.exact_hits) / static_cast<double>(stats.lookups);
    m.saved_nodes = stats.saved_nodes;
    m.top_reused.assign(stats.reuse_by_position.begin(), stats.reuse_by_position.end());
    std::stable_sort(m.top_reused.begin(), m.top_reused.end(),
                     [](const auto& a, const auto& b) { return a.second > b.second; });
    if (m.top_reused.size() > kTopReused)
        m.top_reused.resize(kTopReused);
    return m;
}

/* {"責務": "dashboard_json: 指標を固定順のキーの JSON にする", "処理": ["1: 数値を書く", "2: 未測定は null にする", "3: 上位の局面を配列にする"], "引数": {"metrics": "指標"}, "戻り値": {"json": "JSON オブジェクト"}, "副作用": "なし", "エラー": "なし"} */
std::string dashboard_json(const DashboardMetrics& m) {
    std::ostringstream out;
    /* {"責務": "optional_text: 値が無ければ null を返す", "処理": ["1: 有無で分ける"], "引数": {"value": "値"}, "戻り値": {"text": "JSON の表記"}, "副作用": "なし", "エラー": "なし"} */
    const auto optional_text = [](const std::optional<double>& value) {
        return value ? std::to_string(*value) : std::string("null");
    };
    out << "{\"total\":" << m.total << ",\"verified\":" << m.verified << ",\"strong\":" << m.strong
        << ",\"working\":" << m.working << ",\"archived\":" << m.archived << ",\"revisions\":" << m.revisions
        << ",\"storage_bytes\":" << m.storage_bytes << ",\"new_today\":" << m.new_today
        << ",\"research_nodes\":" << m.research_nodes << ",\"age\":{\"under_day\":" << m.age_under_day
        << ",\"under_week\":" << m.age_under_week << ",\"older\":" << m.age_older
        << "},\"exact_hit_rate\":" << optional_text(m.exact_hit_rate)
        << ",\"near_hit_rate\":null,\"saved_nodes\":" << m.saved_nodes
        << ",\"library_gain\":" << optional_text(m.input.library_gain)
        << ",\"evaluator_generation\":" << m.input.evaluator_generation
        << ",\"research_queue\":" << m.input.research_queue_size << ",\"top_reused\":[";
    for (std::size_t i = 0; i < m.top_reused.size(); ++i)
        out << (i > 0 ? "," : "") << "{\"position\":" << json_string(m.top_reused[i].first)
            << ",\"count\":" << m.top_reused[i].second << "}";
    out << "]}";
    return out.str();
}

std::span<const PureLibraryEntry> pure_library_entries() {
    return kPureEntries;
}

} // namespace kadoka::rinne_library
