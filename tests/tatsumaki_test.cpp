#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/tatsumaki/adoption_gate.hpp"
#include "kadoka/tatsumaki/measurement.hpp"
#include "kadoka/tatsumaki/tatsumaki_engine.hpp"
#include "kadoka/tatsumaki/tatsumaki_league.hpp"
#include "kadoka/tatsumaki/territory.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::tatsumaki;

namespace {

// {
//   責務: [expect_throws: 関数が例外を投げることを確かめる],
//   引数: [action: 試す処理]
// }
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [is_listed: 指し手が合法手の一覧に含まれるかを USI の文字列で比べる],
//   引数: [legal: 合法手の一覧] [move: 確かめる指し手]
//   戻り値: [listed: 含まれれば true]
// }
bool is_listed(const std::vector<Move>& legal, const Move& move) {
    const std::string text = move_to_usi(move);
    return std::any_of(legal.begin(), legal.end(),
                       [&](const Move& candidate) { return move_to_usi(candidate) == text; });
}

// {
//   責務: [play: USI の指し手を合法手として指した局面を返す（非合法なら試験を失敗させる）],
//   引数: [position: 指す前の局面] [usi: USI の指し手]
//   戻り値: [after: 指した後の局面]
// }
Position play(const Position& position, const std::string& usi) {
    const std::optional<Move> move = move_from_usi(position, usi);
    assert(move.has_value());
    return position.after_move(*move);
}

// {
//   責務: [kamaitachi_line: 先手の銀 3i・7i と後手の対応駒を動かす試験用の手順（8 手）を局面列にする],
//   戻り値: [history: 初期局面から 8 手後までの局面列（先手 3i4h・7i6h・7g7f・8h6f、後手は無関係な手）]
// }
std::vector<Position> kamaitachi_line() {
    std::vector<Position> history{Position::startpos()};
    const std::vector<std::string> moves{"3i4h", "3c3d", "7i6h", "7c7d", "7g7f", "8c8d", "8h6f"};
    for (const std::string& usi : moves) {
        history.push_back(play(history.back(), usi));
    }
    return history;
}

// {
//   責務: [test_affinity_model: 初期局面の親和度が 1、銀を1枚動かすと 0.75 になることを確かめる],
//   処理: [1: 初期局面の先手の親和度 2: 3i4h の後の先手の親和度と一致数 3: 空の anchor は拒否する]
// }
void test_affinity_model() {
    const AffinityModel model = default_kamaitachi_anchors();
    const Position start = Position::startpos();
    assert(kamaitachi_affinity(start, Color::Black, model) == 1.0);
    assert(canonical_distance(start, Color::Black, model) == 0);
    const Position moved = play(start, "3i4h");
    assert(kamaitachi_affinity(moved, Color::Black, model) == 0.75);
    assert(canonical_distance(moved, Color::Black, model) == 1);
    expect_throws([] { (void)kamaitachi_affinity(Position::startpos(), Color::Black, AffinityModel{}); });
}

// {
//   責務: [test_territory_states: 履歴から Core・Branch・Recoverable・Broken・Descendant・Outside を判定することを確かめる],
//   処理: [1: 初期局面は Core 2: 銀を1枚動かすと Branch 3: 2枚目で Recoverable と逸脱の手数 4: 形崩れで Broken 5: 子孫の手数で Descendant 6: 領域外は Outside]
// }
void test_territory_states() {
    const AffinityModel model = default_kamaitachi_anchors();
    const TerritoryThresholds thresholds{};
    const std::vector<Position> history = kamaitachi_line();

    const std::vector<Position> start{history.front()};
    const TerritoryTrace core = classify_territory(start, Color::Black, model, thresholds);
    assert(core.state == TerritoryState::Core);
    assert(core.ever_in_territory);
    assert(!core.deviation_ply.has_value());

    const std::vector<Position> one_moved(history.begin(), history.begin() + 2);
    assert(classify_territory(one_moved, Color::Black, model, thresholds).state == TerritoryState::Branch);

    // 3 番目の局面（先手が2枚目の銀を動かした後）は K=0.5。領域から初めて外れた添字は 3。
    const std::vector<Position> two_moved(history.begin(), history.begin() + 4);
    const TerritoryTrace recoverable = classify_territory(two_moved, Color::Black, model, thresholds);
    assert(recoverable.state == TerritoryState::Recoverable);
    assert(recoverable.deviation_ply.has_value() && *recoverable.deviation_ply == 3);
    assert(!recoverable.descendant);

    // 末尾の局面は K=0.25（先手の銀 2 枚と角が動いた）。子孫の手数の既定値より短いので Broken。
    const TerritoryTrace broken = classify_territory(history, Color::Black, model, thresholds);
    assert(broken.state == TerritoryState::Broken);
    assert(broken.deviation_ply.has_value() && *broken.deviation_ply == 3);

    TerritoryThresholds short_descendant;
    short_descendant.descendant_ply = 6;
    const TerritoryTrace descendant = classify_territory(history, Color::Black, model, short_descendant);
    assert(descendant.state == TerritoryState::Descendant);
    assert(descendant.descendant);

    AffinityModel gold_only;
    gold_only.anchors = {{Color::Black, PieceType::Gold, Square{5, 5}, 1}};
    const TerritoryTrace outside = classify_territory(start, Color::Black, gold_only, thresholds);
    assert(outside.state == TerritoryState::Outside);
    assert(!outside.ever_in_territory);

    expect_throws([&] { (void)classify_territory(std::span<const Position>{}, Color::Black, model, thresholds); });
    TerritoryThresholds bad;
    bad.outside = 0.9;
    expect_throws([&] { (void)classify_territory(start, Color::Black, model, bad); });
}

// {
//   責務: [test_provenance_and_buckets: 出自の項目と bucket への対応を確かめる],
//   処理: [1: 逸脱の判定から出自を作り、状態・逸脱の種類・復帰の試みを確かめる 2: 状態から bucket を写す]
// }
void test_provenance_and_buckets() {
    const std::vector<Position> history = kamaitachi_line();
    const TerritoryTrace broken = classify_territory(history, Color::Black, default_kamaitachi_anchors(), {});
    const Provenance provenance = make_provenance(broken, "branch-a", "opponent-x");
    assert(provenance.opening_family == "kamaitachi");
    assert(provenance.territory_state == "broken");
    assert(provenance.deviation_ply == 3);
    assert(provenance.deviation_type == "opponent_break");
    assert(provenance.recovery_attempt);
    assert(provenance.branch_id == "branch-a");
    assert(provenance.opponent_family == "opponent-x");
    assert(provenance.anti_kamaitachi_flag == false);

    assert(bucket_of(TerritoryState::Core) == DatasetBucket::Core);
    assert(bucket_of(TerritoryState::Recoverable) == DatasetBucket::Recovery);
    assert(bucket_of(TerritoryState::Broken) == DatasetBucket::Broken);
    assert(bucket_of(TerritoryState::Outside) == DatasetBucket::OutsideControl);
    assert(to_string(DatasetBucket::Recovery) == "recovery");
}

// {
//   責務: [test_mixture_allocation: 混合比（20/20/20/15/0/15/10）どおりに件数が割り振られ、不正な混合比を拒否することを確かめる],
//   処理: [1: 総数 100 で例どおりの件数 2: 総数 7 でも合計が一致する 3: 合計が 100 でない混合比は拒否する]
// }
void test_mixture_allocation() {
    const std::vector<MixtureShare> shares = default_mixture();
    const std::vector<std::size_t> counts = allocate_mixture(shares, 100);
    const std::vector<std::size_t> expected{20, 20, 20, 15, 0, 15, 10};
    assert(counts == expected);

    const std::vector<std::size_t> small = allocate_mixture(shares, 7);
    std::size_t total = 0;
    for (std::size_t count : small) {
        total += count;
    }
    assert(total == 7);

    expect_throws([] { (void)allocate_mixture({{DatasetBucket::Core, 50}}, 10); });
    expect_throws([] { (void)allocate_mixture({{DatasetBucket::Core, -1}, {DatasetBucket::Branch, 101}}, 10); });
}

// {
//   責務: [test_choose_candidate: 安全下限・親和度の加点・詰み優先・同点の扱いを確かめる],
//   処理: [1: 加点の高い手を選ぶ 2: 下限を下回る手は加点があっても拒否する 3: 詰みで勝つ手を優先する 4: 同点は先頭]
// }
void test_choose_candidate() {
    CandidateScore plain;
    plain.strength_cp = 100;
    CandidateScore bonus;
    bonus.strength_cp = 0;
    bonus.affinity_bonus_cp = 150;
    std::vector<CandidateScore> candidates{plain, bonus};
    assert(choose_candidate(candidates, 200) == 1);
    assert(candidates[1].opening_score_cp == 150);
    assert(!candidates[1].rejected);

    CandidateScore unsafe;
    unsafe.strength_cp = -150;
    unsafe.affinity_bonus_cp = 1000;
    candidates = {plain, bonus, unsafe};
    assert(choose_candidate(candidates, 200) == 1);
    assert(candidates[2].rejected);

    CandidateScore mate;
    mate.strength_cp = 0;
    mate.mate_win = true;
    candidates = {plain, mate};
    assert(choose_candidate(candidates, 200) == 1);

    CandidateScore same = plain;
    candidates = {plain, same};
    assert(choose_candidate(candidates, 200) == 0);

    std::vector<CandidateScore> empty;
    expect_throws([&] { (void)choose_candidate(empty, 200); });
}

// {
//   責務: [test_engine_returns_legal_moves: 通常・時間切れ・中断のどれでも合法手を1つ返すことを確かめる],
//   処理: [1: 初期局面で合法手を返す 2: 時間上限 1ms でも合法手 3: 中断要求でも合法手で stop=cancel を書く 4: 同じ入力は同じ結果]
// }
void test_engine_returns_legal_moves() {
    const Position start = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(start);
    TatsumakiEngine engine;

    const SearchResult normal = engine.search(start, SearchLimits{});
    assert(is_listed(legal, normal.best_move));
    assert(normal.info.find("stop=completed") != std::string::npos);

    const SearchResult again = engine.search(start, SearchLimits{});
    assert(again.best_move.to.file == normal.best_move.to.file && again.best_move.to.rank == normal.best_move.to.rank);
    assert(again.score_cp == normal.score_cp);

    SearchLimits tight;
    tight.time_limit = std::chrono::milliseconds(1);
    const SearchResult timed = engine.search(start, tight);
    assert(is_listed(legal, timed.best_move));

    engine.request_cancel();
    assert(engine.cancel_requested());
    const SearchResult cancelled = engine.search(start, SearchLimits{});
    assert(is_listed(legal, cancelled.best_move));
    assert(cancelled.info.find("stop=cancel") != std::string::npos);
    engine.clear_cancel();
    assert(!engine.cancel_requested());
    assert(engine.history_aware());
    assert(engine.name() == "tatsumaki");
}

// {
//   責務: [test_history_request: 履歴つき探索が末尾の不一致を拒否し、正しい履歴では合法手を返すことを確かめる],
//   処理: [1: 正しい履歴で合法手 2: 空の履歴は拒否 3: 末尾が局面と違えば拒否]
// }
void test_history_request() {
    const std::vector<Position> history = kamaitachi_line();
    TatsumakiEngine engine;
    const Position& current = history.back();
    const SearchRequest request{current, SearchLimits{}, SearchHistoryView{history}};
    const SearchResult result = engine.search(request);
    const std::vector<Move> legal = generate_legal_moves(current);
    assert(is_listed(legal, result.best_move));

    const std::vector<Position> none;
    expect_throws([&] { (void)engine.search(SearchRequest{current, SearchLimits{}, SearchHistoryView{none}}); });
    expect_throws(
        [&] { (void)engine.search(SearchRequest{history.front(), SearchLimits{}, SearchHistoryView{history}}); });
}

// {
//   責務: [test_generic_base_has_no_bonus: 親和度を使わない設定では加点が 0 になり、強さだけで選ぶことを確かめる],
//   処理: [1: territory_enabled を false にして探索 2: 全候補の加点が 0 3: OpeningScore が強さと一致]
// }
void test_generic_base_has_no_bonus() {
    TatsumakiConfig config;
    config.territory_enabled = false;
    const Position start = Position::startpos();
    const std::atomic<bool> cancel{false};
    const TatsumakiOutcome outcome =
        run_tatsumaki(start, std::span<const Position>(&start, 1), SearchLimits{}, config, cancel);
    for (const CandidateScore& candidate : outcome.candidates) {
        assert(candidate.affinity_bonus_cp == 0);
        assert(candidate.recovery_bonus_cp == 0);
        assert(candidate.opening_score_cp == candidate.strength_cp);
    }
}

// {
//   責務: [test_config_validation: 範囲外の設定を拒否し、既定の設定を受け付けることを確かめる],
//   処理: [1: 既定の設定を受け付ける 2: 深さ 0 と負の加点を拒否する 3: 区切りの大小関係が逆なら拒否する]
// }
void test_config_validation() {
    (void)TatsumakiEngine(TatsumakiConfig{});
    TatsumakiConfig zero_depth;
    zero_depth.search_depth = 0;
    expect_throws([&] { (void)TatsumakiEngine(zero_depth); });
    TatsumakiConfig negative;
    negative.safety_floor_cp = -1;
    expect_throws([&] { (void)TatsumakiEngine(negative); });
    TatsumakiConfig inverted;
    inverted.thresholds.branch = 0.1;
    expect_throws([&] { (void)TatsumakiEngine(inverted); });
}

// {
//   責務: [test_registry_registration: Registry への登録、ID の安定、generic 基準との分離、重複登録の拒否を確かめる],
//   処理: [1: 登録して ID を検索 2: 同じ設定の ID が一致 3: generic 基準は別の family 4: 設定を変えると ID が変わる 5: 重複登録は拒否]
// }
void test_registry_registration() {
    kadoka::best::ParticipantRegistry registry;
    const kadoka::best::Participant registered = register_tatsumaki_participant(registry);
    assert(registered.family == "tatsumaki");
    assert(registered.id.value.rfind("sha256:", 0) == 0);
    assert(registry.find(registered.id) != nullptr);
    assert(make_tatsumaki_participant().id == registered.id);
    assert(kadoka::best::validate_participant(registered).empty());

    TatsumakiConfig generic;
    generic.territory_enabled = false;
    const kadoka::best::Participant baseline = make_tatsumaki_participant(generic);
    assert(baseline.family == "tatsumaki_generic_base");
    assert(!(baseline.id == registered.id));

    TatsumakiConfig other;
    other.safety_floor_cp = 300;
    assert(!(make_tatsumaki_participant(other).id == registered.id));
    expect_throws([&] { (void)register_tatsumaki_participant(registry); });
}

} // namespace

// {
//   責務: [test_sign_test_p_value: 片側符号検定の p 値が二項分布の値と一致し、決着が無い時は 1.0 になることを確かめる],
//   処理: [1: 0 勝 0 敗は 1.0 2: 5 勝 0 敗は 1/32 3: 4 勝 1 敗は 6/32 4: 0 勝 5 敗は 1.0]
// }
void test_sign_test_p_value() {
    assert(sign_test_p_value(0, 0) == 1.0);
    assert(std::abs(sign_test_p_value(5, 0) - 1.0 / 32.0) < 1e-12);
    assert(std::abs(sign_test_p_value(4, 1) - 6.0 / 32.0) < 1e-12);
    assert(std::abs(sign_test_p_value(0, 5) - 1.0) < 1e-12);
}

// {
//   責務: [test_adoption_gate: 採用ゲートが同予算・領域内・安全下限・決着局数・有意差の順に判定することを確かめる],
//   処理: [1: 有意に勝ち越せば Adopt 2: 有意に負ければ Reject 3: 領域外・予算違い・安全違反は Reject 4: 決着が足りなければ Hold 5: 差が無ければ Hold 6: 区切りが範囲外なら例外]
// }
void test_adoption_gate() {
    const GateThresholds thresholds{};
    AdoptionEvidence ok{};
    ok.specialist_node_budget = 2000;
    ok.generic_node_budget = 2000;
    ok.specialist_wins = 80;
    ok.generic_wins = 20;
    ok.draws = 5;
    const GateDecision adopted = judge_specialist_adoption(ok, thresholds);
    assert(adopted.verdict == GateVerdict::Adopt);
    assert(adopted.decided_games == 100);
    assert(adopted.specialist_p_value <= thresholds.alpha);

    AdoptionEvidence worse = ok;
    worse.specialist_wins = 20;
    worse.generic_wins = 80;
    assert(judge_specialist_adoption(worse, thresholds).verdict == GateVerdict::Reject);

    AdoptionEvidence outside = ok;
    outside.territory_positions_only = false;
    assert(judge_specialist_adoption(outside, thresholds).verdict == GateVerdict::Reject);

    AdoptionEvidence budget = ok;
    budget.generic_node_budget = 4000;
    assert(judge_specialist_adoption(budget, thresholds).verdict == GateVerdict::Reject);

    AdoptionEvidence unsafe = ok;
    unsafe.safety_violations = 1;
    assert(judge_specialist_adoption(unsafe, thresholds).verdict == GateVerdict::Reject);

    AdoptionEvidence few = ok;
    few.specialist_wins = 8;
    few.generic_wins = 2;
    assert(judge_specialist_adoption(few, thresholds).verdict == GateVerdict::Hold);

    AdoptionEvidence even = ok;
    even.specialist_wins = 50;
    even.generic_wins = 50;
    assert(judge_specialist_adoption(even, thresholds).verdict == GateVerdict::Hold);

    GateThresholds bad{};
    bad.alpha = 0.0;
    expect_throws([&] { (void)judge_specialist_adoption(ok, bad); });
    bad = GateThresholds{};
    bad.min_decided_games = 0;
    expect_throws([&] { (void)judge_specialist_adoption(ok, bad); });
}

int main() {
    test_affinity_model();
    test_territory_states();
    test_provenance_and_buckets();
    test_mixture_allocation();
    test_choose_candidate();
    test_engine_returns_legal_moves();
    test_history_request();
    test_generic_base_has_no_bonus();
    test_config_validation();
    test_registry_registration();
    test_sign_test_p_value();
    test_adoption_gate();
    return 0;
}
