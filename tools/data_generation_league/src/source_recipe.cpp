#include "kadoka/datagen/source_recipe.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::datagen {
namespace {

/* {
  "責務": "ordering_key: seed と job_key から出所内の抽出順の値を作る",
  "引数": "seed: recipe の seed / key: job_key",
  "戻り値": "64bit の順序値",
  "処理": "seed を初期値にした FNV-1a と最終攪拌"
} */
std::uint64_t ordering_key(std::uint64_t seed, const std::string& key) {
    std::uint64_t hash = 0xcbf29ce484222325ULL ^ seed;
    for (const unsigned char c : key)
        hash = (hash ^ c) * 0x100000001b3ULL;
    hash = (hash ^ (hash >> 30)) * 0xbf58476d1ce4e5b9ULL;
    return hash ^ (hash >> 31);
}

} // namespace

/* {
  "責務": "select_training_games: recipe に従って学習に使う棋譜を選ぶ",
  "引数": "records: 候補 / recipe: 条件",
  "戻り値": "選んだ添字（昇順）",
  "処理": "検査、除外、出所ごとの上限つき抽出",
  "エラー": "不正な recipe と記録は std::invalid_argument"
} */
std::vector<std::size_t> select_training_games(const std::vector<GameRecord>& records, const SourceRecipe& recipe) {
    for (const double share : recipe.max_share)
        if (!(share >= 0.0 && share <= 1.0))
            throw std::invalid_argument("source share must be within 0..1");
    if (recipe.max_share[static_cast<std::size_t>(SourceKind::external_kifu)] > 0.5)
        throw std::invalid_argument("external source share must not exceed 0.5");
    std::array<std::vector<std::pair<std::uint64_t, std::size_t>>, 4> buckets;
    std::set<std::string> seen;
    for (std::size_t index = 0; index < records.size(); ++index) {
        const auto& record = records[index];
        validate_game_record(record);
        if (record.termination == Termination::abnormal || !seen.insert(record.job_key).second)
            continue;
        buckets[static_cast<std::size_t>(record.source)].emplace_back(ordering_key(recipe.seed, record.job_key), index);
    }
    std::vector<std::size_t> selected;
    // 自己棋譜を先に取り、他の出所は残りの枠だけを使う
    for (const auto source : {SourceKind::self_play, SourceKind::official_league, SourceKind::generation_league,
                              SourceKind::external_kifu}) {
        auto& bucket = buckets[static_cast<std::size_t>(source)];
        std::sort(bucket.begin(), bucket.end());
        const auto cap = static_cast<std::size_t>(recipe.max_share[static_cast<std::size_t>(source)] *
                                                  static_cast<double>(recipe.target_games));
        for (std::size_t n = 0; n < std::min(cap, bucket.size()) && selected.size() < recipe.target_games; ++n)
            selected.push_back(bucket[n].second);
    }
    std::sort(selected.begin(), selected.end());
    return selected;
}

} // namespace kadoka::datagen
