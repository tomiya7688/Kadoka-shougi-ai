#include "kadoka/tadashi/benchmark.hpp"

#include "kadoka/tadashi/feedback_training.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::tadashi {

namespace {

/*
{
  "責務": { "sigmoid": "logit を確率へ写す" },
  "引数": { "z": "logit" },
  "戻り値": { "p": "1 / (1 + exp(-z))" }
}
*/
double sigmoid(double z) {
    return 1.0 / (1.0 + std::exp(-z));
}

/*
{
  "責務": { "own_unpromoted_pawn_files": "手番側の成っていない歩がある筋を調べる" },
  "引数": { "position": "局面" },
  "戻り値": { "files": "筋 1 から 9 に対応する添字 0 から 8 の判定" }
}
*/
std::array<bool, 9> own_unpromoted_pawn_files(const Position& position) {
    std::array<bool, 9> files{};
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Piece& piece = position.at(Square{file, rank});
            if (piece.type == PieceType::Pawn && piece.color == position.side_to_move()) {
                files[file - 1] = true;
            }
        }
    }
    return files;
}

/*
{
  "責務": { "category_for": "行動の手の種類を、筋の情報を使って決める（判定器は使わない）" },
  "引数": {
    "position": "局面",
    "own_pawn_files": "手番側の成っていない歩がある筋",
    "action": "行動語彙の番号"
  },
  "戻り値": { "category": "手の種類の名前" }
}
*/
std::string category_for(const Position& position, const std::array<bool, 9>& own_pawn_files, ActionId action) {
    const Move move = decode_action(action);
    if (move.is_drop()) {
        if (move.drop_piece == PieceType::Pawn) {
            return own_pawn_files[move.to.file - 1] ? "drop_pawn_nifu_file" : "drop_pawn";
        }
        return "drop_other";
    }
    const Piece& from = position.at(*move.from);
    if (from.empty() || from.color != position.side_to_move()) {
        return "from_not_own";
    }
    return move.promote ? "promotion" : "board_move";
}

/*
{
  "責務": { "position_key": "局面の同一性の鍵として、SFEN から手数の欄を除いた文字列を作る" },
  "引数": { "position": "局面" },
  "戻り値": { "key": "手数を除いた SFEN" }
}
*/
std::string position_key(const Position& position) {
    const std::string sfen = position.to_sfen();
    const std::size_t last_space = sfen.find_last_of(' ');
    return last_space == std::string::npos ? sfen : sfen.substr(0, last_space);
}

/*
{
  "責務": { "with_added_pawn": "局面に、手番側の歩を指定の升へ1枚足した局面を作る（反事実の編集）" },
  "処理": [
    "SFEN の盤面を升の配列へ展開し、指定の升へ歩を書き込む",
    "持ち駒・手番・手数は変えず、SFEN へ戻して読み直す"
  ],
  "引数": { "position": "基準の局面", "file": "筋 1 から 9", "rank": "段 1 から 9" },
  "戻り値": { "edited": "編集後の局面" },
  "エラー": { "std::invalid_argument": "升が空でない、または SFEN が読めない" }
}
*/
Position with_added_pawn(const Position& position, std::uint8_t file, std::uint8_t rank) {
    if (!position.at(Square{file, rank}).empty()) {
        throw std::invalid_argument("counterfactual edit target is not empty");
    }
    std::istringstream in(position.to_sfen());
    std::string board;
    std::string side;
    std::string hands;
    std::string ply;
    in >> board >> side >> hands >> ply;

    // 盤面を 9 段の升の列へ展開する。空升は空文字、成駒は "+X" の2文字を1升とする。
    std::array<std::vector<std::string>, 9> grid{};
    std::size_t row = 0;
    std::size_t start = 0;
    for (std::size_t i = 0; i <= board.size(); ++i) {
        if (i != board.size() && board[i] != '/') {
            continue;
        }
        const std::string text = board.substr(start, i - start);
        for (std::size_t j = 0; j < text.size(); ++j) {
            const char c = text[j];
            if (c >= '1' && c <= '9') {
                grid[row].insert(grid[row].end(), static_cast<std::size_t>(c - '0'), std::string());
            } else if (c == '+' && j + 1 < text.size()) {
                grid[row].push_back(std::string{c, text[++j]});
            } else {
                grid[row].push_back(std::string(1, c));
            }
        }
        ++row;
        start = i + 1;
    }
    // SFEN の列は筋 9 から 1 の順。
    const char pawn = position.side_to_move() == Color::Black ? 'P' : 'p';
    grid[rank - 1][9 - file] = std::string(1, pawn);

    std::ostringstream out;
    for (std::size_t r = 0; r < 9; ++r) {
        int empty_run = 0;
        for (const std::string& cell : grid[r]) {
            if (cell.empty()) {
                ++empty_run;
                continue;
            }
            if (empty_run > 0) {
                out << empty_run;
                empty_run = 0;
            }
            out << cell;
        }
        if (empty_run > 0) {
            out << empty_run;
        }
        if (r != 8) {
            out << '/';
        }
    }
    out << ' ' << side << ' ' << hands << ' ' << ply;
    return Position::from_sfen(out.str());
}

/*
{
  "責務": { "with_added_hand_pawn": "局面の持ち駒に、手番側の歩を1枚足した局面を作る（持ち駒の有無の反事実）" },
  "処理": [
    "SFEN の持ち駒の列を（枚数、駒文字）の並びへ展開し、手番側の歩の枚数を1つ増やす。無ければ1枚で足す",
    "盤面・手番・手数は変えず、持ち駒の列を組み直して SFEN から読み直す"
  ],
  "引数": { "position": "基準の局面" },
  "戻り値": { "edited": "持ち駒に歩を足した編集後の局面" },
  "エラー": { "std::invalid_argument": "SFEN が読めない" }
}
*/
Position with_added_hand_pawn(const Position& position) {
    std::istringstream in(position.to_sfen());
    std::string board;
    std::string side;
    std::string hands;
    std::string ply;
    in >> board >> side >> hands >> ply;

    const char piece = position.side_to_move() == Color::Black ? 'P' : 'p';
    // 持ち駒の列を、枚数と駒文字の組へ展開する。"-" は持ち駒が無いことを表す。
    std::vector<std::pair<int, char>> entries;
    if (hands != "-") {
        int count = 0;
        for (const char c : hands) {
            if (c >= '0' && c <= '9') {
                count = count * 10 + (c - '0');
                continue;
            }
            entries.emplace_back(count == 0 ? 1 : count, c);
            count = 0;
        }
    }
    bool found = false;
    for (auto& entry : entries) {
        if (entry.second == piece) {
            ++entry.first;
            found = true;
        }
    }
    if (!found) {
        entries.emplace_back(1, piece);
    }

    std::ostringstream rebuilt;
    for (const auto& entry : entries) {
        if (entry.first > 1) {
            rebuilt << entry.first;
        }
        rebuilt << entry.second;
    }
    const std::string text = rebuilt.str();
    return Position::from_sfen(board + ' ' + side + ' ' + (text.empty() ? std::string("-") : text) + ' ' + ply);
}

} // namespace

/*
{
  "責務": { "precision": "合法と予測した手のうち、実際に合法だった割合を返す" },
  "戻り値": { "precision": "tp / (tp + fp)。分母が 0 なら 0" }
}
*/
double ConfusionCounts::precision() const noexcept {
    const std::size_t denominator = tp + fp;
    return denominator == 0 ? 0.0 : static_cast<double>(tp) / static_cast<double>(denominator);
}

/*
{
  "責務": { "recall": "実際に合法な手のうち、合法と予測できた割合を返す" },
  "戻り値": { "recall": "tp / (tp + fn)。分母が 0 なら 0" }
}
*/
double ConfusionCounts::recall() const noexcept {
    const std::size_t denominator = tp + fn;
    return denominator == 0 ? 0.0 : static_cast<double>(tp) / static_cast<double>(denominator);
}

/*
{
  "責務": { "illegal_rejection": "違法な手を違法と予測できた割合を返す" },
  "戻り値": { "rate": "tn / (tn + fp)。分母が 0 なら 0" }
}
*/
double ConfusionCounts::illegal_rejection() const noexcept {
    const std::size_t denominator = tn + fp;
    return denominator == 0 ? 0.0 : static_cast<double>(tn) / static_cast<double>(denominator);
}

/*
{
  "責務": { "action_category": "局面と行動から、評価に使う手の種類の名前を決める。Core の判定は使わない" },
  "引数": { "position": "局面", "action": "行動語彙の番号" },
  "戻り値": { "category": "手の種類の名前" }
}
*/
std::string action_category(const Position& position, ActionId action) {
    return category_for(position, own_unpromoted_pawn_files(position), action);
}

/*
{
  "責務": { "evaluate_legality": "未学習の局面で、合法性の予測と提案ヘッドの生の合法率を測る" },
  "処理": [
    "各局面で全行動語彙の合法性の確率を作り、環境の合法手と照合する（正解は評価の時だけ使う）",
    "提案ヘッドの softmax から draws 回サンプルし、環境の判定を数える（フォールバックは入れない）",
    "確率を10段に分け、各段の平均予測と実際の合法率の差から ECE を求める"
  ],
  "引数": {
    "net": "評価するネットワーク（更新しない）",
    "positions": "評価局面",
    "draws": "局面ごとの提案のサンプル数",
    "seed": "サンプルの乱数の種",
    "temperature": "提案の softmax の温度（正）"
  },
  "戻り値": { "report": "評価の集計" },
  "エラー": { "std::invalid_argument": "温度が 0 以下" }
}
*/
EvaluationReport evaluate_legality(const LegalityNetwork& net, const std::vector<Position>& positions,
                                   std::size_t draws, std::uint64_t seed, float temperature) {
    if (!(temperature > 0.0f)) {
        throw std::invalid_argument("evaluation temperature must be positive");
    }
    EvaluationReport report;
    report.positions = positions.size();
    std::mt19937_64 rng(seed);
    const std::size_t hidden = net.parameters().hidden;
    std::vector<float> pre(hidden);
    std::vector<double> scaled(kActionCount);
    std::array<double, 10> bin_probability_sum{};
    std::array<double, 10> bin_truth_sum{};
    std::array<std::size_t, 10> bin_count{};

    for (const Position& position : positions) {
        const std::vector<ActionId> legal = legal_action_ids(position);
        const std::vector<float> base = net.base_hidden(board_features(position));
        const std::array<bool, 9> own_files = own_unpromoted_pawn_files(position);
        for (std::size_t a = 0; a < kActionCount; ++a) {
            const auto id = static_cast<ActionId>(a);
            net.action_preactivation(base, id, pre.data());
            const double probability = sigmoid(net.legal_logit(pre.data()));
            scaled[a] = net.proposal_logit(pre.data()) / temperature;
            const bool truth = std::binary_search(legal.begin(), legal.end(), id);
            const bool predicted = probability > 0.5;
            ConfusionCounts& overall = report.overall;
            if (predicted && truth) {
                ++overall.tp;
            } else if (predicted) {
                ++overall.fp;
            } else if (truth) {
                ++overall.fn;
            } else {
                ++overall.tn;
            }
            ConfusionCounts& category = report.by_category[category_for(position, own_files, id)];
            if (predicted && truth) {
                ++category.tp;
            } else if (predicted) {
                ++category.fp;
            } else if (truth) {
                ++category.fn;
            } else {
                ++category.tn;
            }
            const auto bin = std::min<std::size_t>(static_cast<std::size_t>(probability * 10.0), 9);
            bin_probability_sum[bin] += probability;
            bin_truth_sum[bin] += truth ? 1.0 : 0.0;
            ++bin_count[bin];
        }

        // 提案ヘッドの softmax からの生の提案。Core の判定の bit だけを数える。
        double max_scaled = -1e300;
        for (double value : scaled) {
            max_scaled = std::max(max_scaled, value);
        }
        std::vector<double> cumulative(kActionCount);
        double total = 0.0;
        for (std::size_t a = 0; a < kActionCount; ++a) {
            total += std::exp(scaled[a] - max_scaled);
            cumulative[a] = total;
        }
        for (std::size_t draw = 0; draw < draws; ++draw) {
            const double target = std::uniform_real_distribution<double>(0.0, total)(rng);
            const auto it = std::upper_bound(cumulative.begin(), cumulative.end(), target);
            const auto id = static_cast<ActionId>(
                std::min<std::size_t>(static_cast<std::size_t>(it - cumulative.begin()), kActionCount - 1));
            ++report.proposal_draws;
            if (std::binary_search(legal.begin(), legal.end(), id)) {
                ++report.proposal_legal;
            }
        }
    }

    const double total_actions = static_cast<double>(kActionCount) * static_cast<double>(positions.size());
    double ece = 0.0;
    for (std::size_t bin = 0; bin < 10; ++bin) {
        if (bin_count[bin] == 0) {
            continue;
        }
        const auto n = static_cast<double>(bin_count[bin]);
        ece += (n / total_actions) * std::abs(bin_truth_sum[bin] / n - bin_probability_sum[bin] / n);
    }
    report.expected_calibration_error = ece;
    report.proposal_legality_rate = report.proposal_draws == 0 ? 0.0
                                                               : static_cast<double>(report.proposal_legal) /
                                                                     static_cast<double>(report.proposal_draws);
    return report;
}

/*
{
  "責務": { "counterfactual_suite": "ほぼ同一の局面対（手番側の歩を1枚足す）で合法性が反転する手に対する予測を検査する" },
  "処理": [
    "基準局面の空いた升（歩を置ける段）を乱数で選び、歩を1枚足した編集後の局面を作る",
    "両局面の環境の合法手の差（反転した手）を求め、両局面の予測が両方とも正しいかを数える"
  ],
  "引数": { "net": "評価するネットワーク", "bases": "基準局面の列", "seed": "編集位置の乱数の種" },
  "戻り値": { "report": "反転の集計" }
}
*/
CounterfactualReport counterfactual_suite(const LegalityNetwork& net, const std::vector<Position>& bases,
                                          std::uint64_t seed) {
    CounterfactualReport report;
    std::mt19937_64 rng(seed);
    const std::size_t hidden = net.parameters().hidden;
    std::vector<float> pre(hidden);
    const auto predicted_legal = [&](const Position& position, ActionId id) {
        const std::vector<float> base = net.base_hidden(board_features(position));
        net.action_preactivation(base, id, pre.data());
        return sigmoid(net.legal_logit(pre.data())) > 0.5;
    };
    for (const Position& base : bases) {
        // 手番側の歩を置ける空升を探す（黒は2段目以降、白は8段目までの升）。不正局面は除く。
        const bool black = base.side_to_move() == Color::Black;
        std::optional<Position> edited;
        for (int attempt = 0; attempt < 200 && !edited.has_value(); ++attempt) {
            const auto file = static_cast<std::uint8_t>(1 + std::uniform_int_distribution<int>(0, 8)(rng));
            const auto rank = static_cast<std::uint8_t>(1 + std::uniform_int_distribution<int>(0, 8)(rng));
            const bool allowed = black ? rank >= 2 : rank <= 8;
            if (allowed && base.at(Square{file, rank}).empty()) {
                // 歩の追加で相手の玉が取られる不正局面は、Core の合法手生成が扱えないため除く。
                Position candidate = with_added_pawn(base, file, rank);
                if (!opponent_king_capturable(candidate)) {
                    edited = candidate;
                }
            }
        }
        if (!edited.has_value()) {
            continue;
        }
        ++report.pairs;
        const std::vector<ActionId> before = legal_action_ids(base);
        const std::vector<ActionId> after = legal_action_ids(*edited);
        std::vector<ActionId> flipped;
        std::set_symmetric_difference(before.begin(), before.end(), after.begin(), after.end(),
                                      std::back_inserter(flipped));
        for (ActionId id : flipped) {
            ++report.flipped_actions;
            const bool legal_before = std::binary_search(before.begin(), before.end(), id);
            const bool legal_after = std::binary_search(after.begin(), after.end(), id);
            const bool correct_before = predicted_legal(base, id) == legal_before;
            const bool correct_after = predicted_legal(*edited, id) == legal_after;
            if (correct_before && correct_after) {
                ++report.correct;
            }
        }
    }
    report.accuracy = report.flipped_actions == 0
                          ? 0.0
                          : static_cast<double>(report.correct) / static_cast<double>(report.flipped_actions);
    return report;
}

/*
{
  "責務": { "counterfactual_hand_suite": "ほぼ同一の局面対（手番側の歩を持ち駒へ1枚足す）で合法性が反転する手に対する予測を検査する" },
  "処理": [
    "各基準局面の持ち駒に手番側の歩を1枚足した編集後の局面を作る（盤面は変えないので不正局面にならない）",
    "両局面の環境の合法手の差（反転した手）を求め、両局面の予測が両方とも正しいかを数える"
  ],
  "引数": { "net": "評価するネットワーク", "bases": "基準局面の列" },
  "戻り値": { "report": "反転の集計" }
}
*/
CounterfactualReport counterfactual_hand_suite(const LegalityNetwork& net, const std::vector<Position>& bases) {
    CounterfactualReport report;
    const std::size_t hidden = net.parameters().hidden;
    std::vector<float> pre(hidden);
    const auto predicted_legal = [&](const Position& position, ActionId id) {
        const std::vector<float> base = net.base_hidden(board_features(position));
        net.action_preactivation(base, id, pre.data());
        return sigmoid(net.legal_logit(pre.data())) > 0.5;
    };
    for (const Position& base : bases) {
        const Position edited = with_added_hand_pawn(base);
        ++report.pairs;
        const std::vector<ActionId> before = legal_action_ids(base);
        const std::vector<ActionId> after = legal_action_ids(edited);
        std::vector<ActionId> flipped;
        std::set_symmetric_difference(before.begin(), before.end(), after.begin(), after.end(),
                                      std::back_inserter(flipped));
        for (ActionId id : flipped) {
            ++report.flipped_actions;
            const bool legal_before = std::binary_search(before.begin(), before.end(), id);
            const bool legal_after = std::binary_search(after.begin(), after.end(), id);
            const bool correct_before = predicted_legal(base, id) == legal_before;
            const bool correct_after = predicted_legal(edited, id) == legal_after;
            if (correct_before && correct_after) {
                ++report.correct;
            }
        }
    }
    report.accuracy = report.flipped_actions == 0
                          ? 0.0
                          : static_cast<double>(report.correct) / static_cast<double>(report.flipped_actions);
    return report;
}

/*
{
  "責務": { "rare_rule_coverage":"局面集合に、成り・歩打ち・二歩・行き所のない駒の打ち候補が現れるかを数える" },
  "処理": [
    "環境の合法手から、成りと歩打ちの合法手が現れる局面を数える",
    "手番側の持ち駒から、二歩候補と行き所のない駒の打ち候補を空升について数える"
  ],
  "引数": { "positions": "数える局面の列" },
  "戻り値": { "coverage": "規則ごとの局面数と被覆数" }
}
*/
RareRuleCoverage rare_rule_coverage(const std::vector<Position>& positions) {
    RareRuleCoverage coverage;
    coverage.total = 4;
    for (const Position& position : positions) {
        bool promotion_legal = false;
        bool drop_pawn_legal = false;
        const std::array<bool, 9> legal_own_files = own_unpromoted_pawn_files(position);
        for (ActionId id : legal_action_ids(position)) {
            const std::string category = category_for(position, legal_own_files, id);
            promotion_legal = promotion_legal || category == "promotion";
            drop_pawn_legal = drop_pawn_legal || category == "drop_pawn";
        }
        const std::array<bool, 9> own_files = own_unpromoted_pawn_files(position);
        const auto& hand = position.side_to_move() == Color::Black ? position.hands().black : position.hands().white;
        const bool black = position.side_to_move() == Color::Black;
        bool nifu_blocked = false;
        bool dead_piece_blocked = false;
        if (hand[0] > 0 || hand[1] > 0 || hand[2] > 0) {
            for (std::uint8_t file = 1; file <= 9; ++file) {
                for (std::uint8_t rank = 1; rank <= 9; ++rank) {
                    if (!position.at(Square{file, rank}).empty()) {
                        continue;
                    }
                    // 歩の二歩候補。空升で、同じ筋に手番側の歩がある。
                    if (hand[0] > 0 && own_files[file - 1]) {
                        nifu_blocked = true;
                    }
                    // 歩と香の行き所なし（最終段）、桂の行き所なし（最終2段）。
                    const bool last_rank = black ? rank == 1 : rank == 9;
                    const bool last_two = black ? rank <= 2 : rank >= 8;
                    if ((hand[0] > 0 || hand[1] > 0) && last_rank) {
                        dead_piece_blocked = true;
                    }
                    if (hand[2] > 0 && last_two) {
                        dead_piece_blocked = true;
                    }
                }
            }
        }
        const std::array<std::pair<const char*, bool>, 4> flags{{
            {"promotion_legal", promotion_legal},
            {"drop_pawn_legal", drop_pawn_legal},
            {"nifu_blocked", nifu_blocked},
            {"dead_piece_blocked", dead_piece_blocked},
        }};
        for (const auto& [name, present] : flags) {
            if (present) {
                ++coverage.counts[name];
            }
        }
    }
    coverage.covered = coverage.counts.size();
    return coverage;
}

/*
{
  "責務": { "summarize_play": "開始局面と指し手の列から振る舞いの指標を数える" },
  "処理": [
    "各手について、取る・成る・打つ・玉を動かすを判定し、適用して次の局面へ進む",
    "各局面の手数を除く SFEN の出現回数を数え、2回目以降を繰り返しとする"
  ],
  "引数": { "start": "開始局面", "moves": "指された手の列（合法であること）" },
  "戻り値": { "metrics": "振る舞いの指標" },
  "補足": ["観測専用。学習の報酬や Elo の入力には使わない（Issue #318）"]
}
*/
PlayMetrics summarize_play(const Position& start, const std::vector<Move>& moves) {
    PlayMetrics metrics;
    std::map<std::string, std::size_t> seen;
    Position position = start;
    seen[position_key(position)] = 1;
    for (const Move& move : moves) {
        ++metrics.plies;
        if (move.is_drop()) {
            ++metrics.drops;
        } else {
            if (position.at(*move.from).type == PieceType::King) {
                ++metrics.king_moves;
            }
            if (move.promote) {
                ++metrics.promotions;
            }
        }
        if (!position.at(move.to).empty()) {
            ++metrics.captures;
        }
        position = position.after_move(move);
        if (++seen[position_key(position)] == 2) {
            ++metrics.repeated_positions;
        }
    }
    metrics.capture_rate =
        metrics.plies == 0 ? 0.0 : static_cast<double>(metrics.captures) / static_cast<double>(metrics.plies);
    return metrics;
}

} // namespace kadoka::shogi::tadashi
