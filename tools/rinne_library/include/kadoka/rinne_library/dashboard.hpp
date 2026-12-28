#pragma once

/* {"責務": "Rinne Library Dashboard の指標の集計と JSON 出力、および Pure/Reference の登録を提供する", "依存": "kadoka_shogi_rinne_library", "補足": "画面（#323 GUI）への接続は未接続（#406 依存）"} */

#include "kadoka/rinne_library/rinne_library.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::rinne_library {

/* {"責務": "RetrievalStats: 検索と再利用の実績を数える（再利用率と探索節約の指標）", "フィールド": {"lookups": "検索回数", "exact_hits": "完全一致で見つかった回数", "direct_reuses": "再探索せず蔵書の手を使った回数", "saved_nodes": "直接再利用で省いた探索ノード数（資料の作成時の値）", "reuse_by_position": "局面キーごとの一致回数"}} */
struct RetrievalStats {
    std::uint64_t lookups = 0;
    std::uint64_t exact_hits = 0;
    std::uint64_t direct_reuses = 0;
    std::uint64_t saved_nodes = 0;
    std::map<std::string, std::uint64_t> reuse_by_position;
};

/* {"責務": "DashboardInput: 蔵書の外から与える Dashboard の値", "フィールド": {"now": "現在時刻（UNIX秒）", "library_gain": "測定済みの LibraryGain（未測定は空）", "evaluator_generation": "評価器の世代", "research_queue_size": "調査待ちの件数"}} */
struct DashboardInput {
    std::uint64_t now = 0;
    std::optional<double> library_gain;
    std::uint64_t evaluator_generation = 0;
    std::size_t research_queue_size = 0;
};

/* {"責務": "DashboardMetrics: Rinne Library Dashboard に出す指標", "フィールド": {"total": "収蔵件数", "verified": "Verified の件数", "strong": "Strong の件数", "working": "Working Notes の件数", "archived": "置き換えられて履歴に移った件数", "revisions": "矛盾の履歴の件数", "storage_bytes": "保存文字列のバイト数", "new_today": "直近86400秒の新規件数", "research_nodes": "収蔵資料と新しい矛盾資料の探索ノード数の合計", "age_under_day": "1日未満の件数", "age_under_week": "1日以上7日未満の件数", "age_older": "7日以上の件数", "exact_hit_rate": "完全一致率（検索0回は空）", "saved_nodes": "省いた探索ノード数", "top_reused": "再利用の多い局面（最大5件）", "input": "外から与えた値"}, "補足": "near retrieval の一致率は near retrieval が未実装のため JSON では null（#406）"} */
struct DashboardMetrics {
    std::size_t total = 0;
    std::size_t verified = 0;
    std::size_t strong = 0;
    std::size_t working = 0;
    std::size_t archived = 0;
    std::size_t revisions = 0;
    std::size_t storage_bytes = 0;
    std::size_t new_today = 0;
    std::uint64_t research_nodes = 0;
    std::size_t age_under_day = 0;
    std::size_t age_under_week = 0;
    std::size_t age_older = 0;
    std::optional<double> exact_hit_rate;
    std::uint64_t saved_nodes = 0;
    std::vector<std::pair<std::string, std::uint64_t>> top_reused;
    DashboardInput input;
};

/* {"責務": "collect_dashboard: 蔵書と検索実績から Dashboard の指標を集計する", "処理": ["1: 棚と経過時間ごとに数える", "2: 矛盾の履歴を数える", "3: 一致率と再利用の上位を求める"], "引数": {"store": "蔵書", "stats": "検索実績", "input": "外から与える値"}, "戻り値": {"metrics": "指標"}, "副作用": "なし", "エラー": "なし"} */
DashboardMetrics collect_dashboard(const LibraryStore& store, const RetrievalStats& stats, const DashboardInput& input);

/* {"責務": "dashboard_json: 指標を画面へ渡す JSON にする", "処理": ["1: 固定順のキーで書く", "2: 未測定の値は null にする", "3: 局面キーを JSON 文字列として書く"], "引数": {"metrics": "指標"}, "戻り値": {"json": "1つの JSON オブジェクト"}, "副作用": "なし", "エラー": "なし"} */
std::string dashboard_json(const DashboardMetrics& metrics);

/* {"責務": "PureLibraryEntry: Pure/Reference の登録1件", "フィールド": {"id": "機械名", "display_name": "表示名（Tomiya pure <手法名> AI）", "component": "対応する実装の名前"}} */
struct PureLibraryEntry {
    std::string_view id;
    std::string_view display_name;
    std::string_view component;
};

/* {"責務": "pure_library_entries: #406 の Pure/Reference 6件の登録表を返す", "処理": ["1: 静的な表を返す"], "引数": {}, "戻り値": {"entries": "登録の一覧"}, "副作用": "なし", "エラー": "なし"} */
std::span<const PureLibraryEntry> pure_library_entries();

} // namespace kadoka::rinne_library
