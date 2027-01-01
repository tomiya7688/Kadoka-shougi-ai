#include "kadoka/league/map_elites_archive.hpp"

#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

/*
{
  "責務": {
    "expect": "失敗した契約検証を、メッセージ付きでテスト失敗へ変換する"
  },
  "引数": {
    "condition": "成立を期待する条件",
    "message": "失敗理由"
  },
  "エラー": {
    "runtime_error": "条件が成立しなかった時"
  }
}
*/
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "make_id": "テスト用の個体IDを作る"
  },
  "引数": {
    "name": "個体IDの値"
  },
  "戻り値": {
    "id": "指定された値を持つ個体ID"
  }
}
*/
kadoka::best::ParticipantId make_id(const std::string& name) {
    return kadoka::best::ParticipantId{name};
}

/*
{
  "責務": {
    "make_archive": "2軸（各2区間）の archive を作る"
  },
  "戻り値": {
    "archive": "aggressive_defensive と material_positional の2軸、各2区間の archive"
  }
}
*/
kadoka::league::MapElitesArchive make_archive() {
    kadoka::league::MapElitesConfig config;
    config.axes = {{"aggressive_defensive", 2}, {"material_positional", 2}};
    return kadoka::league::MapElitesArchive(std::move(config));
}

/*
{
  "責務": {
    "candidate": "テスト用の評価結果を作る"
  },
  "引数": {
    "name": "個体IDの値",
    "rating": "評価時 rating",
    "first": "aggressive_defensive の値",
    "second": "material_positional の値"
  },
  "戻り値": {
    "candidate": "投入用の評価結果"
  }
}
*/
kadoka::league::EliteCandidate candidate(const std::string& name, double rating, double first, double second) {
    kadoka::league::EliteCandidate result;
    result.participant = make_id(name);
    result.rating = rating;
    result.descriptor = {first, second};
    return result;
}

/*
{
  "責務": {
    "expect_invalid": "関数呼び出しが invalid_argument で拒否されることを確認する"
  },
  "引数": {
    "action": "拒否されるべき処理",
    "message": "失敗理由"
  },
  "エラー": {
    "runtime_error": "拒否されなかった時"
  }
}
*/
template <typename Action> void expect_invalid(Action action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

} /* namespace */

/*
{
  "責務": {
    "main": "セルごとの最強個体、同点の扱い、移動、再評価、入力拒否を検証する"
  },
  "戻り値": {
    "exit_code": "全検証が成功した時 0"
  }
}
*/
int main() {
    /* 軸構成の拒否: 空、名前の重複、分割数0、総セル数の超過 */
    const auto make_with = [](std::vector<kadoka::league::BehaviorAxis> axes) {
        return kadoka::league::MapElitesArchive(kadoka::league::MapElitesConfig{std::move(axes)});
    };
    expect_invalid([&] { make_with({}); }, "empty axes must be rejected");
    expect_invalid([&] { make_with({{"a", 2}, {"a", 2}}); }, "duplicate axis names must be rejected");
    expect_invalid([&] { make_with({{"a", 0}}); }, "zero bins must be rejected");
    expect_invalid([&] { make_with({{"a", 1025}}); }, "bins above 1024 must be rejected");
    expect_invalid([&] { make_with({{"a", 1024}, {"b", 1024}, {"c", 1024}}); },
                   "total cells above the limit must be rejected");

    auto archive = make_archive();
    expect(archive.total_cells() == 4, "2 x 2 axes should have 4 cells");
    expect(archive.occupied_cells() == 0, "a new archive should be empty");

    /* 区間の割り当て: 0 は先頭、1 は末尾、0.5 は2区間目 */
    expect(archive.cell_of({0.0, 0.49}) == (kadoka::league::CellIndex{0, 0}), "0 and 0.49 should map to bin 0");
    expect(archive.cell_of({0.5, 1.0}) == (kadoka::league::CellIndex{1, 1}), "0.5 and 1.0 should map to the last bin");
    expect_invalid([&] { return archive.cell_of({0.5}); }, "descriptor size mismatch must be rejected");
    expect_invalid([&] { return archive.cell_of({1.1, 0.0}); }, "values above 1 must be rejected");
    expect_invalid([&] { return archive.cell_of({-0.1, 0.0}); }, "negative values must be rejected");
    expect_invalid([&] { return archive.cell_of({std::nan(""), 0.0}); }, "NaN must be rejected");

    /* 空のセルには追加される */
    expect(archive.insert(candidate("alpha", 1500.0, 0.1, 0.1)) == kadoka::league::InsertOutcome::added,
           "the first candidate should fill an empty cell");

    /* 同じセルで rating が高い個体が置き換える */
    expect(archive.insert(candidate("beta", 1600.0, 0.2, 0.2)) == kadoka::league::InsertOutcome::replaced,
           "a stronger candidate should replace the elite of the same cell");
    expect(archive.find_participant(make_id("alpha")) == nullptr, "the replaced elite should leave the archive");

    /* 同点は既存の elite を残す */
    expect(archive.insert(candidate("gamma", 1600.0, 0.3, 0.3)) == kadoka::league::InsertOutcome::rejected,
           "an equal rating should keep the existing elite");
    expect(archive.find_participant(make_id("gamma")) == nullptr, "a rejected candidate should not be in the archive");

    /* 弱い個体は既存の elite を超えられない */
    expect(archive.insert(candidate("delta", 1400.0, 0.3, 0.3)) == kadoka::league::InsertOutcome::rejected,
           "a weaker candidate should be rejected");
    expect(archive.find_elite({1, 1}) == nullptr, "a cell that received no candidate should stay empty");
    const auto* beta = archive.find_participant(make_id("beta"));
    expect(beta != nullptr && beta->rating == 1600.0, "the stronger elite should be kept in its cell");

    /* 別のセルの個体は競合せず、多様性として残る */
    expect(archive.insert(candidate("epsilon", 1000.0, 0.9, 0.1)) == kadoka::league::InsertOutcome::added,
           "a candidate in another cell should be kept even when weaker");
    expect(archive.occupied_cells() == 2, "two cells should be occupied");
    expect(archive.find_elite({1, 0}) != nullptr, "the second elite should be found by its cell");

    /* 同じ個体が同じセルで再評価された時は、rating が下がっても最新の評価で置き換える */
    expect(archive.insert(candidate("beta", 1550.0, 0.2, 0.2)) == kadoka::league::InsertOutcome::replaced,
           "a re-evaluation in the same cell should replace the elite");
    expect(archive.find_participant(make_id("beta"))->rating == 1550.0,
           "the latest rating of the same participant should be stored");

    /* 同じ個体の特徴が別のセルへ移ったら、旧セルは空になり、移動先のセルで競合する（移動先は空なので追加） */
    expect(archive.insert(candidate("beta", 1550.0, 0.9, 0.9)) == kadoka::league::InsertOutcome::added,
           "a moved participant should compete in the new cell");
    expect(archive.find_elite({0, 0}) == nullptr, "the old cell should be empty after the participant moved");
    expect(archive.find_participant(make_id("epsilon"))->rating == 1000.0,
           "the other cell should not be affected by the move");
    expect(archive.occupied_cells() == 2, "the move should keep one elite per cell");

    /* 移動先で負けた個体は、移動元のセルにも残らない */
    expect(archive.insert(candidate("zeta", 1300.0, 0.4, 0.4)) == kadoka::league::InsertOutcome::added,
           "a candidate should fill the empty cell");
    expect(archive.insert(candidate("zeta", 1300.0, 0.9, 0.9)) == kadoka::league::InsertOutcome::rejected,
           "the moved candidate should compete with the holder of the target cell");
    expect(archive.find_participant(make_id("zeta")) == nullptr, "a moved loser should not stay in its old cell");
    expect(archive.find_elite({0, 0}) == nullptr, "the old cell should be empty after the moved loser leaves");
    expect(archive.occupied_cells() == 2, "the occupied count should follow the elites");

    /* 全 elite はセル番号の順に並ぶ */
    const auto& elites = archive.elites();
    expect(elites.size() == 2, "the elite map should hold one entry per occupied cell");
    expect(elites.begin()->first == (kadoka::league::CellIndex{1, 0}), "elites should be ordered by cell index");

    /* 入力の拒否: ID が空、rating が非有限、descriptor が不正 */
    expect_invalid([&] { archive.insert(candidate("", 1500.0, 0.1, 0.1)); }, "an empty id must be rejected");
    expect_invalid([&] { archive.insert(candidate("eta", std::nan(""), 0.1, 0.1)); }, "NaN rating must be rejected");
    expect_invalid([&] { archive.insert(candidate("eta", 1500.0, 1.5, 0.1)); },
                   "out of range descriptor must be rejected");

    /* 拒否された入力は archive を変えない */
    expect(archive.occupied_cells() == 2 && archive.find_participant(make_id("eta")) == nullptr,
           "rejected input must not change the archive");
    return 0;
}
