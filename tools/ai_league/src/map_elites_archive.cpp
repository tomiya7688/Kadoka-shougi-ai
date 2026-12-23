#include "kadoka/league/map_elites_archive.hpp"

#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::league {
namespace {

/* 区間数の上限。軸1つあたりの分割数の上限にも使う。 */
constexpr std::uint32_t kMaxBinsPerAxis = 1024;

/* 総セル数の上限。セル数が大きすぎる archive は作れないようにする。 */
constexpr std::size_t kMaxTotalCells = 1048576;

/*
{
  "責務": {
    "validate_config": "軸構成を検査し、総セル数を返す"
  },
  "処理": [
    "軸が空でないことを確認する",
    "各軸の名前が空でなく、重複しないことを確認する",
    "各軸の分割数が 1 以上 1024 以下であることを確認する",
    "分割数の積を上限と比べながら総セル数を求める"
  ],
  "引数": {
    "config": "検査する軸構成"
  },
  "戻り値": {
    "total": "全軸の分割数の積"
  },
  "エラー": {
    "invalid_argument": "軸が空、名前が空または重複、分割数が範囲外、総セル数が上限超過"
  }
}
*/
std::size_t validate_config(const MapElitesConfig& config) {
    if (config.axes.empty())
        throw std::invalid_argument("MapElitesConfig requires at least one axis");

    std::set<std::string> names;
    std::size_t total = 1;
    for (const BehaviorAxis& axis : config.axes) {
        if (axis.name.empty())
            throw std::invalid_argument("behavior axis name must not be empty");
        if (!names.insert(axis.name).second)
            throw std::invalid_argument("behavior axis names must be unique");
        if (axis.bins < 1 || axis.bins > kMaxBinsPerAxis)
            throw std::invalid_argument("behavior axis bins must be between 1 and 1024");
        /* 桁あふれの前に上限を超えたかを判定する。 */
        total *= axis.bins;
        if (total > kMaxTotalCells)
            throw std::invalid_argument("total cell count exceeds the archive limit");
    }
    return total;
}

/*
{
  "責務": {
    "validate_candidate_id": "個体IDが空でないか検査する"
  },
  "引数": {
    "participant": "検査する個体ID"
  },
  "エラー": {
    "invalid_argument": "IDの値が空"
  }
}
*/
void validate_candidate_id(const best::ParticipantId& participant) {
    if (participant.value.empty())
        throw std::invalid_argument("participant id must not be empty");
}

} /* namespace */

/*
{
  "責務": {
    "MapElitesArchive": "軸構成を検査して空の archive を作る"
  },
  "引数": {
    "config": "軸の構成"
  },
  "処理": [
    "軸構成と総セル数を検査する",
    "検査済みの構成を保持する"
  ],
  "エラー": {
    "invalid_argument": "軸構成が不正"
  }
}
*/
MapElitesArchive::MapElitesArchive(MapElitesConfig config)
    : config_(std::move(config)), total_cells_(validate_config(config_)) {}

/*
{
  "責務": {
    "cell_of": "行動特徴の値から、所属するセル番号を求める"
  },
  "処理": [
    "個数が軸の数と一致することを確認する",
    "各値が有限で 0 以上 1 以下であることを確認する",
    "値 1 は最後の区間へ入れ、それ以外は floor(value * bins) で区間を求める"
  ],
  "引数": {
    "descriptor": "軸と同じ順序・同じ個数の行動特徴の値"
  },
  "戻り値": {
    "cell": "各軸の区間番号を並べたセル番号"
  },
  "エラー": {
    "invalid_argument": "個数が違う、または値が NaN・無限大・範囲外"
  }
}
*/
CellIndex MapElitesArchive::cell_of(const std::vector<double>& descriptor) const {
    if (descriptor.size() != config_.axes.size())
        throw std::invalid_argument("descriptor size must match the number of behavior axes");

    CellIndex cell;
    cell.reserve(descriptor.size());
    for (std::size_t axis = 0; axis < descriptor.size(); ++axis) {
        const double value = descriptor[axis];
        if (!std::isfinite(value) || value < 0.0 || value > 1.0)
            throw std::invalid_argument("behavior descriptor values must be finite and within [0, 1]");

        const std::uint32_t bins = config_.axes[axis].bins;
        /* 値 1 は最後の区間へ入れる。丸めで bins に達した場合も最後の区間にする。 */
        const auto raw = static_cast<std::uint64_t>(std::floor(value * static_cast<double>(bins)));
        const auto bin = raw >= bins ? bins - 1 : static_cast<std::uint32_t>(raw);
        cell.push_back(bin);
    }
    return cell;
}

/*
{
  "責務": {
    "insert": "個体の評価結果を archive へ投入し、セルの elite を更新する"
  },
  "処理": [
    "入力（ID・rating・descriptor）を検査する",
    "descriptor からセル番号を求める",
    "同じ個体が別のセルにいれば旧セルから外す",
    "同じ個体が同じセルにいれば最新の評価で置き換える",
    "空のセルは追加する",
    "セルの elite より rating が厳密に高ければ置き換える",
    "それ以外は既存の elite を残す"
  ],
  "引数": {
    "candidate": "投入する評価結果（個体ID・rating・descriptor）"
  },
  "戻り値": {
    "outcome": "added: 空のセルへ入った。replaced: elite を置き換えた。rejected: 既存の elite が残った"
  },
  "副作用": {
    "elites_": "elite の追加・置換・削除",
    "cell_of_participant_": "個体の所在の更新"
  },
  "エラー": {
    "invalid_argument": "IDが空、ratingが非有限、descriptorが不正"
  },
  "補足": [
    "同じ個体が同じセルで再投入された場合は、rating が下がっても最新の評価で置き換える",
    "別のセルへ移った個体は、移動先で負けても移動元の elite には戻らない"
  ]
}
*/
InsertOutcome MapElitesArchive::insert(EliteCandidate candidate) {
    validate_candidate_id(candidate.participant);
    if (!std::isfinite(candidate.rating))
        throw std::invalid_argument("rating must be finite");
    CellIndex cell = cell_of(candidate.descriptor);

    /* 同じ個体が既に載っている場合、そのセルを探す。 */
    const auto located = cell_of_participant_.find(candidate.participant.value);
    if (located != cell_of_participant_.end()) {
        if (located->second == cell) {
            /* 同じセルでの再評価は、rating の高低によらず最新の評価で置き換える。 */
            elites_[cell] = EliteEntry{candidate.participant, candidate.rating, std::move(candidate.descriptor), cell};
            return InsertOutcome::replaced;
        }
        /* 特徴が移ったので、旧セルの elite を外してから新しいセルで競合させる。 */
        elites_.erase(located->second);
        cell_of_participant_.erase(located);
    }

    const auto holder = elites_.find(cell);
    if (holder == elites_.end()) {
        cell_of_participant_[candidate.participant.value] = cell;
        elites_.emplace(cell,
                        EliteEntry{candidate.participant, candidate.rating, std::move(candidate.descriptor), cell});
        return InsertOutcome::added;
    }

    /* 同じ rating は既存の elite を残す。厳密に高い時だけ置き換える。 */
    if (candidate.rating > holder->second.rating) {
        cell_of_participant_.erase(holder->second.participant.value);
        cell_of_participant_[candidate.participant.value] = cell;
        holder->second = EliteEntry{candidate.participant, candidate.rating, std::move(candidate.descriptor), cell};
        return InsertOutcome::replaced;
    }
    return InsertOutcome::rejected;
}

/*
{
  "責務": {
    "find_elite": "セル番号から、そのセルの elite を探す"
  },
  "引数": {
    "cell": "探すセル番号"
  },
  "戻り値": {
    "elite": "elite への参照。空なら nullptr"
  }
}
*/
const EliteEntry* MapElitesArchive::find_elite(const CellIndex& cell) const noexcept {
    const auto found = elites_.find(cell);
    return found == elites_.end() ? nullptr : &found->second;
}

/*
{
  "責務": {
    "find_participant": "個体IDから、その個体が elite になっているエントリを探す"
  },
  "引数": {
    "participant": "探す個体ID"
  },
  "戻り値": {
    "elite": "elite への参照。archive に無ければ nullptr"
  }
}
*/
const EliteEntry* MapElitesArchive::find_participant(const best::ParticipantId& participant) const noexcept {
    const auto located = cell_of_participant_.find(participant.value);
    if (located == cell_of_participant_.end())
        return nullptr;
    return find_elite(located->second);
}

/*
{
  "責務": {
    "elites": "全 elite を、セル番号の順で参照する"
  },
  "戻り値": {
    "elites": "セル番号から elite への対応"
  }
}
*/
const std::map<CellIndex, EliteEntry>& MapElitesArchive::elites() const noexcept {
    return elites_;
}

/*
{
  "責務": {
    "occupied_cells": "elite で埋まっているセル数を返す"
  },
  "戻り値": {
    "count": "elite を保持しているセル数"
  }
}
*/
std::size_t MapElitesArchive::occupied_cells() const noexcept {
    return elites_.size();
}

/*
{
  "責務": {
    "total_cells": "archive の総セル数を返す"
  },
  "戻り値": {
    "count": "全軸の分割数の積"
  }
}
*/
std::size_t MapElitesArchive::total_cells() const noexcept {
    return total_cells_;
}

/*
{
  "責務": {
    "config": "archive の軸構成を参照する"
  },
  "戻り値": {
    "config": "投入時に検査済みの軸構成"
  }
}
*/
const MapElitesConfig& MapElitesArchive::config() const noexcept {
    return config_;
}

} /* namespace kadoka::league */
