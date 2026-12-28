/*
{
  "責務": "kadoka_tsumeru_yatsu_match: つめるやつの固定seed対局と、観測 JSON の境界を再現する（Issue #196）",
  "依存": ["kadoka_shogi_tsumeru_player", "kadoka_shogi_runtime"]
}
*/

#include "kadoka/movegen.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/tsumeru/tsumeru_player.hpp"
#include "kadoka/usi.hpp"

#include <charconv>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <iterator>
#include <optional>
#include <random>
#include <string>

namespace {

/*
{
  "責務": { "parse_count": "引数を 1 以上の整数として読む" },
  "引数": { "text": "引数の文字列" },
  "戻り値": { "value": "読めた値。読めない時は空" }
}
*/
std::optional<std::uint32_t> parse_count(const char* text) {
    std::uint32_t value = 0;
    const char* last = text + std::strlen(text);
    const auto [ptr, ec] = std::from_chars(text, last, value);
    if (ec != std::errc{} || ptr != last || value == 0) {
        return std::nullopt;
    }
    return value;
}

} /* namespace */

/*
{
  "責務": { "main": "observe なら標準入力の観測に応答し、それ以外は固定seedの自己対局を表示する" },
  "引数": {
    "argv": "observe、または [seed] [max_plies] [node_limit]（すべて1以上。既定は 1 200 20000）"
  },
  "処理": [
    "seed から決まる4手の開始局面を作る",
    "時間上限を外してノード上限だけで対局し、指し手と結果を表示する"
  ],
  "戻り値": { "code": "成功は0、非合法出力があれば1、引数の不正は2、観測の解析失敗は3" }
}
*/
int main(int argc, char** argv) {
    namespace shogi = kadoka::shogi;
    namespace tsumeru = kadoka::tsumeru;

    if (argc > 1 && std::string(argv[1]) == "observe") {
        const std::string json{std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>()};
        try {
            const tsumeru::TsumeruEngine engine;
            std::cout << tsumeru::respond_to_observation(engine, json, {}) << '\n';
        } catch (const std::exception& error) {
            std::cerr << "観測を処理できません: " << error.what() << '\n';
            return 3;
        }
        return 0;
    }

    std::uint32_t values[3] = {1, 200, 20000}; /* 既定の seed・手数上限・ノード上限 #196 */
    for (int index = 1; index < argc; ++index) {
        const auto value = parse_count(argv[index]);
        if (index > 3 || !value) {
            std::cerr << "usage: kadoka_tsumeru_yatsu_match [observe | seed max_plies node_limit]\n";
            return 2;
        }
        values[index - 1] = *value;
    }

    tsumeru::TsumeruPlayerOptions options;
    options.seed = values[0];
    options.limits.node_limit = values[2];
    options.limits.time_limit_ms.reset();
    tsumeru::TsumeruEngine black(options);
    tsumeru::TsumeruEngine white(options);

    std::mt19937_64 random(options.seed);
    shogi::Position start = shogi::Position::startpos();
    for (int ply = 0; ply < 4; ++ply) {
        const auto legal = shogi::generate_legal_moves(start);
        start = start.after_move(legal[random() % legal.size()]);
    }

    shogi::runtime::MatchLimits limits;
    limits.max_plies = values[1];
    const auto match = shogi::runtime::run_headless_match(black, white, start, limits);

    std::cout << "start sfen " << start.to_sfen() << "\nmoves";
    for (const auto& move : match.accepted_moves) {
        std::cout << ' ' << shogi::move_to_usi(move);
    }
    const auto illegal = match.black_illegal_outputs + match.white_illegal_outputs;
    std::cout << "\nplies=" << match.accepted_moves.size() << " reason=" << static_cast<int>(match.outcome.reason)
              << " illegal_outputs=" << illegal << '\n';
    return illegal == 0 ? 0 : 1;
}
