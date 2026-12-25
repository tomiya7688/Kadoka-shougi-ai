#include "kadoka/beam/beam_search.hpp"
#include "kadoka/beam/pure_beam_engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する],
//   戻り値: [なし]
// }
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": "SyntheticGame: 節番号で決まる固定の完全 b 分木を、Beam Search の境界として与える",
  "フィールド": {
    "branching": "各節の子の数 b",
    "height": "根から葉までの段数（この段の節は子を持たない）",
    "children_calls": "children を呼んだ回数",
    "probe_calls": "probe を呼んだ回数",
    "terminal_expansions": "終局の節に children を呼んだ回数（0であるべき）"
  },
  "補足": ["節 id の並びは b 進木の番号（根は0、子は id*b+1..id*b+b）", "終局の節は id が 7 の倍数で、子を持たない"]
}
*/
class SyntheticGame final : public kadoka::beam::BeamGame {
  public:
    SyntheticGame(std::size_t branching, int height) : branching_(branching), height_(height) {}

    // {
    //   責務: [children: 節の子を列挙する（葉と終局の節は子を持たない）],
    //   引数: [node: 節の id],
    //   戻り値: [children: 子の id の列],
    //   副作用: [呼び出し回数を数える],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::vector<kadoka::beam::NodeHandle> children(kadoka::beam::NodeHandle node) override {
        ++children_calls;
        if (is_terminal(node)) {
            ++terminal_expansions;
            return {};
        }
        if (level(node) >= height_) {
            return {};
        }
        std::vector<kadoka::beam::NodeHandle> out;
        for (std::size_t k = 1; k <= branching_; ++k) {
            out.push_back(node * branching_ + k);
        }
        return out;
    }

    // {
    //   責務: [probe: 節の終局の有無と手番側の値を返す],
    //   引数: [node: 節の id] [ply: 根からの手数（未使用）],
    //   戻り値: [probe: 終局の有無と値],
    //   副作用: [呼び出し回数を数える],
    //   エラー: [なし]
    // }
    [[nodiscard]] kadoka::beam::BeamProbe probe(kadoka::beam::NodeHandle node, int /*ply*/) override {
        ++probe_calls;
        if (is_terminal(node)) {
            return kadoka::beam::BeamProbe{true, node % 2 == 0 ? 500 : -500};
        }
        return kadoka::beam::BeamProbe{false, static_cast<int>((node * 2654435761ULL) % 201) - 100};
    }

    std::uint64_t children_calls = 0;
    std::uint64_t probe_calls = 0;
    std::uint64_t terminal_expansions = 0;

  private:
    // {
    //   責務: [is_terminal: 節が終局かを返す],
    //   引数: [node: 節の id],
    //   戻り値: [終局なら true],
    //   副作用: [なし],
    //   エラー: [根は終局にしない]
    // }
    [[nodiscard]] bool is_terminal(kadoka::beam::NodeHandle node) const {
        return node != 0 && node % 7 == 0;
    }

    // {
    //   責務: [level: 節の段（根は0）を返す],
    //   引数: [node: 節の id],
    //   戻り値: [段の番号],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] int level(kadoka::beam::NodeHandle node) const {
        std::size_t first = 0;
        std::size_t count = 1;
        int depth = 0;
        while (node >= first + count) {
            first += count;
            count *= branching_;
            ++depth;
        }
        return depth;
    }

    std::size_t branching_;
    int height_;
};

// {
//   責務: [EmptyGame: 根に合法手が無い境界を与える],
//   戻り値: [children は常に空]
// }
class EmptyGame final : public kadoka::beam::BeamGame {
  public:
    // {
    //   責務: [children: 子を持たない],
    //   戻り値: [空],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::vector<kadoka::beam::NodeHandle> children(kadoka::beam::NodeHandle) override {
        return {};
    }

    // {
    //   責務: [probe: 静的な0を返す],
    //   戻り値: [0の非終局],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] kadoka::beam::BeamProbe probe(kadoka::beam::NodeHandle, int) override {
        return {};
    }
};

// {
//   責務: [full_width: 全幅を表す幅（子の数より十分大きい）を返す],
//   戻り値: [幅]
// }
kadoka::beam::BeamConfig full_config(int depth) {
    kadoka::beam::BeamConfig config;
    config.width = 100000;
    config.max_depth = depth;
    config.node_limit = 100000000;
    return config;
}

// {
//   責務: [test_full_width_matches_reference: 全幅の Beam Search が参照 minimax と根手ごとに一致し、枝刈りの記録が無いことを確かめる],
//   処理: [1: 根手ごとに参照 negamax の値の符号を反転して比べる] [2: 最良の根手が参照の最大と一致するかを比べる] [3: approx と未展開数が0であることを確かめる]
// }
void test_full_width_matches_reference() {
    const int depth = 4;
    SyntheticGame game(3, depth);
    const kadoka::beam::BeamResult result =
        kadoka::beam::run_beam_search(game, full_config(depth), kadoka::beam::StopCheck{});
    expect(result.stop == kadoka::beam::BeamStopReason::Completed, "full width must complete");
    expect(result.roots.size() == 3, "root count must match the branching");

    SyntheticGame reference_game(3, depth);
    std::optional<std::size_t> best;
    int best_value = 0;
    for (std::size_t r = 0; r < result.roots.size(); ++r) {
        const kadoka::beam::BeamRootReport& report = result.roots[r];
        expect(report.complete, "every root must complete at full width");
        expect(!report.approx, "full width must not prune");
        expect(report.unexpanded == 0, "full width must have no unexpanded nodes");
        const int expected = -kadoka::beam::reference_negamax(reference_game, report.handle, 1, depth - 1);
        expect(report.value == expected, "full width value must equal the reference minimax");
        if (!best || report.value > best_value) {
            best = r;
            best_value = report.value;
        }
    }
    expect(result.best_index && *result.best_index == *best, "best root must be the reference maximum");
    expect(result.best_score == best_value, "best score must equal the best root value");
}

// {
//   責務: [test_max_depth_one: 深さ1では根手の値が子の静的評価の符号反転になることを確かめる（符号の単体試験）],
//   処理: [1: 根手ごとに probe の値の符号を反転した値と比べる] [2: 子を展開しないことを確かめる]
// }
void test_sign_convention() {
    SyntheticGame game(3, 2);
    const kadoka::beam::BeamResult result =
        kadoka::beam::run_beam_search(game, full_config(1), kadoka::beam::StopCheck{});
    SyntheticGame probes(3, 2);
    for (const kadoka::beam::BeamRootReport& report : result.roots) {
        expect(report.complete, "depth 1 root must complete");
        expect(report.value == -probes.probe(report.handle, 1).score,
               "depth 1 root value must be the negated score of the child");
    }
    expect(game.children_calls == 1, "depth 1 must expand only the root");
}

// {
//   責務: [test_terminal_priority: 終局の節は子を展開せず、終局の値をそのまま使うことを確かめる],
//   処理: [1: 全幅の探索の後で、終局の節に children が呼ばれていないことを確かめる]
// }
void test_terminal_priority() {
    SyntheticGame game(3, 5);
    (void)kadoka::beam::run_beam_search(game, full_config(5), kadoka::beam::StopCheck{});
    expect(game.terminal_expansions == 0, "terminal nodes must not be expanded");
}

// {
//   責務: [test_width_one_prunes: 幅1では枝刈りが起き、未展開数と近似の記録が立つことを確かめる],
//   処理: [1: 幅1で根手の approx が立つことを確かめる] [2: 未展開数が正であることを確かめる] [3: 全幅より評価回数が少ないことを確かめる]
// }
void test_width_one_prunes() {
    SyntheticGame full_game(3, 4);
    const kadoka::beam::BeamResult full =
        kadoka::beam::run_beam_search(full_game, full_config(4), kadoka::beam::StopCheck{});

    kadoka::beam::BeamConfig narrow = full_config(4);
    narrow.width = 1;
    SyntheticGame narrow_game(3, 4);
    const kadoka::beam::BeamResult result =
        kadoka::beam::run_beam_search(narrow_game, narrow, kadoka::beam::StopCheck{});
    expect(result.stop == kadoka::beam::BeamStopReason::Completed, "width 1 must complete");
    for (const kadoka::beam::BeamRootReport& report : result.roots) {
        expect(report.complete, "width 1 root must complete");
        expect(report.approx, "width 1 must mark the root as approximate");
        expect(report.unexpanded > 0, "width 1 must leave unexpanded nodes");
    }
    expect(result.nodes < full.nodes, "width 1 must use fewer evaluations than full width");
}

// {
//   責務: [test_node_limit: 評価回数の上限で止まり、完了した根手だけを比較に使うことを確かめる],
//   処理: [1: 上限1では完了する根手が無く、手が空になることを確かめる] [2: 1つ目の根手の必要回数だけなら1つ目だけ完了することを確かめる]
// }
void test_node_limit() {
    SyntheticGame full_game(3, 3);
    const kadoka::beam::BeamResult full =
        kadoka::beam::run_beam_search(full_game, full_config(3), kadoka::beam::StopCheck{});

    kadoka::beam::BeamConfig tiny = full_config(3);
    tiny.node_limit = 1;
    SyntheticGame tiny_game(3, 3);
    const kadoka::beam::BeamResult none = kadoka::beam::run_beam_search(tiny_game, tiny, kadoka::beam::StopCheck{});
    expect(none.stop == kadoka::beam::BeamStopReason::NodeLimit, "tiny limit must stop with NodeLimit");
    expect(!none.best_index.has_value(), "no complete root must give no best move");
    expect(none.nodes <= 1, "nodes must not exceed the limit");

    kadoka::beam::BeamConfig exact = full_config(3);
    exact.node_limit = full.roots[0].nodes;
    SyntheticGame exact_game(3, 3);
    const kadoka::beam::BeamResult first = kadoka::beam::run_beam_search(exact_game, exact, kadoka::beam::StopCheck{});
    expect(first.roots[0].complete, "the first root must complete with its own node count");
    expect(first.roots[0].value == full.roots[0].value, "the first root value must match the full run");
    expect(!first.roots[1].complete, "the second root must not complete within the limit");
    expect(first.best_index && *first.best_index == 0, "only the completed root may be the best");
    expect(first.stop == kadoka::beam::BeamStopReason::NodeLimit, "the stop reason must be NodeLimit");
}

// {
//   責務: [test_cancel: 中断要求で止まり、完了していない根手を使わないことを確かめる],
//   処理: [1: 最初から中断を要求すると評価せずに止まることを確かめる] [2: 途中から中断すると Cancelled になることを確かめる]
// }
void test_cancel() {
    SyntheticGame game(3, 4);
    const kadoka::beam::BeamResult immediate = kadoka::beam::run_beam_search(game, full_config(4), [] { return true; });
    expect(immediate.stop == kadoka::beam::BeamStopReason::Cancelled, "immediate cancel must stop with Cancelled");
    expect(immediate.nodes == 0 && !immediate.best_index.has_value(), "immediate cancel must not evaluate");

    SyntheticGame later_game(3, 4);
    int checks = 0;
    const kadoka::beam::BeamResult later = kadoka::beam::run_beam_search(later_game, full_config(4), [&checks] {
        ++checks;
        return checks > 20;
    });
    expect(later.stop == kadoka::beam::BeamStopReason::Cancelled, "late cancel must stop with Cancelled");
    expect(later.nodes <= 20, "late cancel must stop soon after the request");
}

// {
//   責務: [test_determinism: 同じ入力と上限なら、根手ごとの記録と合計が同じになることを確かめる],
//   処理: [1: 同じ幅と深さで2回走らせて記録を比べる]
// }
void test_determinism() {
    kadoka::beam::BeamConfig config = full_config(4);
    config.width = 2;
    SyntheticGame first_game(3, 4);
    SyntheticGame second_game(3, 4);
    const kadoka::beam::BeamResult first = kadoka::beam::run_beam_search(first_game, config, kadoka::beam::StopCheck{});
    const kadoka::beam::BeamResult second =
        kadoka::beam::run_beam_search(second_game, config, kadoka::beam::StopCheck{});
    expect(first.nodes == second.nodes && first.best_score == second.best_score &&
               first.best_index == second.best_index,
           "same input must give the same totals");
    expect(first.roots.size() == second.roots.size(), "same input must give the same root count");
    for (std::size_t i = 0; i < first.roots.size(); ++i) {
        expect(first.roots[i].value == second.roots[i].value && first.roots[i].nodes == second.roots[i].nodes &&
                   first.roots[i].unexpanded == second.roots[i].unexpanded,
               "same input must give the same root records");
    }
}

// {
//   責務: [test_invalid_and_empty: 不正な設定の拒否と、根に子が無い時の停止理由を確かめる],
//   処理: [1: 幅0と深さ0が例外になることを確かめる] [2: 子が無い根は NoMoves になることを確かめる]
// }
void test_invalid_and_empty() {
    bool rejected_width = false;
    bool rejected_depth = false;
    SyntheticGame game(2, 2);
    try {
        kadoka::beam::BeamConfig bad;
        bad.width = 0;
        (void)kadoka::beam::run_beam_search(game, bad, kadoka::beam::StopCheck{});
    } catch (const std::invalid_argument&) {
        rejected_width = true;
    }
    try {
        kadoka::beam::BeamConfig bad;
        bad.max_depth = 0;
        (void)kadoka::beam::run_beam_search(game, bad, kadoka::beam::StopCheck{});
    } catch (const std::invalid_argument&) {
        rejected_depth = true;
    }
    expect(rejected_width, "width 0 must be rejected");
    expect(rejected_depth, "max_depth 0 must be rejected");

    EmptyGame empty;
    const kadoka::beam::BeamResult none =
        kadoka::beam::run_beam_search(empty, full_config(3), kadoka::beam::StopCheck{});
    expect(none.stop == kadoka::beam::BeamStopReason::NoMoves, "no children must stop with NoMoves");
    expect(!none.best_index.has_value(), "no children must give no best move");
}

/*
{
  "責務": "find_move: 指定した移動元と移動先を持つ盤上の合法手を探す",
  "引数": {
    "position": "手を探す局面",
    "from_file": "移動元の筋",
    "from_rank": "移動元の段",
    "to_file": "移動先の筋",
    "to_rank": "移動先の段"
  },
  "戻り値": { "move": "見つかった合法手" },
  "処理": ["合法手を列挙する", "移動元と移動先が一致する盤上の手を返す"],
  "副作用": "なし",
  "エラー": "該当する合法手が無ければ std::runtime_error"
}
*/
kadoka::shogi::Move find_move(const kadoka::shogi::Position& position, std::uint8_t from_file, std::uint8_t from_rank,
                              std::uint8_t to_file, std::uint8_t to_rank) {
    for (const kadoka::shogi::Move& move : kadoka::shogi::generate_legal_moves(position)) {
        if (move.from && move.from->file == from_file && move.from->rank == from_rank && move.to.file == to_file &&
            move.to.rank == to_rank) {
            return move;
        }
    }
    throw std::runtime_error("expected legal move is missing");
}

/*
{
  "責務": "test_same_move_repetition_draw: 同一手の千日手（単一反復）が Core の千日手判定で引き分けとして根手の値に入ることを確かめる",
  "処理": [
    "黒に飛車を持たせ、玉を5i5h・5a5b・5h5i・5b5aと往復させて12局面の履歴を作る",
    "履歴つきでは白の玉が5aへ戻る手（4回目の出現）が値0で選ばれることを確かめる",
    "同じ局面を履歴なしで探すと値が負になることを確かめる（引き分けの効果の対照）"
  ],
  "副作用": "なし",
  "エラー": "検証が外れると std::runtime_error"
}
*/
void test_same_move_repetition_draw() {
    using kadoka::beam::PureBeamOptions;
    using kadoka::beam::PureBeamSearchEngine;
    using kadoka::shogi::Position;
    using kadoka::shogi::SearchHistoryView;
    using kadoka::shogi::SearchLimits;
    using kadoka::shogi::SearchRequest;
    using kadoka::shogi::SearchResult;

    // 黒（先手）は持ち駒に飛車を1枚持つ。玉の往復だけで局面が循環するので、4回目の出現は単一反復になる
    std::vector<Position> history{Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b R 1")};
    for (std::size_t step = 0; step < 11; ++step) {
        // 4手で1周する玉の往復（黒 5i5h、白 5a5b、黒 5h5i、白 5b5a）
        const std::size_t phase = step % 4;
        const std::uint8_t from_rank = phase == 0 ? 9 : phase == 1 ? 1 : phase == 2 ? 8 : 2;
        const std::uint8_t to_rank = phase == 0 ? 8 : phase == 1 ? 2 : phase == 2 ? 9 : 1;
        const kadoka::shogi::Move move = find_move(history.back(), 5, from_rank, 5, to_rank);
        history.push_back(history.back().after_move(move));
    }
    // 根は白番（玉は5b）。白の玉が5aへ戻ると、履歴の先頭から4回目の同一局面になる
    const kadoka::shogi::Move returning = find_move(history.back(), 5, 2, 5, 1);

    PureBeamOptions options;
    options.width = 16;
    options.max_depth = 1; // 根手の子を1段だけ評価し、子の値をそのまま根手の値にする
    PureBeamSearchEngine engine(options);
    SearchLimits limits;
    limits.node_limit = 1000;

    const SearchRequest with_history{history.back(), limits, SearchHistoryView{std::span<const Position>(history)}};
    const SearchResult repeated = engine.search(with_history);
    expect(repeated.best_move.from && repeated.best_move.from->file == 5 && repeated.best_move.from->rank == 2 &&
               repeated.best_move.to.file == 5 && repeated.best_move.to.rank == 1,
           "the 4th occurrence must be chosen as the repetition draw");
    expect(repeated.best_move.from == returning.from && repeated.best_move.to == returning.to,
           "the chosen move must be the returning king move");
    expect(repeated.score_cp == 0, "the repetition draw must score 0 for the root");

    // 対照: 履歴が根だけなら千日手は見つからず、黒の飛車の分だけ白の値は負になる
    const std::vector<Position> alone{history.back()};
    const SearchRequest without_history{history.back(), limits, SearchHistoryView{std::span<const Position>(alone)}};
    const SearchResult plain = engine.search(without_history);
    expect(plain.score_cp < 0, "without the history the root must score below the draw");
}

/*
{
  "責務": "test_continuous_check_perpetual: 連続王手の千日手で王手を続けた側（黒）が負けになり、その王手が選ばれないことを確かめる",
  "処理": [
    "黒は玉・飛車・金、白は玉・金の局面を作る（黒が金1枚分有利）",
    "黒の飛車 4i-5i、白の玉 5a-4a、黒の飛車 5i-4i、白の玉 4a-5a の4手1周を11手重ね、先頭が白番の12局面の履歴を作る",
    "根（黒番）で飛車 4i-5i の王手が4回目の出現になり、黒の負けとして扱われ選ばれないことを確かめる",
    "根の値が正（黒が有利）のままであることを確かめる"
  ],
  "副作用": "なし",
  "エラー": "検証が外れると std::runtime_error"
}
*/
void test_continuous_check_perpetual() {
    using kadoka::beam::PureBeamOptions;
    using kadoka::beam::PureBeamSearchEngine;
    using kadoka::shogi::Position;
    using kadoka::shogi::SearchHistoryView;
    using kadoka::shogi::SearchLimits;
    using kadoka::shogi::SearchRequest;
    using kadoka::shogi::SearchResult;

    // 黒（先手）は玉5i相当の9i・飛車4i・金1i、白（後手）は玉5a・金9a。黒は金1枚分有利
    const Position root = Position::from_sfen("g3k4/9/9/9/9/9/9/9/K4R2G b - 1");

    // 黒の王手（飛車 4i-5i と 5i-4i）と白の玉の退避（5a-4a と 4a-5a）を交互に指す。4手で1周する
    std::vector<Position> sequence{root};
    for (std::size_t step = 0; step < 12; ++step) {
        const Position last = sequence.back();
        const std::size_t phase = step % 4;
        const kadoka::shogi::Move move = phase == 0   ? find_move(last, 4, 9, 5, 9)
                                         : phase == 1 ? find_move(last, 5, 1, 4, 1)
                                         : phase == 2 ? find_move(last, 5, 9, 4, 9)
                                                      : find_move(last, 4, 1, 5, 1);
        sequence.push_back(last.after_move(move));
    }
    // 先頭の根を除いた12局面が履歴。末尾は根（黒番の4回目未満の出現）で、根の次の王手の局面は3回目までの出現になる
    const std::vector<Position> history(sequence.begin() + 1, sequence.end());
    const Position& latest = history.back();
    const kadoka::shogi::Move check = find_move(latest, 4, 9, 5, 9);

    PureBeamOptions options;
    options.width = 16;
    options.max_depth = 1; // 根手の子を1段だけ評価し、千日手の判定を子に直接かける
    PureBeamSearchEngine engine(options);
    SearchLimits limits;
    limits.node_limit = 1000;

    const SearchRequest with_history{latest, limits, SearchHistoryView{std::span<const Position>(history)}};
    const SearchResult result = engine.search(with_history);
    expect(result.best_move.from.has_value(), "the root must have a chosen move");
    expect(!(result.best_move.from == check.from && result.best_move.to == check.to),
           "the continuous checker must not choose the check that loses by perpetual");
    expect(result.score_cp > 0, "black must keep the material edge after avoiding the perpetual");
}

/*
{
  "責務": "ExplicitGame: 節ごとの子の列挙と評価を明示的に与える小さな木の境界（#474 の同点・候補順の試験用）",
  "フィールド": {
    "children_of": "節の id から子の id の列（順序を含む）への対応",
    "probes_of": "節の id から評価（終局の有無と手番側の値）への対応。無い節は非終局の0"
  },
  "補足": ["試験の木は手で計算できる大きさに限る"]
}
*/
class ExplicitGame final : public kadoka::beam::BeamGame {
  public:
    // {
    //   責務: [add_node: 節の子の列と評価を登録する],
    //   引数: [node: 節の id] [kids: 子の id の列] [probe: 節の評価],
    //   戻り値: [なし],
    //   副作用: [内部の対応表を書き換える],
    //   エラー: [なし]
    // }
    void add_node(kadoka::beam::NodeHandle node, std::vector<kadoka::beam::NodeHandle> kids,
                  kadoka::beam::BeamProbe probe) {
        children_of_[node] = std::move(kids);
        probes_of_[node] = probe;
    }

    // {
    //   責務: [children: 登録された子の列を返す（未登録の節は子を持たない）],
    //   引数: [node: 節の id],
    //   戻り値: [子の id の列],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::vector<kadoka::beam::NodeHandle> children(kadoka::beam::NodeHandle node) override {
        const auto found = children_of_.find(node);
        return found == children_of_.end() ? std::vector<kadoka::beam::NodeHandle>{} : found->second;
    }

    // {
    //   責務: [probe: 登録された評価を返す（未登録の節は非終局の0）],
    //   引数: [node: 節の id] [ply: 根からの手数（未使用）],
    //   戻り値: [評価],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] kadoka::beam::BeamProbe probe(kadoka::beam::NodeHandle node, int /*ply*/) override {
        const auto found = probes_of_.find(node);
        return found == probes_of_.end() ? kadoka::beam::BeamProbe{} : found->second;
    }

  private:
    std::map<kadoka::beam::NodeHandle, std::vector<kadoka::beam::NodeHandle>> children_of_;
    std::map<kadoka::beam::NodeHandle, kadoka::beam::BeamProbe> probes_of_;
};

// {
//   責務: [test_tie_and_candidate_order: 幅1の候補の並べ方と同点の扱い、根手の同点の扱いを手で計算した値と比べる（#474）],
//   処理: [1: 同点の子は生成順で先の子を残すことを、残した部分木の値で確かめる] [2: 親の手番側の値が大きい子を、後から生成されても残すことを確かめる]
//   [3: 根手の値が同点なら先の根手を選ぶことを確かめる],
//   引数: [なし],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [検証が外れると runtime_error]
// }
void test_tie_and_candidate_order() {
    kadoka::beam::BeamConfig config = full_config(3);
    config.width = 1;

    // 同点の試験: 根手1の子は2と3（評価が同点）。2を残せば、その部分木の値 -9 が根手の値になる
    ExplicitGame tie_game;
    tie_game.add_node(0, {1}, {});
    tie_game.add_node(1, {2, 3}, {false, 0});
    tie_game.add_node(2, {4}, {false, 0});
    tie_game.add_node(3, {5}, {false, 0});
    tie_game.add_node(4, {}, {false, 9});
    tie_game.add_node(5, {}, {false, 1});
    const kadoka::beam::BeamResult tie = kadoka::beam::run_beam_search(tie_game, config, kadoka::beam::StopCheck{});
    expect(tie.roots.size() == 1 && tie.roots[0].complete, "the tie tree must complete at its only root move");
    expect(tie.roots[0].value == -9, "a tie must keep the earlier generated child (2), giving -9");
    expect(tie.roots[0].unexpanded == 1 && tie.roots[0].approx, "the dropped tie child must be recorded as unexpanded");

    // 候補の並べ方の試験: 子2の親の手番側の値は0、子3の値は5。後から生成された子3を残し、その値 -1 が根手の値になる
    ExplicitGame order_game;
    order_game.add_node(0, {1}, {});
    order_game.add_node(1, {2, 3}, {false, 0});
    order_game.add_node(2, {4}, {false, 0});
    order_game.add_node(3, {5}, {false, -5});
    order_game.add_node(4, {}, {false, 9});
    order_game.add_node(5, {}, {false, 1});
    const kadoka::beam::BeamResult order = kadoka::beam::run_beam_search(order_game, config, kadoka::beam::StopCheck{});
    expect(order.roots.size() == 1 && order.roots[0].complete, "the order tree must complete at its only root move");
    expect(order.roots[0].value == -1, "width 1 must keep the child with the better parent-side value (3), giving -1");

    // 根手の同点の試験: 根手の値が同じなら、先の根手を選ぶ
    ExplicitGame root_tie_game;
    root_tie_game.add_node(0, {1, 2}, {});
    root_tie_game.add_node(1, {}, {false, -3});
    root_tie_game.add_node(2, {}, {false, -3});
    kadoka::beam::BeamConfig shallow = full_config(1);
    const kadoka::beam::BeamResult root_tie =
        kadoka::beam::run_beam_search(root_tie_game, shallow, kadoka::beam::StopCheck{});
    expect(root_tie.best_index && *root_tie.best_index == 0, "equal root values must choose the earlier root move");
    expect(root_tie.best_score == 3, "the equal root values must be the parent-side value 3");
}

} // namespace

// {
//   責務: [main: Beam Searchの純粋アルゴリズムの契約を検証する],
//   戻り値: [全検証成功時0、失敗時1],
//   処理: [1: 全幅と参照 minimax の一致を検証する] [2: 符号の約束を検証する] [3: 終局の優先を検証する] [4: 幅1の近似の記録を検証する]
//   [5: 評価回数の上限と中断を検証する] [6: 決定性と不正入力を検証する] [7: 同一手の千日手の引き分けを検証する] [8: 連続王手の千日手で王手側の負けを検証する]
//   [9: 候補の並べ方と同点の扱いを検証する],
//   引数: [なし]
// }
int main() {
    try {
        test_full_width_matches_reference();
        test_sign_convention();
        test_terminal_priority();
        test_width_one_prunes();
        test_node_limit();
        test_cancel();
        test_determinism();
        test_invalid_and_empty();
        test_same_move_repetition_draw();
        test_continuous_check_perpetual();
        test_tie_and_candidate_order();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    std::cout << "pure_beam_search_test: 11 passed\n";
    return 0;
}
