#include "kadoka/archive/relabel_bridge.hpp"

#include <optional>
#include <stdexcept>
#include <string>

namespace kadoka::archive {

namespace {

/* {
  "責務": "require_text: 出典の文字列が空でないことを検査する",
  "処理": ["1: 空文字なら例外を送出する"],
  "引数": ["value: 検査する文字列", "name: エラーに出す項目名"],
  "戻り値": [],
  "エラー": ["空文字の場合はstd::invalid_argument"],
  "副作用": []
} */
void require_text(const std::string& value, const char* name) {
    if (value.empty())
        throw std::invalid_argument(std::string(name) + "は空にできません");
}

} // namespace

relabel::RelabelSource to_relabel_source(const ArchiveEntry& entry) {
    require_text(entry.dataset_id, "dataset_id");
    require_text(entry.dataset_revision, "dataset_revision");
    require_text(entry.sample_id, "sample_id");

    relabel::RelabelSource source;
    source.dataset_id = entry.dataset_id;
    source.dataset_revision = entry.dataset_revision;
    source.sample_id = entry.sample_id;
    source.position_sfen = entry.position_sfen;
    // 元の着手と評価はarchiveに保持しないため空のまま残す（仕様: 元ラベルの保持は依存先のデータ集合側）
    source.observed_move_usi = std::nullopt;
    source.observed_score_cp = std::nullopt;
    return source;
}

std::vector<relabel::RelabelSource> select_relabel_sources(const PositionArchive& archive, const std::size_t count) {
    const auto roots = archive.select_branch_roots(count);
    std::vector<relabel::RelabelSource> sources;
    sources.reserve(roots.size());
    for (const auto& root : roots) {
        const ArchiveEntry* entry = archive.find(root.position_sfen);
        if (entry == nullptr)
            throw std::logic_error("選ばれた起点が保存領域に見つかりません");
        sources.push_back(to_relabel_source(*entry));
    }
    return sources;
}

} // namespace kadoka::archive
