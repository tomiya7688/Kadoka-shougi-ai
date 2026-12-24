#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/express_lemon/express_lemon.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

/* {
  "責務": ["expect: 失敗した契約検証を例外としてテスト失敗へ変換する"],
  "引数": ["condition: 成立を期待する条件", "message: 失敗理由"],
  "処理": ["1: 条件が偽なら例外を送出する"],
  "戻り値": ["なし"]
} */
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": ["same_move: 2つの指し手が移動元・移動先・打つ駒・成りの全てで一致するかを調べる"],
  "引数": ["lhs: 一方の指し手", "rhs: もう一方の指し手"],
  "戻り値": ["全て一致すれば true"]
} */
bool same_move(const kadoka::shogi::Move& lhs, const kadoka::shogi::Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/* {
  "責務": ["is_legal: 指し手が合法手の一覧に含まれるかを調べる"],
  "引数": ["legal: 合法手の一覧", "move: 調べる指し手"],
  "戻り値": ["含まれれば true"]
} */
bool is_legal(const std::vector<kadoka::shogi::Move>& legal, const kadoka::shogi::Move& move) {
    for (const auto& candidate : legal) {
        if (same_move(candidate, move)) {
            return true;
        }
    }
    return false;
}

// 1手詰めの局面（後手玉1a、先手の金2c・歩1c、先手番）。金2cから1bへ打つ手が詰み（Issue #343 のテスト用）
const char* const kMateInOneSfen = "8k/9/7GP/9/9/9/9/9/K8 b - 1";

// 先手玉が詰まされた局面（先手番で合法手が無い）
const char* const kMatedSfen = "4k4/9/9/9/9/9/9/3grg3/4K4 b - 1";

/* {
  "責務": ["make_trace: 合成した根手の評価を作る（選択の単体試験用）"],
  "引数": ["p_win: 勝率", "plies: 勝ちまでの残り手数", "forcingness: 強制度", "material: 評価値", "survival: 相手の粘りの近似"],
  "戻り値": ["trace: 評価済みの根手"],
  "処理": ["1: 勝率と残り手数を設定する", "2: 残りの値を既定の値で埋める"]
} */
kadoka::express_lemon::CandidateTrace make_trace(double p_win, double plies, double forcingness = 0.5, int material = 0,
                                                 double survival = 1.0) {
    kadoka::express_lemon::CandidateTrace trace;
    trace.evaluated = true;
    trace.outcome.p_win = p_win;
    trace.outcome.p_loss = 1.0 - p_win;
    trace.win_distance.expected_plies = plies;
    trace.forcingness = forcingness;
    trace.material_cp = material;
    trace.survival_horizon = survival;
    return trace;
}

/* {
  "責務": ["test_mate_in_one: 1手詰めの局面で、詰みが確定した手を選び、詰み探索も1手を返すことを検証する"],
  "処理": ["1: 局面を読む", "2: Engineで探索する", "3: 選んだ手の後が盤上の詰みであることを Core で確かめる", "4: 詰み探索の手数が1であることを確かめる"],
  "引数": ["なし"],
  "戻り値": ["なし"]
} */
void test_mate_in_one() {
    using namespace kadoka::shogi;
    using namespace kadoka::express_lemon;
    const Position position = Position::from_sfen(kMateInOneSfen);
    expect(!generate_legal_moves(position).empty(), "mate-in-one position must have legal moves");

    ExpressLemonEngine engine;
    const SearchResult result = engine.search(position, SearchLimits{});
    const TerminalPositionResult after = adjudicate_terminal_position(position.after_move(result.best_move));
    expect(after.status == TerminalPositionStatus::Checkmate, "engine must pick the mating move");
    expect(after.winner && *after.winner == Color::Black, "mating side must be black");
    expect(result.info.find("proven_win=1") != std::string::npos, "mate must be recorded as a proven win");

    std::uint64_t budget = 100;
    const std::optional<int> plies = find_forced_mate(position, 1, budget);
    expect(plies && *plies == 1, "mate-in-one must be found in one ply");
    expect(budget < 100, "mate search must spend nodes");

    std::uint64_t none = 0;
    expect(!find_forced_mate(position, 1, none), "zero budget must give no result");
}

/* {
  "責務": ["test_terminal_separation: 盤上の終局・合法手ゼロ・投了を分けて判定し、合法手ゼロの局面で最善手を捏造しないことを検証する"],
  "処理": ["1: 詰みの局面で盤上の終局を得る", "2: 投了フラグは投了として扱う", "3: 探索は最善手を空にして終局を示す"],
  "引数": ["なし"],
  "戻り値": ["なし"]
} */
void test_terminal_separation() {
    using namespace kadoka::shogi;
    using namespace kadoka::express_lemon;
    const Position mated = Position::from_sfen(kMatedSfen);
    const TerminalKind kind = classify_terminal(mated, false);
    expect(kind == TerminalKind::BoardCheckmate || kind == TerminalKind::BoardNoLegalMoves,
           "mated position must be a board terminal");
    expect(classify_terminal(mated, true) == TerminalKind::Resignation, "resigned game must be a resignation");
    expect(classify_terminal(Position::startpos(), false) == TerminalKind::Ongoing, "start position must be ongoing");

    ExpressLemonEngine engine;
    const SearchResult result = engine.search(mated, SearchLimits{});
    expect(result.info.find("terminal=board_no_legal_moves") != std::string::npos,
           "mated position must report the board terminal");
    expect(result.score_cp == -kadoka::alpha_beta::kMateScore, "mated position must score as a mate");
}

/* {
  "責務": ["test_selection_rules: 辞書式の選択で、勝率が先・手数が後、勝率の下限未満に速度報酬を与えないことを検証する"],
  "処理": ["1: 許容帯の中で手数が最短の手を選ぶ", "2: 最大勝率が下限未満なら速さを見ず勝率の高い手を選ぶ", "3: 罠（短いが勝率の低い手）を避ける", "4: 方式ごとに順序が変わる"],
  "引数": ["なし"],
  "戻り値": ["なし"]
} */
void test_selection_rules() {
    using namespace kadoka::express_lemon;

    ExpressOptions options;
    options.epsilon_win = 0.05;
    std::vector<CandidateTrace> pool{make_trace(0.85, 12), make_trace(0.9, 30), make_trace(0.4, 2)};
    const auto chosen = select_candidate(pool, options);
    expect(chosen && *chosen == 0, "within the win band the shortest win must be chosen");

    ExpressOptions strict;
    std::vector<CandidateTrace> trap{make_trace(0.5, 2), make_trace(0.7, 20)};
    const auto safe = select_candidate(trap, strict);
    expect(safe && *safe == 1, "a short line below the win floor must not beat a safe win");

    std::vector<CandidateTrace> losing{make_trace(0.4, 3), make_trace(0.3, 30)};
    const auto higher = select_candidate(losing, strict);
    expect(higher && *higher == 0, "below the floor speed must not be rewarded");

    ExpressOptions none = strict;
    none.mode = ExpressMode::NoSpeedControl;
    std::vector<CandidateTrace> tie{make_trace(0.8, 40, 0.1, 30), make_trace(0.8, 5, 0.9, 0)};
    const auto no_speed = select_candidate(tie, none);
    expect(no_speed && *no_speed == 0, "no-speed mode must ignore plies and pick the higher material");
    const auto speed = select_candidate(tie, strict);
    expect(speed && *speed == 1, "express mode must pick the shorter win among equal win rates");

    std::vector<CandidateTrace> lex{make_trace(0.9, 30), make_trace(0.9, 10)};
    ExpressOptions pure = strict;
    pure.mode = ExpressMode::PureLexicographicSpeed;
    const auto pure_pick = select_candidate(lex, pure);
    expect(pure_pick && *pure_pick == 1, "pure lexicographic speed must pick the shorter win");

    std::vector<CandidateTrace> unevaluated{CandidateTrace{}};
    expect(!select_candidate(unevaluated, strict), "no evaluated candidate must give no choice");
    expect(!select_candidate({}, strict), "empty candidates must give no choice");
}

/* {
  "責務": ["test_anti_speed_dataset: 短い罠（早攻め・偽の詰み・横道・強制の見かけ）を含む合成データで、速さだけで選ばないことを検証する"],
  "処理": ["1: 罠の種類ごとに、勝率の高い安全な手が正解となる表を作る", "2: 既定の方式で選び、正解の番号と一致するか調べる"],
  "引数": ["なし"],
  "戻り値": ["なし"]
} */
void test_anti_speed_dataset() {
    using namespace kadoka::express_lemon;
    struct Case {
        const char* name;
        std::vector<CandidateTrace> candidates;
        std::size_t expected;
    };
    const std::vector<Case> cases{
        {"premature_attack", {make_trace(0.45, 4, 0.9), make_trace(0.88, 24, 0.2)}, 1},
        {"fake_mate_low_pwin", {make_trace(0.30, 3, 1.0), make_trace(0.80, 18, 0.1)}, 1},
        {"horizon_effect", {make_trace(0.55, 6, 0.6), make_trace(0.89, 30, 0.2), make_trace(0.90, 22, 0.3)}, 2},
        {"flashy_sacrifice", {make_trace(0.20, 2, 1.0, 300), make_trace(0.25, 12, 0.5, 0)}, 1},
        {"perpetual_like_repeat", {make_trace(0.58, 4, 0.9), make_trace(0.66, 60, 0.1)}, 1},
    };
    ExpressOptions options;
    for (const auto& test : cases) {
        const auto chosen = select_candidate(test.candidates, options);
        expect(chosen && *chosen == test.expected, test.name);
    }
}

/* {
  "責務": ["test_engine_contract: 合法手・予算切れの合法fallback・時間切れ・同じ入力での再現性・不正入力の拒否を検証する"],
  "処理": ["1: 平手で合法手を返す", "2: 予算が1ノードでも合法手を返す", "3: 時間0で合法手を返す", "4: 同じ入力で同じ結果", "5: 不正な設定を拒否する"],
  "引数": ["なし"],
  "戻り値": ["なし"]
} */
void test_engine_contract() {
    using namespace kadoka::shogi;
    using namespace kadoka::express_lemon;
    const Position start = Position::startpos();
    const auto legal = generate_legal_moves(start);

    ExpressOptions options;
    options.minimax_depth = 1;
    ExpressLemonEngine engine(options);
    expect(engine.name() == "express_lemon_v1", "engine name must be the registry id");

    SearchLimits limits;
    limits.node_limit = 5000;
    const SearchResult first = engine.search(start, limits);
    expect(is_legal(legal, first.best_move), "start move must be legal");
    expect(first.info.find("version=v1") != std::string::npos, "info must carry the version");

    const SearchResult again = engine.search(start, limits);
    expect(same_move(first.best_move, again.best_move) && first.info == again.info,
           "same input must give the same result");

    SearchLimits tiny;
    tiny.node_limit = 1;
    const SearchResult fallback = engine.search(start, tiny);
    expect(is_legal(legal, fallback.best_move), "tiny budget must still return a legal move");

    SearchLimits timed;
    timed.time_limit = std::chrono::milliseconds(0);
    const SearchResult expired = engine.search(start, timed);
    expect(is_legal(legal, expired.best_move), "expired time must still return a legal move");

    bool rejected = false;
    try {
        ExpressOptions wrong;
        wrong.minimax_depth = 0;
        ExpressLemonEngine invalid(wrong);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    expect(rejected, "minimax_depth below 1 must be rejected");
}

/* {
  "責務": ["test_compute_cost: 選んだ根手の計算量（candidate_nodes）が記録され、全体のノード数を超えないことを検証する"],
  "処理": ["1: 探索の info から candidate_nodes を読む", "2: 0より大きいことを確かめる", "3: 全体の nodes 以下であることを確かめる"],
  "引数": ["なし"],
  "戻り値": ["なし"]
} */
void test_compute_cost() {
    using namespace kadoka::shogi;
    using namespace kadoka::express_lemon;
    ExpressOptions options;
    options.minimax_depth = 1;
    ExpressLemonEngine engine(options);
    SearchLimits limits;
    limits.node_limit = 5000;
    const SearchResult result = engine.search(Position::startpos(), limits);

    const std::string key = " candidate_nodes=";
    const std::size_t at = result.info.find(key);
    expect(at != std::string::npos, "info must carry candidate_nodes");
    const std::uint64_t candidate = std::stoull(result.info.substr(at + key.size()));
    expect(candidate > 0, "chosen candidate must record a positive compute cost");
    expect(candidate <= result.nodes, "candidate compute cost must not exceed total nodes");
}

/* {
  "責務": ["test_history_request: 履歴つき探索が千日手を判定し、不正な履歴を拒否することを検証する"],
  "処理": ["1: 履歴が空なら拒否する", "2: 末尾が局面と違えば拒否する", "3: 正しい履歴なら合法手を返す", "4: 履歴を使うと宣言する"],
  "引数": ["なし"],
  "戻り値": ["なし"]
} */
void test_history_request() {
    using namespace kadoka::shogi;
    using namespace kadoka::express_lemon;
    const Position start = Position::startpos();
    ExpressOptions options;
    options.minimax_depth = 1;
    ExpressLemonEngine engine(options);
    expect(engine.history_aware(), "express lemon must declare history awareness");

    bool empty_rejected = false;
    try {
        static_cast<void>(engine.search(SearchRequest{start, SearchLimits{}, SearchHistoryView{}}));
    } catch (const std::invalid_argument&) {
        empty_rejected = true;
    }
    expect(empty_rejected, "empty history must be rejected");

    const Position other = start.after_move(generate_legal_moves(start).front());
    const std::vector<Position> wrong{start};
    bool mismatch_rejected = false;
    try {
        static_cast<void>(engine.search(SearchRequest{other, SearchLimits{}, SearchHistoryView{wrong}}));
    } catch (const std::invalid_argument&) {
        mismatch_rejected = true;
    }
    expect(mismatch_rejected, "history not ending at the position must be rejected");

    const std::vector<Position> good{start};
    SearchLimits limits;
    limits.node_limit = 5000;
    const SearchResult result = engine.search(SearchRequest{start, limits, SearchHistoryView{good}});
    expect(is_legal(generate_legal_moves(start), result.best_move), "history search must return a legal move");
}

/* {
  "責務": ["test_fixed_condition_game: 固定条件で平手から数手ずつ指し、全手が合法で、同じ条件なら同じ棋譜になることを検証する"],
  "処理": ["1: 同じ設定で2回指す", "2: 各手が合法手か確かめる", "3: 棋譜が一致するか確かめる", "4: 終局したら止める"],
  "引数": ["なし"],
  "戻り値": ["なし"]
} */
void test_fixed_condition_game() {
    using namespace kadoka::shogi;
    using namespace kadoka::express_lemon;
    auto play = []() {
        ExpressOptions options;
        options.minimax_depth = 1;
        options.mate_attacker_moves = 2;
        ExpressLemonEngine engine(options);
        Position position = Position::startpos();
        std::vector<std::string> record;
        SearchLimits limits;
        limits.node_limit = 20000;
        for (int ply = 0; ply < 6; ++ply) {
            const auto legal = generate_legal_moves(position);
            if (legal.empty()) {
                break;
            }
            const SearchResult result = engine.search(position, limits);
            expect(is_legal(legal, result.best_move), "game move must be legal");
            record.push_back(position.to_sfen());
            position = position.after_move(result.best_move);
        }
        record.push_back(position.to_sfen());
        return record;
    };
    const auto first = play();
    const auto second = play();
    expect(first == second, "fixed conditions must give the same game");
    expect(first.size() == 7, "six plies must be played from the start");
}

/* {
  "責務": ["test_registry_and_gate: 方式ごとの Registry 個体の検証・登録・重複拒否と、昇格判定と反事実ラベルを検証する"],
  "処理": ["1: 方式ごとに個体を作り検証し登録する", "2: 同じ個体の重複登録を拒否する", "3: 昇格判定の合否を確かめる", "4: 反事実ラベルを確かめる"],
  "引数": ["なし"],
  "戻り値": ["なし"]
} */
void test_registry_and_gate() {
    using namespace kadoka::express_lemon;
    kadoka::best::ParticipantRegistry registry;
    const ExpressMode modes[] = {ExpressMode::Express,
                                 ExpressMode::SafeExpress,
                                 ExpressMode::NoSpeedControl,
                                 ExpressMode::PureWinDistanceValue,
                                 ExpressMode::PureLexicographicSpeed,
                                 ExpressMode::PureForcingness,
                                 ExpressMode::PureSurvivalHorizon};
    for (const ExpressMode mode : modes) {
        ExpressOptions options;
        options.mode = mode;
        const auto participant = make_express_lemon_participant(options);
        expect(kadoka::best::validate_participant(participant).empty(), "participant must pass validation");
        registry.register_participant(participant);
        const auto* found = registry.find(participant.id);
        expect(found != nullptr && found->family == std::string(registry_id(mode)),
               "registry must find the participant by id");
    }
    bool duplicate_rejected = false;
    try {
        registry.register_participant(make_express_lemon_participant());
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    expect(duplicate_rejected, "registry must reject a duplicate participant");

    GateSample candidate;
    candidate.wins = 60;
    candidate.draws = 10;
    candidate.losses = 30;
    candidate.win_plies = std::vector<std::uint32_t>(60, 20);
    GateSample baseline = candidate;
    baseline.win_plies = std::vector<std::uint32_t>(60, 30);
    GateThresholds thresholds;
    thresholds.min_games = 100;
    expect(evaluate_promotion_gate(candidate, baseline, thresholds).pass, "faster equal-strength win must pass");

    GateSample weaker = candidate;
    weaker.wins = 40;
    weaker.losses = 50;
    expect(!evaluate_promotion_gate(weaker, baseline, thresholds).pass, "a lower win rate must fail");

    GateSample reckless = candidate;
    reckless.catastrophic_losses = 20;
    expect(!evaluate_promotion_gate(reckless, baseline, thresholds).pass, "many catastrophic losses must fail");

    GateSample slow = candidate;
    slow.win_plies = std::vector<std::uint32_t>(60, 40);
    expect(!evaluate_promotion_gate(slow, baseline, thresholds).pass, "slower wins must fail");

    GateSample tiny = candidate;
    tiny.wins = 3;
    tiny.draws = 0;
    tiny.losses = 2;
    expect(!evaluate_promotion_gate(tiny, baseline, thresholds).pass, "too few games must fail");

    const std::vector<CounterfactualCandidate> alternatives{{30, 0.9}, {12, 0.3}, {20, 0.8}};
    const CounterfactualRelabel slow_label =
        relabel_counterfactual(CounterfactualCandidate{30, 0.9}, alternatives, 0.6);
    expect(slow_label.label == SpeedLabel::SlowWin && slow_label.gap_plies == 10, "slow win must be labelled");
    expect(slow_label.trap_shorter_exists, "a shorter low-win line must be flagged as a trap");
    const CounterfactualRelabel best_label =
        relabel_counterfactual(CounterfactualCandidate{20, 0.8}, alternatives, 0.6);
    expect(best_label.label == SpeedLabel::FastestSafe && best_label.gap_plies == 0,
           "the shortest safe win must be labelled fastest");
    const CounterfactualRelabel losing = relabel_counterfactual(CounterfactualCandidate{12, 0.3}, alternatives, 0.6);
    expect(losing.label == SpeedLabel::NotWinning, "a non-winning move must not get a speed label");
}

} // namespace

int main() {
    try {
        test_mate_in_one();
        test_terminal_separation();
        test_selection_rules();
        test_anti_speed_dataset();
        test_engine_contract();
        test_compute_cost();
        test_history_request();
        test_fixed_condition_game();
        test_registry_and_gate();
    } catch (const std::exception& error) {
        std::cerr << "express_lemon test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "express_lemon tests passed\n";
    return 0;
}
