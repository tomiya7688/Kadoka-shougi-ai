#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/prince_check_avoidance/check_horizon.hpp"
#include "kadoka/prince_check_avoidance/check_routes.hpp"
#include "kadoka/prince_check_avoidance/prince_objective.hpp"
#include "kadoka/prince_check_avoidance/prince_telemetry.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::prince_check::build_checkability_map;
using kadoka::prince_check::CandidateCheckProfile;
using kadoka::prince_check::check_aversion;
using kadoka::prince_check::CheckKind;
using kadoka::prince_check::preset_weights;
using kadoka::prince_check::PrinceCandidate;
using kadoka::prince_check::PrinceProfile;
using kadoka::prince_check::PrinceTelemetryRecord;
using kadoka::prince_check::PrinceWeights;
using kadoka::prince_check::scan_checks;
using kadoka::prince_check::select_prince_index;
using kadoka::prince_check::square_index;
using kadoka::prince_check::square_to_usi;
using kadoka::prince_check::telemetry_to_json_line;
using kadoka::prince_check::uniform_check_probability;
using kadoka::shogi::Position;

int failures = 0;

/* { "確認": "条件が偽なら失敗として数える" } */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

bool near(const double lhs, const double rhs) {
    return std::fabs(lhs - rhs) < 1e-9;
}

/* { "確認": "白の飛車1a・白玉9a・黒玉5i・黒金6h。白の王手は 5a・1i・1i+ の3本（黒金 6h→5h で 5a が塞がる）" } */
const char* kRookPosition = "k7r/9/9/9/9/9/9/3G5/4K4 b - 1";

/* { "確認": "手番が白で持駒の飛車だけを持つ局面。白の打ちによる王手は 16 本（5a〜5h と 1i〜4i・6i〜9i の筋・段の空きマス）" } */
const char* kDropPosition = "k8/9/9/9/9/9/9/9/4K4 w r 1";

/* { "確認": "白玉だけで、白は王手をかけられない局面" } */
const char* kKingOnlyPosition = "k8/9/9/9/9/9/9/3G5/4K4 w - 1";

/* { "確認": "基本の座標変換" } */
void test_squares() {
    require(square_index(kadoka::shogi::Square{1, 1}) == 0, "square_index(1a) must be 0");
    require(square_index(kadoka::shogi::Square{9, 9}) == 80, "square_index(9i) must be 80");
    require(square_to_usi(kadoka::shogi::Square{5, 9}) == "5i", "square_to_usi(5i) must be 5i");
}

/* { "確認": "白の飛車の王手経路（通常手の5a・1i と成りの1i+ の3本）と、黒金の 5h への移動による抑止" } */
void test_rook_checks_and_suppression() {
    const Position position = Position::from_sfen(kRookPosition);
    const auto scan = scan_checks(Position::from_sfen("k7r/9/9/9/9/9/9/3G5/4K4 w - 1"));
    require(scan.routes.size() == 3, "rook position must have three checking routes");
    require(scan.legal_count == 21, "white must have 21 legal replies in the rook position");
    std::size_t direct = 0;
    std::size_t promotion = 0;
    for (const auto& route : scan.routes) {
        if (route.kind == CheckKind::Direct)
            ++direct;
        if (route.kind == CheckKind::Promotion)
            ++promotion;
    }
    require(direct == 2 && promotion == 1, "rook checks must be two direct checks and one promotion check");

    /* { "確認": "黒金 6h→5h は 5 筋を塞ぎ、5a の王手だけを消す（1i と 1i+ は残る）" } */
    const auto move = kadoka::shogi::move_from_usi(position, "6h5h");
    require(move.has_value(), "6h5h must be legal for black");
    if (!move.has_value())
        return;
    const CandidateCheckProfile profile = kadoka::prince_check::analyze_candidate(position, *move);
    require(profile.route_count_before == 3, "null-move check routes before the candidate must be 3");
    require(profile.route_count_after == 2, "after 6h5h the 1i and 1i+ checks must remain");
    require(profile.route_suppression == 1, "route suppression of 6h5h must be 1");
    require(profile.legal_replies_after == 21, "white legal replies after 6h5h must be 21");
    require(near(profile.within1, 2.0 / 21.0), "P(Check<=1) after 6h5h must be 2/21");
    require(profile.within3 >= profile.within1 - 1e-12 && profile.within3 <= 1.0,
            "P(Check<=3) must lie between P(Check<=1) and 1");
    require(profile.map.counts[square_index(kadoka::shogi::Square{5, 1})] == 0,
            "checkability at 5a must be 0 after the 5h block");
    require(profile.map.counts[square_index(kadoka::shogi::Square{1, 9})] == 2,
            "checkability at 1i must count the direct check and the promotion check");
}

/* { "確認": "黒が金を 5h から 6h へ動かすと 5 筋が開き、白の 5a の王手が戻るので王手経路の抑止数は負になる（#410 の route_suppression の負値）" } */
void test_negative_suppression() {
    const Position position = Position::from_sfen("k7r/9/9/9/9/9/9/4G4/4K4 b - 1");
    const auto move = kadoka::shogi::move_from_usi(position, "5h6h");
    require(move.has_value(), "5h6h must be legal for black");
    if (!move.has_value())
        return;
    const CandidateCheckProfile profile = kadoka::prince_check::analyze_candidate(position, *move);
    require(profile.route_count_before == 2, "gold on 5h must leave two checks (1i and 1i+) for white");
    require(profile.route_count_after == 3, "after 5h6h the 5a check must return");
    require(profile.route_suppression == -1, "route suppression of 5h6h must be -1");
}

/* { "確認": "黒玉 5i→4i は 4 筋の 4a からの王手を増やす。王手経路は 1i・1i+・4a の3本で、抑止数は 0 になる（H=3 の値は 0 から 1 の範囲）" } */
void test_king_move_adds_route() {
    const Position position = Position::from_sfen(kRookPosition);
    const auto move = kadoka::shogi::move_from_usi(position, "5i4i");
    require(move.has_value(), "5i4i must be legal for black");
    if (!move.has_value())
        return;
    const CandidateCheckProfile profile = kadoka::prince_check::analyze_candidate(position, *move);
    require(profile.route_count_after == 3, "after 5i4i the checks 1i, 1i+ and 4a must remain");
    require(profile.route_suppression == 0, "route suppression of 5i4i must be 0");
    require(near(profile.within1, 3.0 / 21.0), "P(Check<=1) after 5i4i must be 3/21");
    require(profile.within3 >= profile.within1 - 1e-12 && profile.within3 <= 1.0,
            "P(Check<=3) after 5i4i must lie between P(Check<=1) and 1");
}

/* { "確認": "白の打ちによる王手は全て Drop に分類され、手数は 16 本になる" } */
void test_drop_checks() {
    const Position position = Position::from_sfen(kDropPosition);
    const auto scan = scan_checks(position);
    require(scan.routes.size() == 16, "rook drop position must have 16 checking drops");
    for (const auto& route : scan.routes)
        require(route.kind == CheckKind::Drop, "checking drops must be classified as drop");
    const auto map = build_checkability_map(scan.routes);
    std::size_t total = 0;
    for (const auto count : map.counts)
        total += count;
    require(total == scan.routes.size(), "checkability map total must equal the number of routes");
}

/* { "確認": "白が王手をかけられない局面では、H=1 と H=3 の確率が 0 になる" } */
void test_no_check_possible() {
    const Position after = Position::from_sfen(kKingOnlyPosition);
    require(uniform_check_probability(after, 1) == 0.0, "king only position must have P(Check<=1)=0");
    require(uniform_check_probability(after, 3) == 0.0, "king only position must have P(Check<=3)=0");
    bool rejected = false;
    try {
        (void)uniform_check_probability(after, 2);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "horizon 2 must be rejected");
}

/* { "確認": "白玉 1a を黒金 2b（2h の飛車が守る）で王手する 3c→2b は詰み（mate）かつ接触（contact）の王手。飛車 2h→1h の王手は玉が 2b を取れるので詰みでなく、接触でもない" } */
void test_mate_and_contact() {
    const Position position = Position::from_sfen("8k/9/6G2/9/9/9/9/7R1/K8 b - 1");
    const auto scan = scan_checks(position);
    bool found_mate = false;
    bool found_non_mate = false;
    for (const auto& route : scan.routes) {
        if (route.usi == "3c2b") {
            found_mate = true;
            require(route.mate, "3c2b must be a mating check");
            require(route.contact, "3c2b must be a contact check (2b is next to 1a)");
        }
        if (route.usi == "2h1h") {
            found_non_mate = true;
            require(!route.mate, "2h1h must not be a mating check (the king can take 2b)");
            require(!route.contact, "2h1h must not be a contact check");
        }
    }
    require(found_mate, "3c2b must be among the checking routes");
    require(found_non_mate, "2h1h must be among the checking routes");
}

/* { "確認": "王子様の係数とプリセットの違い（PURE は基準評価と Outcome Floor を使わない）" } */
void test_presets_and_aversion() {
    const PrinceWeights sane = preset_weights(PrinceProfile::Sane);
    const PrinceWeights pure = preset_weights(PrinceProfile::PureCheckAvoidance);
    require(sane.respect_outcome_floor, "PRINCE_SANE must respect the outcome floor");
    require(!pure.respect_outcome_floor, "PURE must not respect the outcome floor");
    require(near(pure.base_weight, 0.0), "PURE must ignore the base value");
    require(preset_weights(PrinceProfile::NeverCheckMe).lexicographic, "NEVER_CHECK_ME must be lexicographic");

    CandidateCheckProfile profile;
    profile.within1 = 0.5;
    profile.within3 = 0.25;
    profile.route_count_after = 2;
    require(near(check_aversion(profile, sane), 0.5 + 0.5 * 0.25 + 10.0 * 2.0), "check aversion formula");
}

/* { "確認": "選択規則: 候補 c0（基準 100・回避 0.5・経路 3）、c1（基準 50・回避 0.05・経路 0）、c2（基準 500・回避 0・経路 1・Outcome Floor 違反）" } */
void test_selection() {
    const std::vector<PrinceCandidate> candidates{
        PrinceCandidate{0, 100, 0.5, 3, false},
        PrinceCandidate{1, 50, 0.05, 0, false},
        PrinceCandidate{2, 500, 0.0, 1, true},
    };
    const std::span<const PrinceCandidate> span(candidates);
    require(select_prince_index(span, preset_weights(PrinceProfile::Sane)) == std::optional<std::size_t>(1),
            "PRINCE_SANE must choose c1 and avoid the outcome-floor violation of c2");
    require(select_prince_index(span, preset_weights(PrinceProfile::Strict)) == std::optional<std::size_t>(1),
            "PRINCE_STRICT must choose c1");
    require(select_prince_index(span, preset_weights(PrinceProfile::NeverCheckMe)) == std::optional<std::size_t>(1),
            "NEVER_CHECK_ME must choose the candidate with the fewest routes");
    require(select_prince_index(span, preset_weights(PrinceProfile::PureCheckAvoidance)) ==
                std::optional<std::size_t>(2),
            "PURE must ignore the outcome floor and choose the least check-prone candidate");

    /* { "確認": "全候補が Outcome Floor を破るなら、制約を外して選ぶ" } */
    const std::vector<PrinceCandidate> violated{PrinceCandidate{0, 100, 0.5, 3, true},
                                                PrinceCandidate{1, 300, 0.2, 1, true}};
    require(select_prince_index(std::span<const PrinceCandidate>(violated), preset_weights(PrinceProfile::Sane)) ==
                std::optional<std::size_t>(1),
            "when every candidate violates the floor, the best score must be chosen");

    require(!select_prince_index(std::span<const PrinceCandidate>(), preset_weights(PrinceProfile::Sane)).has_value(),
            "empty candidates must return nullopt");

    bool rejected = false;
    const std::vector<PrinceCandidate> bad{PrinceCandidate{0, 0, std::numeric_limits<double>::quiet_NaN(), 0, false}};
    try {
        (void)select_prince_index(std::span<const PrinceCandidate>(bad), preset_weights(PrinceProfile::Sane));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "NaN check aversion must be rejected");
}

/* { "確認": "同点の決着: 字句上の並びに依らず、同点の候補は添字の小さい方を選ぶ（スコア方式と辞書式方式の両方）" } */
void test_tie_breaking() {
    /* 添字 3 を先頭に置き、並びではなく添字で決まることを確かめる */
    const std::vector<PrinceCandidate> tied{
        PrinceCandidate{3, 120, 0.2, 1, false},
        PrinceCandidate{1, 120, 0.2, 1, false},
        PrinceCandidate{2, 120, 0.2, 1, false},
    };
    const std::span<const PrinceCandidate> span(tied);
    require(select_prince_index(span, preset_weights(PrinceProfile::Strict)) == std::optional<std::size_t>(1),
            "score mode: a complete tie must choose the smallest index");
    require(select_prince_index(span, preset_weights(PrinceProfile::NeverCheckMe)) == std::optional<std::size_t>(1),
            "lexicographic mode: a complete tie must choose the smallest index");
}

/* { "確認": "終局: 王手で詰まされた側（手番側）は合法手が無く、経路も合法手数も 0 になる" } */
void test_terminal_side_has_no_moves() {
    const Position mated_side = Position::from_sfen("8k/9/6G2/9/9/9/9/7R1/K8 b - 1");
    const auto mating = kadoka::shogi::move_from_usi(mated_side, "3c2b");
    require(mating.has_value(), "3c2b must be a legal move in the mate position");
    if (!mating) {
        return;
    }
    const Position after = mated_side.after_move(*mating);
    const auto scan = scan_checks(after);
    require(scan.legal_count == 0, "the mated side must have no legal moves");
    require(scan.routes.empty(), "the mated side must have no checking routes");
}

/* { "確認": "先後反転: 局面を180度回転して色を入れ替えても、王手経路の本数と分類と合法手数は同じになる（白の王手局面の鏡像）" } */
void test_side_flip_symmetry() {
    const auto original = scan_checks(Position::from_sfen("k7r/9/9/9/9/9/9/3G5/4K4 w - 1"));
    const auto mirrored = scan_checks(Position::from_sfen("4k4/5g3/9/9/9/9/9/9/K7R b - 1"));
    require(mirrored.routes.size() == original.routes.size(), "side flip must keep the number of checking routes");
    require(mirrored.legal_count == original.legal_count, "side flip must keep the number of legal moves");
    std::size_t direct = 0;
    std::size_t promotion = 0;
    for (const auto& route : mirrored.routes) {
        if (route.kind == CheckKind::Direct)
            ++direct;
        if (route.kind == CheckKind::Promotion)
            ++promotion;
    }
    require(direct == 2 && promotion == 1, "side flip must keep the direct and promotion counts (2 and 1)");
}

/* { "確認": "telemetry は1行の JSON で、schema と分類を含む" } */
void test_telemetry() {
    const Position position = Position::from_sfen(kDropPosition);
    const auto scan = scan_checks(position);
    PrinceTelemetryRecord record;
    record.sfen = position.to_sfen();
    record.move_usi = "none";
    record.base_cp = 0;
    record.check_aversion = 0.5;
    record.profile.route_count_after = scan.routes.size();
    record.profile.map = build_checkability_map(scan.routes);
    record.routes_after = scan.routes;
    const std::string line = telemetry_to_json_line(record);
    require(line.find('\n') == std::string::npos, "telemetry must be a single line");
    require(line.find("prince_check_telemetry_v1") != std::string::npos, "telemetry must include the schema");
    require(line.find("\"drop\":16") != std::string::npos, "telemetry must count 16 drop checks");
    require(line.find("\"square\":\"1i\"") != std::string::npos, "telemetry must list checkable squares");
}

/* { "確認": "回避率・敗率・1局あたりの被弾数が別々に集計され、空の入力は例外になる（#410）" } */
void test_outcome_summary() {
    using kadoka::prince_check::PrinceGameRecord;
    using kadoka::prince_check::PrinceGameResult;
    using kadoka::prince_check::summarize_prince_games;

    const std::vector<PrinceGameRecord> records{
        {0, PrinceGameResult::Win},
        {2, PrinceGameResult::Loss},
        {0, PrinceGameResult::Loss},
        {1, PrinceGameResult::Draw},
    };
    const auto summary = summarize_prince_games(records);
    require(summary.games == 4, "summary must count 4 games");
    require(summary.games_without_check == 2, "summary must count 2 games without check");
    require(near(summary.check_avoidance_rate, 0.5), "avoidance rate must be 2/4");
    require(near(summary.loss_rate, 0.5), "loss rate must be 2/4");
    require(near(summary.checks_per_game, 0.75), "checks per game must be 3/4");

    bool thrown = false;
    try {
        (void)summarize_prince_games(std::vector<PrinceGameRecord>{});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "empty game records must throw invalid_argument");
}

} // namespace

int main() {
    test_outcome_summary();
    test_squares();
    test_rook_checks_and_suppression();
    test_negative_suppression();
    test_king_move_adds_route();
    test_drop_checks();
    test_mate_and_contact();
    test_no_check_possible();
    test_presets_and_aversion();
    test_selection();
    test_tie_breaking();
    test_terminal_side_has_no_moves();
    test_side_flip_symmetry();
    test_telemetry();
    if (failures != 0) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "prince_check_avoidance_test: all checks passed\n";
    return 0;
}
