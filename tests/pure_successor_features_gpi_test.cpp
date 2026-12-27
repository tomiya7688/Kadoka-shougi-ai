#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/successor/sf_gpi_engine.hpp"
#include "kadoka/successor/sf_gpi_league.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::successor;

namespace {

/*
{
  "責務": { "same_move": "Move に等値比較が無いため、全フィールドを比べる" },
  "引数": { "lhs": "比較する一方の手", "rhs": "比較するもう一方の手" },
  "戻り値": { "same": "同じ手なら true" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "is_legal": "手が Core の合法手の列挙に含まれるかを返す" },
  "引数": { "position": "局面", "move": "確かめる手" },
  "戻り値": { "legal": "合法手なら true" }
}
*/
bool is_legal(const Position& position, const Move& move) {
    for (const Move& legal : generate_legal_moves(position)) {
        if (same_move(legal, move)) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "expected_capture": "capture_fixture で期待する、5g から 5e への飛車の取る手を作る" },
  "戻り値": { "move": "期待する手" }
}
*/
Move expected_capture() {
    return Move{Square{5, 7}, Square{5, 5}, PieceType::None, false};
}

/*
{
  "責務": { "feature_fixture": "駒得の試験で使う、黒の持ち駒が飛車 1 枚だけの局面を作る" },
  "戻り値": { "position": "黒番、黒の持ち駒は飛車 1 枚、玉のみの局面" }
}
*/
Position hand_rook_fixture() {
    return Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b R 1");
}

/*
{
  "責務": { "capture_fixture": "黒の飛車 5g が白の飛車 5e を取れる固定局面を作る" },
  "戻り値": { "position": "黒番。5g の黒飛で 5e の白飛を取るのが駒得として最大の局面" }
}
*/
Position capture_fixture() {
    return Position::from_sfen("4k4/9/9/9/4r4/9/4R4/9/4K4 b - 1");
}

/*
{
  "責務": { "check_fixture": "白番の白玉 5a が黒飛 5i の利きで王手されている固定局面を作る（#552 の王手特徴の試験用）" },
  "戻り値": { "position": "白番。白玉は王手されている" }
}
*/
Position check_fixture() {
    return Position::from_sfen("4k4/9/9/9/9/9/9/9/4R3K w - 1");
}

} // namespace

/*
{
  "責務": { "main": "特徴量・GPI の値・固定局面での選択・予算と中断の挙動を確かめる" },
  "処理": [
    "駒得は盤上と持ち駒の価値を根の手番から数える",
    "GPI は policy の max を取り、policy が空なら 0 を返す",
    "駒得が明らかな局面では、取る手を選ぶ",
    "同じ入力と同じ予算なら同じ結果になる",
    "node_limit・time_limit・中断は途中で止め、評価済みの合法手を返す",
    "王手特徴は相手玉が王手されているときだけ 1 にする（#552）",
    "アブレーションは policy を外すと値が変わり、GPI は各 policy の max に一致する（#552）",
    "node_limit = 0 は評価せず fallback の先頭手を返す"
  ],
  "戻り値": { "status": "全ての検査が通れば 0" }
}
*/
int main() {
    /*
    {
      "責務": "特徴量の駒得: 初期局面は 0、黒の持ち駒の飛車は根の手番側の +10"
    }
    */
    {
        const FeatureVector start = feature_vector(Position::startpos(), Color::Black);
        assert(start[0] == 0.0);
        assert(start[1] == 0.0);
        const FeatureVector hand = feature_vector(hand_rook_fixture(), Color::Black);
        assert(hand[0] == 10.0);
        const FeatureVector hand_white = feature_vector(hand_rook_fixture(), Color::White);
        assert(hand_white[0] == -10.0);
    }

    /*
    {
      "責務": "GPI は policy の max を取る。policy が空なら 0"
    }
    */
    {
        const PolicyMatrix zero{{{0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}}};
        const PolicyMatrix identity{{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}};
        const FeatureVector phi{2.0, 0.0, 0.0};
        SuccessorFeatureGpiConfig both{{zero, identity}, {1.0, 0.0, 0.0}};
        assert(gpi_value(both, phi) == 2.0);
        SuccessorFeatureGpiConfig only_zero{{zero}, {1.0, 0.0, 0.0}};
        assert(gpi_value(only_zero, phi) == 0.0);
        SuccessorFeatureGpiConfig none{{}, {1.0, 0.0, 0.0}};
        assert(gpi_value(none, phi) == 0.0);
    }

    /*
    {
      "責務": "固定局面: 駒得の大きい取る手を選ぶ。結果は合法手で、評価数は合法手数に一致する"
    }
    */
    {
        const Position position = capture_fixture();
        SuccessorFeatureGpiEngine engine;
        const SearchResult result = engine.search(position, SearchLimits{});
        assert(same_move(result.best_move, expected_capture()));
        assert(is_legal(position, result.best_move));
        assert(result.nodes == generate_legal_moves(position).size());
        assert(result.info == "pure_successor_features_gpi stop=complete evaluated=" +
                                  std::to_string(generate_legal_moves(position).size()));
        assert(engine.name() == "pure_successor_features_gpi");
    }

    /*
    {
      "責務": "決定性: 同じ局面と予算なら同じ手と同じ評価数を返す"
    }
    */
    {
        const Position position = Position::startpos();
        SuccessorFeatureGpiEngine first;
        SuccessorFeatureGpiEngine second;
        const SearchResult a = first.search(position, SearchLimits{});
        const SearchResult b = second.search(position, SearchLimits{});
        assert(same_move(a.best_move, b.best_move));
        assert(a.nodes == b.nodes);
        assert(is_legal(position, a.best_move));
    }

    /*
    {
      "責務": "node_limit = 1 は先頭の合法手だけを評価し、その手を返す"
    }
    */
    {
        const Position position = capture_fixture();
        SuccessorFeatureGpiEngine engine;
        SearchLimits limits;
        limits.node_limit = 1;
        const SearchResult result = engine.search(position, limits);
        assert(result.nodes == 1);
        assert(same_move(result.best_move, generate_legal_moves(position).front()));
        assert(result.info == "pure_successor_features_gpi stop=node_limit evaluated=1");
    }

    /*
    {
      "責務": "time_limit = 0 は評価せず、fallback の先頭の合法手を返す"
    }
    */
    {
        const Position position = capture_fixture();
        SuccessorFeatureGpiEngine engine;
        SearchLimits limits;
        limits.time_limit = std::chrono::milliseconds(0);
        const SearchResult result = engine.search(position, limits);
        assert(result.nodes == 0);
        assert(same_move(result.best_move, generate_legal_moves(position).front()));
        assert(result.info == "pure_successor_features_gpi stop=time_limit evaluated=0");
    }

    /*
    {
      "責務": "中断: 旗が立っていれば評価せず、clear_cancel の後は通常どおり探索する"
    }
    */
    {
        const Position position = capture_fixture();
        SuccessorFeatureGpiEngine engine;
        engine.request_cancel();
        assert(engine.cancel_requested());
        const SearchResult cancelled = engine.search(position, SearchLimits{});
        assert(cancelled.nodes == 0);
        assert(same_move(cancelled.best_move, generate_legal_moves(position).front()));
        engine.clear_cancel();
        assert(!engine.cancel_requested());
        const SearchResult resumed = engine.search(position, SearchLimits{});
        assert(same_move(resumed.best_move, expected_capture()));
    }

    /*
    {
      "責務": "履歴つき要求は履歴を使わず、局面の探索と同じ結果を返す"
    }
    */
    {
        const Position position = capture_fixture();
        SuccessorFeatureGpiEngine engine;
        const Position history[1] = {position};
        const SearchResult via_request = engine.search(
            SearchRequest{position, SearchLimits{}, SearchHistoryView{std::span<const Position>(history, 1)}});
        const SearchResult direct = engine.search(position, SearchLimits{});
        assert(same_move(via_request.best_move, direct.best_move));
        assert(via_request.nodes == direct.nodes);
    }

    /*
    {
      "責務": "王手特徴: 相手玉が王手されていれば φ1 は 1、されていなければ 0"
    }
    */
    {
        const FeatureVector checked = feature_vector(check_fixture(), Color::Black);
        assert(checked[1] == 1.0);
        const FeatureVector quiet = feature_vector(Position::startpos(), Color::Black);
        assert(quiet[1] == 0.0);
    }

    /*
    {
      "責務": "アブレーション: 2 つ目の policy を外すと値が変わり、GPI は各 policy の値の max に一致する（#552 の比較の最小単位）"
    }
    */
    {
        const PolicyMatrix identity{{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}};
        const PolicyMatrix boosted{{{2.0, 0.0, 0.0}, {0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}};
        const FeatureVector phi{3.0, 1.0, 0.5};
        const FeatureVector weights{1.0, 0.5, -0.5};
        SuccessorFeatureGpiConfig both{{identity, boosted}, weights};
        SuccessorFeatureGpiConfig only_identity{{identity}, weights};
        SuccessorFeatureGpiConfig only_boosted{{boosted}, weights};
        assert(gpi_value(only_identity, phi) == 3.25);
        assert(gpi_value(only_boosted, phi) == 5.75);
        assert(gpi_value(both, phi) == 5.75);
        assert(gpi_value(both, phi) == std::max(gpi_value(only_identity, phi), gpi_value(only_boosted, phi)));
    }

    /*
    {
      "責務": "fallback: node_limit = 0 は評価せず、先頭の合法手を返す（時間・node 切れの最小ケース）"
    }
    */
    {
        const Position position = capture_fixture();
        SuccessorFeatureGpiEngine engine;
        SearchLimits limits;
        limits.node_limit = 0;
        const SearchResult result = engine.search(position, limits);
        assert(result.nodes == 0);
        assert(same_move(result.best_move, generate_legal_moves(position).front()));
        assert(result.info == "pure_successor_features_gpi stop=node_limit evaluated=0");
    }

    /*
    {
      "責務": "リーグ: 2 個体を Registry に登録し、先後交換を含む総当たりを headless 対局させ、不正手 0 と先後交換を確かめる（#552 の先後交換対局の最小単位）"
    }
    */
    {
        SuccessorFeatureGpiConfig second_config;
        second_config.reward_weights = {1.0, 0.0, 0.0};
        SuccessorFeatureGpiEngine first;
        SuccessorFeatureGpiEngine second(second_config);
        const std::vector<GpiLeagueEntrant> entrants{
            {make_gpi_participant(), &first},
            {make_gpi_participant(second_config), &second},
        };
        assert(entrants.front().participant.id.value != entrants.back().participant.id.value);
        kadoka::shogi::runtime::MatchLimits limits;
        limits.black_search.node_limit = 6;
        limits.white_search.node_limit = 6;
        limits.max_plies = 12;
        const GpiLeagueRun run =
            run_gpi_league(entrants, kadoka::league::SchedulerOptions{}, limits, Position::startpos());
        assert(run.games.size() == 2);
        assert(run.registry_text.find("pure_successor_features_gpi") != std::string::npos);
        assert(run.games.front().black_id != run.games.back().black_id);
        for (const GpiLeagueGameLog& game : run.games) {
            assert(game.black_illegal == 0 && game.white_illegal == 0);
            assert(game.plies > 0);
        }
        bool threw = false;
        try {
            (void)run_gpi_league({entrants.front()}, {}, limits, Position::startpos());
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        assert(threw);
    }

    /*
    {
      "責務": "設定 hash: 同じ行列・重みは同じ個体 ID、1.0 と 1.0000001 のような小数第 6 位より細かい差は別の ID になる（config_summary の hexfloat 化の確認）"
    }
    */
    {
        SuccessorFeatureGpiConfig same_a;
        SuccessorFeatureGpiConfig same_b;
        assert(make_gpi_participant(same_a).search_config_hash == make_gpi_participant(same_b).search_config_hash);
        assert(make_gpi_participant(same_a).id.value == make_gpi_participant(same_b).id.value);
        SuccessorFeatureGpiConfig fine;
        fine.policies.front()[0][0] = 1.0000001;
        assert(make_gpi_participant(same_a).search_config_hash != make_gpi_participant(fine).search_config_hash);
        assert(make_gpi_participant(same_a).id.value != make_gpi_participant(fine).id.value);
        SuccessorFeatureGpiConfig weight_fine;
        weight_fine.reward_weights[0] = 1.0000001;
        assert(make_gpi_participant(same_a).search_config_hash != make_gpi_participant(weight_fine).search_config_hash);
    }

    return 0;
}
