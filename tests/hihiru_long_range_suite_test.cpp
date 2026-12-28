#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>

/* {
  "責務": {"main": "ヒヒルの長距離課題集（Issue #402）の期待手が、Core で数えた全ての 1 手詰め手と一致することを確かめる"},
  "処理": ["TSV の各行の SFEN を読む", "合法手を 1 手進め、相手が王手かつ合法手なしの手を集める", "期待手の集合と比べ、違えば実際の手を出力する"],
  "引数": {"argc": "引数の数", "argv": "argv[1] は課題集の TSV のパス"},
  "戻り値": {"code": "全行が一致し 1 行以上あれば 0、それ以外は 1"}
} */
int main(int argc, char** argv) {
    using namespace kadoka::shogi;
    if (argc != 2) {
        std::cerr << "usage: hihiru_long_range_suite_test <suite.tsv>\n";
        return 1;
    }
    std::ifstream input(argv[1]);
    std::string line;
    int rows = 0;
    int failures = 0;
    while (std::getline(input, line)) {
        if (line.empty() || line.front() == '#') continue;
        std::istringstream fields(line);
        std::string id, category, sfen, expected_text;
        std::getline(fields, id, '\t');
        std::getline(fields, category, '\t');
        std::getline(fields, sfen, '\t');
        std::getline(fields, expected_text, '\t');
        std::istringstream words(expected_text);
        std::set<std::string> expected;
        for (std::string word; words >> word;) expected.insert(word);

        const Position position = Position::from_sfen(sfen);
        std::set<std::string> mates;
        for (const Move& move : generate_legal_moves(position)) {
            const Position next = position.after_move(move);
            if (is_in_check(next, next.side_to_move()) && generate_legal_moves(next).empty()) {
                mates.insert(move_to_usi(move));
            }
        }
        ++rows;
        if (expected.empty() || mates != expected || is_in_check(position, position.side_to_move())) {
            ++failures;
            std::cerr << id << ": mates =";
            for (const auto& mate : mates) std::cerr << ' ' << mate;
            std::cerr << '\n';
        }
    }
    return rows > 0 && failures == 0 ? 0 : 1;
}
