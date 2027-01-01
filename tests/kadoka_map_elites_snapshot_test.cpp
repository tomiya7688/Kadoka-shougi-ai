#include "kadoka/league/map_elites_snapshot.hpp"

#include <cstdint>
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
    "make_archive": "2軸（各2区間）に3個体を投入した archive を作る"
  },
  "戻り値": {
    "archive": "同じセルで rating の高い個体が残り、別のセルの個体が共存する archive"
  }
}
*/
kadoka::league::MapElitesArchive make_archive() {
    kadoka::league::MapElitesConfig config;
    config.axes = {{"aggressive_defensive", 2}, {"material_positional", 2}};
    kadoka::league::MapElitesArchive archive(std::move(config));
    archive.insert(kadoka::league::EliteCandidate{kadoka::best::ParticipantId{"alpha"}, 1500.0, {0.1, 0.1}});
    archive.insert(kadoka::league::EliteCandidate{kadoka::best::ParticipantId{"beta"}, 1499.0, {0.1, 0.2}});
    archive.insert(
        kadoka::league::EliteCandidate{kadoka::best::ParticipantId{"gamma"}, 1234.5678901234567, {1.0, 0.0}});
    return archive;
}

/*
{
  "責務": {
    "expect_invalid_text": "text の復元が invalid_argument で拒否されることを確認する"
  },
  "引数": {
    "text": "拒否されるべき text",
    "message": "失敗理由"
  },
  "エラー": {
    "runtime_error": "拒否されなかった時"
  }
}
*/
void expect_invalid_text(const std::string& text, const char* message) {
    try {
        kadoka::league::decode_map_elites_snapshot(text);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

} /* namespace */

/*
{
  "責務": {
    "main": "snapshot の往復、決定性、値の完全一致、形式違反の拒否を検証する"
  },
  "戻り値": {
    "exit_code": "全検証が成功した時 0"
  }
}
*/
int main() {
    const std::string header = "kadoka-map-elites-archive v1\n";
    const std::string axes = "axis aggressive_defensive 2\naxis material_positional 2\n";

    /* 往復: 復元後の elite が元と一致し、再書き出しの text も同じになる */
    const auto original = make_archive();
    const std::string text = kadoka::league::encode_map_elites_snapshot(original);
    const auto restored = kadoka::league::decode_map_elites_snapshot(text);
    expect(kadoka::league::encode_map_elites_snapshot(restored) == text, "re-encoding must give the same text");
    expect(restored.occupied_cells() == original.occupied_cells(), "the occupied count must survive the round trip");
    expect(restored.total_cells() == original.total_cells(), "the total cell count must survive the round trip");
    expect(restored.config().axes.size() == 2 && restored.config().axes[1].name == "material_positional",
           "the axis order and names must survive the round trip");

    for (const auto& item : original.elites()) {
        const auto* found = restored.find_elite(item.first);
        expect(found != nullptr, "every elite cell must be restored");
        expect(found->participant == item.second.participant, "the participant must be restored");
        expect(found->rating == item.second.rating, "the rating must be restored exactly");
        expect(found->descriptor == item.second.descriptor, "the descriptor must be restored exactly");
        expect(found->cell == item.first, "the cell must be recomputed from the descriptor");
    }

    /* 復元後も同じ規則で投入できる（同点は既存を残す） */
    auto resumed = kadoka::league::decode_map_elites_snapshot(text);
    expect(resumed.insert(kadoka::league::EliteCandidate{kadoka::best::ParticipantId{"delta"}, 1500.0, {0.2, 0.2}}) ==
               kadoka::league::InsertOutcome::rejected,
           "a restored archive must keep the tie rule");

    /* 空の archive も往復できる */
    kadoka::league::MapElitesConfig empty_config;
    empty_config.axes = {{"only", 3}};
    const kadoka::league::MapElitesArchive empty(std::move(empty_config));
    const std::string empty_text = kadoka::league::encode_map_elites_snapshot(empty);
    expect(empty_text == "kadoka-map-elites-archive v1\naxis only 3\nend\n", "the empty snapshot text must match v1");
    expect(kadoka::league::decode_map_elites_snapshot(empty_text).occupied_cells() == 0,
           "an empty snapshot must restore an empty archive");

    /* 書き出し側の拒否: 空白を含む個体ID */
    {
        kadoka::league::MapElitesConfig config;
        config.axes = {{"a", 2}};
        kadoka::league::MapElitesArchive bad(std::move(config));
        bad.insert(kadoka::league::EliteCandidate{kadoka::best::ParticipantId{"has space"}, 1.0, {0.5}});
        bool rejected = false;
        try {
            kadoka::league::encode_map_elites_snapshot(bad);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        expect(rejected, "a participant id with a space must not be written");
    }

    /* 形式違反の拒否 */
    expect_invalid_text("kadoka-map-elites-archive v2\naxis a 2\nend\n", "an unknown version must be rejected");
    expect_invalid_text("", "an empty text must be rejected");
    expect_invalid_text(header + axes, "a text without the end line must be rejected");
    expect_invalid_text(header + axes + "end", "an end line without a newline must be rejected");
    expect_invalid_text(header + axes + "end\nend\n", "a line after the end line must be rejected");
    expect_invalid_text(header + "axis a 0\nend\n", "zero bins must be rejected");
    expect_invalid_text(header + "axis a -1\nend\n", "negative bins must be rejected");
    expect_invalid_text(header + "axis a 2 extra\nend\n", "an axis line with extra values must be rejected");
    expect_invalid_text(header + "end\n", "a snapshot without axes must be rejected");
    expect_invalid_text(header + axes + "elite p 1500 0.1\nend\n", "too few descriptor values must be rejected");
    expect_invalid_text(header + axes + "elite p 1500 0.1 0.1 0.1\nend\n",
                        "too many descriptor values must be rejected");
    expect_invalid_text(header + axes + "elite p abc 0.1 0.1\nend\n", "a non-numeric rating must be rejected");
    expect_invalid_text(header + axes + "elite p 1500 1.5 0.1\nend\n", "an out of range descriptor must be rejected");
    expect_invalid_text(header + axes + "elite p nan 0.1 0.1\nend\n", "a NaN rating must be rejected");
    expect_invalid_text(header + axes + "elite p 1500 0.1 0.1\nelite q 1400 0.12 0.1\nend\n",
                        "two elites in the same cell must be rejected");
    expect_invalid_text(header + axes + "elite p 1500 0.1 0.1\nelite p 1400 1.0 0.0\nend\n",
                        "the same participant in two cells must be rejected");
    expect_invalid_text(header + axes + "cell 0 0\nend\n", "an unknown line kind must be rejected");
    return 0;
}
