#include "kadoka/alpha_beta/evaluation_terms.hpp"
#include "kadoka/expert_iteration/merry_bridge.hpp"
#include "kadoka/expert_iteration/replay.hpp"
#include "kadoka/expert_iteration/sample.hpp"
#include "kadoka/expert_iteration/student_net.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

// {
//   "責務": "タブ区切りの1行を列に分ける",
//   "引数": {"line": "1行", "sep": "区切り文字"},
//   "戻り値": "列の一覧"
// }
std::vector<std::string> split(const std::string& line, char sep) {
    std::vector<std::string> out;
    std::string cur;
    std::istringstream in(line);
    while (std::getline(in, cur, sep))
        out.push_back(cur);
    return out;
}

} // namespace

/*
{
  "責務": "usi_match の棋譜（TSV: 先手が a か、結果、手順）から、自分の手だけを学習サンプルにし、出所（AI Pool の相手）ごとの replay から取り出して応答形式で書く",
  "処理": [
    "1: 棋譜を1局ずつ読み、手順を盤に適用する",
    "2: 自分の手の直前の局面の特徴量・指した手の番号・自分側の結果を PoolGame にする",
    "3: ingest_pool_game でサンプルにし、出所 ai_pool:相手 の replay へ入れる",
    "4: replay から均等配分で取り出し、KADOKA_EXIT_RESPONSE_V1 のブロックとして標準出力へ書く"
  ],
  "引数": {
    "argv[1]": "棋譜の TSV のパス（- は標準入力）",
    "argv[2]": "自分の側（a または b）",
    "argv[3]": "相手の個体ID（出所の名前に使う）",
    "argv[4]": "自己リーグID",
    "argv[5]": "自分の個体ID",
    "argv[6]": "取り出す総件数",
    "argv[7]": "取り出しの種",
    "argv[8]": "出所ごとの replay の上限件数"
  },
  "戻り値": "終了コード（0 は成功、2 は引数の誤り）"
}
*/
int main(int argc, char** argv) {
    using namespace kadoka::expert_iteration;
    using kadoka::shogi::Color;
    using kadoka::shogi::Position;
    if (argc != 9 || (std::string(argv[2]) != "a" && std::string(argv[2]) != "b")) {
        std::cerr
            << "usage: kadoka_pool_ingest <tsv|-> <a|b> <opponent> <league> <participant> <total> <seed> <capacity>\n";
        return 2;
    }
    const std::string own_side = argv[2];
    const std::string opponent = argv[3];
    const std::string source = "ai_pool:" + opponent;

    std::ifstream file;
    std::istream* in = &std::cin;
    if (std::string(argv[1]) != "-") {
        file.open(argv[1]);
        if (!file) {
            std::cerr << "open failed: " << argv[1] << '\n';
            return 2;
        }
        in = &file;
    }

    ReplayBuffer buffer(std::stoul(argv[8]));
    // 駒割りだけの評価（価値目標の材料。Issue #313）
    const auto material_evaluator = kadoka::alpha_beta::make_evaluator_from_spec("material=1");
    std::size_t games = 0, steps = 0, bad = 0;
    std::string line;
    std::size_t game_no = 0;
    // 診断の集計（取り合いの回数、同じ局面の再出現、最終の駒割りが 500 cp 以上の局の数、手数の合計）
    std::size_t material_events = 0, repeated_plies = 0, decisive_material_games = 0, game_plies_total = 0;
    std::unordered_set<std::string> seen_positions;
    while (std::getline(*in, line)) {
        const std::vector<std::string> cols = split(line, '\t');
        if (cols.size() != 3) {
            ++bad;
            continue;
        }
        const bool a_is_black = cols[0] == "1";
        const std::string& result = cols[1];
        const bool own_is_black = (own_side == "a") == a_is_black;
        const bool own_won = (own_side == "a" && result == "a_win") || (own_side == "b" && result == "b_win");
        const bool own_lost = (own_side == "a" && result == "b_win") || (own_side == "b" && result == "a_win");
        if (!own_won && !own_lost && result != "draw") {
            ++bad;
            continue;
        }

        PoolGame game;
        game.opponent_id = opponent;
        game.league_id = argv[4];
        game.participant_id = argv[5];
        game.result_for_own = own_won ? 1.0 : (own_lost ? -1.0 : 0.0);

        Position position = Position::startpos();
        seen_positions.clear();
        seen_positions.insert(position.to_sfen());
        bool legal = true;
        std::size_t ply = 0;
        for (const std::string& token : split(cols[2], ' ')) {
            if (token.empty())
                continue;
            const auto move = kadoka::shogi::move_from_usi(position, token);
            if (!move) {
                legal = false;
                break;
            }
            const bool own_turn = (position.side_to_move() == Color::Black) == own_is_black;
            if (own_turn) {
                const int index = policy_index_of(position, move->to);
                if (index < 0) {
                    legal = false;
                    break;
                }
                PoolGameStep step;
                step.position_key = "g" + std::to_string(game_no) + ":" + std::to_string(ply);
                step.features = position_features(position);
                step.played_index = static_cast<std::uint32_t>(index);
                // 駒割りを自分の側の視点にして、tanh で -1 から 1 にする（尺度 2000 cp は仮の値 #313）
                const int material_cp = material_evaluator->evaluate(position);
                step.material_value = std::tanh(static_cast<double>(own_turn ? material_cp : -material_cp) / 2000.0);
                game.steps.push_back(std::move(step));
            }
            // 診断用: 駒割りの変化（取り合い）と、同じ局面の再出現を数える（Issue #313）
            const int before_cp =
                material_evaluator->evaluate(position) * (position.side_to_move() == Color::Black ? 1 : -1);
            if (!seen_positions.insert(position.to_sfen()).second)
                ++repeated_plies;
            position = position.after_move(*move);
            const int after_cp =
                material_evaluator->evaluate(position) * (position.side_to_move() == Color::Black ? 1 : -1);
            if (before_cp != after_cp)
                ++material_events;
            ++ply;
        }
        ++game_no;
        if (legal) {
            const int final_cp =
                material_evaluator->evaluate(position) * (position.side_to_move() == Color::Black ? 1 : -1);
            if (std::abs(final_cp) >= 500)
                ++decisive_material_games;
            game_plies_total += ply;
        }
        if (!legal) {
            ++bad;
            continue;
        }
        for (ExItSample& sample : ingest_pool_game(game)) {
            buffer.add(source, std::move(sample));
            ++steps;
        }
        ++games;
    }

    const std::vector<ExItSample> picked = buffer.sample_balanced(std::stoul(argv[6]), std::stoull(argv[7]));
    for (const ExItSample& sample : picked)
        std::cout << encode_teacher_response(sample);
    std::cerr << "games=" << games << " own_steps=" << steps << " bad=" << bad << " picked=" << picked.size()
              << " source=" << source << " material_events=" << material_events << " repeated_plies=" << repeated_plies
              << " decisive_material_games=" << decisive_material_games << " plies_total=" << game_plies_total << '\n';
    return 0;
}
