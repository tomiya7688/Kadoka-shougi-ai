#include "kadoka/movegen.hpp"
#include "kadoka/music/research.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {

using namespace kadoka::music;
using kadoka::shogi::Position;

// { "責務": { "check": "条件が偽ならテストを失敗させる" }, "引数": ["condition: 条件", "message: 理由"] }
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// { "責務": { "make_game": "既定の設定で対局を作る" }, "引数": ["start: 開始局面"], "戻り値": ["MusicGame"] }
MusicGame make_game(const Position& start) {
    return MusicGame(start, first_sonifier_preset(), EvaluatorConfig{});
}

// { "責務": { "test_adapter": "合法手・取消・非合法手の拒否・先後・差分状態の一致を検証する" } }
void test_adapter() {
    auto game = make_game(Position::startpos());
    const auto first = search_music_move(game, SearchConfig{});
    check(first.move.has_value() && first.candidates.size() == 30, "初期局面の候補は30");
    check(game.notes().empty(), "探索は対局を変えない");
    int best = 0;
    for (const auto& candidate : first.candidates)
        best = std::max(best, candidate.score);
    check(first.score == best, "最大の点を選ぶ");
    check(!game.play(kadoka::shogi::Move{std::nullopt, {5, 5}, kadoka::shogi::PieceType::Pawn, false}),
          "非合法手は拒否");
    check(game.play(*first.move), "合法手は進む");
    const auto white = search_music_move(game, SearchConfig{});
    check(white.move && game.play(*white.move), "後手も選べる");
    check(game.notes()[0].ply == 1 && game.notes()[1].ply == 2, "手数は連番");
    check(game.state().score().total == evaluate_notes(game.notes(), EvaluatorConfig{}).total, "差分と全計算が一致");
}

// { "責務": { "test_search": "多手探索の決定性・予算・取消・評価器の差し替え・制約を検証する" } }
void test_search() {
    const auto game = make_game(Position::startpos());
    SearchConfig config;
    config.depth = 2;
    config.width = 3;
    config.seed = 7;
    const auto a = search_music_move(game, config);
    check(trace_to_json(a) == trace_to_json(search_music_move(game, config)), "同じ seed は同じ結果");
    check(a.candidates.front().lines == 3 && a.stop == StopReason::Completed, "width が応手数を制限する");
    config.node_budget = 6;
    const auto limited = search_music_move(game, config);
    check(limited.stop == StopReason::NodeBudget && limited.move && limited.nodes <= 6, "節点の上限");
    config.node_budget = 0;
    config.cancelled = [] { return true; };
    const auto cancelled = search_music_move(game, config);
    check(cancelled.stop == StopReason::Cancelled && !cancelled.move, "取消");
    SearchConfig swapped;
    swapped.scorer = [](std::span<const MusicNote> notes) { return notes.back().pitch; };
    swapped.degeneracy_penalty = 0;
    const auto high = search_music_move(game, swapped);
    for (const auto& candidate : high.candidates)
        check(candidate.score <= high.score, "差し替えた評価器で選ぶ");
    SearchConfig near;
    near.mode = GuardMode::NearEqual;
    bool rejected = false;
    try {
        (void)search_music_move(game, near);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "評価が無い NearEqual は拒否");
}

// { "責務": { "test_terminal_and_survival": "終局では選ばず、即詰みを許す手を除くことを検証する" } }
void test_terminal_and_survival() {
    // 後手玉が詰んでいる局面
    const auto mated = make_game(Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1"));
    check(mated.end() == GameEnd::Checkmate, "詰み");
    const auto none = search_music_move(mated, SearchConfig{});
    check(!none.move && none.stop == StopReason::Terminal, "終局では選ばない");
    // 後手の金打ち（5八）を放置すると詰む局面（先手番）
    const auto threatened = make_game(Position::from_sfen("4k4/9/9/9/9/9/P3p4/9/3LKL3 b g 1"));
    SearchConfig survival;
    survival.mode = GuardMode::WithSurvival;
    const auto result = search_music_move(threatened, survival);
    check(result.move.has_value(), "制約下でも手を選ぶ");
    bool excluded = false;
    for (const auto& candidate : result.candidates)
        excluded = excluded || !candidate.allowed;
    check(excluded, "即詰みを許す手を除く");
}

// { "責務": { "test_research": "自己対局・集計・抜け穴検査・Pareto・登録・WAV を検証する" } }
void test_research() {
    const auto record = run_self_play(Position::startpos(), SearchConfig{}, 12);
    check(record.moves.size() == 12 && record.positions.size() == 13, "12手指す");
    const std::vector<GameRecord> games{record, record};
    const auto summary = summarize_games(games);
    check(summary.games == 2 && summary.mean_plies == 12 && summary.unique_positions <= 13, "集計");
    std::vector<MusicNote> same(8, MusicNote{1, 0, 240, 60, 80});
    check(assess_reward_hacking(same).suspicious, "同音の反復を疑う");
    const std::vector<ParetoPoint> points{{1, 3}, {3, 1}, {1, 1}};
    check(pareto_front(points) == std::vector<std::size_t>({0, 1}), "Pareto");
    check(pure_music_entries().size() == 5, "Pure 登録");
    const std::vector<MusicNote> one{MusicNote{1, 0, 480, 69, 80}};
    const auto wav = encode_wav(one);
    check(wav && wav->size() == 44 + 2 * 11025 && (*wav)[0] == 'R', "0.5秒の WAV");
    check(!encode_wav(one, 0) && !encode_wav(std::vector<MusicNote>{MusicNote{1, 0, 1LL << 40, 69, 80}}),
          "範囲外は拒否");
}

} // namespace

// { "責務": { "main": "全試験を実行する" }, "戻り値": ["0: 成功、1: 失敗"] }
int main() {
    try {
        test_adapter();
        test_search();
        test_terminal_and_survival();
        test_research();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
