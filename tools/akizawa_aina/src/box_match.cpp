#include "kadoka/akizawa/box_match.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::akizawa {

namespace {

// { 責務: [same_move: 2つの手が同じかを調べる], 引数: [a: 手] [b: 手], 戻り値: [同じなら true] }
bool same_move(const shogi::Move& a, const shogi::Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// { 責務: [color_name: 色の名前を返す], 引数: [color: 色], 戻り値: [black か white] }
const char* color_name(shogi::Color color) {
    return color == shogi::Color::Black ? "black" : "white";
}

} // namespace

// { 責務: [dataset_bucket_name: 区分名を返す], 引数: [bucket: 区分], 戻り値: [名前] }
const char* dataset_bucket_name(DatasetBucket bucket) noexcept {
    static constexpr const char* kNames[] = {"FUNAGAKOI_BASE",    "PACKING",         "BOXED",      "FAST_ATTACK",
                                             "HORIZONTAL_ATTACK", "ESCAPE_PRESSURE", "NO_EXIT",    "UNBOXING",
                                             "ESCAPED",           "REBOXING",        "DESCENDANT", "OUTSIDE_CONTROL"};
    return kNames[static_cast<std::size_t>(bucket)];
}

// { 責務: [classify_bucket: 優先順で区分を決める], 引数: [history: 局面列] [color: 色], 戻り値: [区分] }
DatasetBucket classify_bucket(std::span<const shogi::Position> history, shogi::Color color) {
    switch (classify_box_phase(history, color)) {
    case BoxPhase::Unboxing:
        return DatasetBucket::Unboxing;
    case BoxPhase::Escaped:
        return DatasetBucket::Escaped;
    case BoxPhase::Reboxing:
        return DatasetBucket::Reboxing;
    case BoxPhase::Descendant:
        return DatasetBucket::Descendant;
    case BoxPhase::Current:
        break;
    }
    const shogi::Position& position = history.back();
    const BoxFeatures f = features_for(position, color);
    if (f.king_in_zone) {
        if (f.state == BoxState::NoExit) {
            return DatasetBucket::NoExit;
        }
        const BoxPressure p = analyze_box_pressure(position, color);
        if (p.side > 0 && p.side >= p.front) {
            return DatasetBucket::HorizontalAttack;
        }
        if (f.state == BoxState::Pressured) {
            return DatasetBucket::EscapePressure;
        }
    }
    if (attack_profile(position, color).active_silvers > 0 && position.ply() < 40) {
        return DatasetBucket::FastAttack;
    }
    if (f.king_in_zone) {
        return f.defenders >= 2 ? DatasetBucket::Boxed : DatasetBucket::Packing;
    }
    return f.state == BoxState::OpenRoom ? DatasetBucket::FunagakoiBase : DatasetBucket::OutsideControl;
}

// { 責務: [move_usi: USI 表記にする], 引数: [move: 手], 戻り値: [文字列] }
std::string move_usi(const shogi::Move& move) {
    const auto square = [](shogi::Square s) {
        return std::string{static_cast<char>('0' + s.file), static_cast<char>('a' + s.rank - 1)};
    };
    if (!move.from) {
        static constexpr char kDrop[] = " PLNSGBR";
        return std::string{kDrop[static_cast<std::size_t>(move.drop_piece)], '*'} + square(move.to);
    }
    return square(*move.from) + square(move.to) + (move.promote ? "+" : "");
}

// { 責務: [play_game: 対局を進める], 引数: [black/white: 対局者] [start: 開始] [limits: 制限] [max_plies: 上限], 戻り値: [棋譜] }
GameRecord play_game(shogi::Engine& black, shogi::Engine& white, const shogi::Position& start,
                     const shogi::SearchLimits& limits, int max_plies) {
    GameRecord record;
    record.positions.push_back(start);
    for (int ply = 0; ply < max_plies; ++ply) {
        const shogi::Position current = record.positions.back();
        const bool black_turn = current.side_to_move() == shogi::Color::Black;
        const auto legal = shogi::generate_legal_moves(current);
        if (legal.empty()) {
            record.winner = black_turn ? -1 : 1;
            record.reason = "no_legal_moves";
            return record;
        }
        shogi::Engine& engine = black_turn ? black : white;
        const shogi::SearchResult result = engine.search(shogi::SearchRequest{current, limits, {record.positions}});
        const bool legal_move = result.action == shogi::EngineAction::Move &&
                                std::any_of(legal.begin(), legal.end(),
                                            [&](const shogi::Move& m) { return same_move(m, result.best_move); });
        if (!legal_move) {
            record.winner = black_turn ? -1 : 1;
            record.reason = result.action == shogi::EngineAction::Resign ? "resign" : "illegal_move";
            return record;
        }
        record.moves.push_back(result.best_move);
        const shogi::Position next = current.after_move(result.best_move);
        record.positions.push_back(next);
        if (std::count_if(record.positions.begin(), record.positions.end(),
                          [&](const shogi::Position& p) { return shogi::detail::same_position(p, next); }) >= 4) {
            record.reason = "repetition";
            return record;
        }
    }
    record.reason = "max_plies";
    return record;
}

// { 責務: [descendant_records: 対象の手番ごとに1行を作る], 引数: [record: 棋譜] [color: 色] [seed: seed], 戻り値: [JSONL] }
std::vector<std::string> descendant_records(const GameRecord& record, shogi::Color color, std::uint64_t seed) {
    std::vector<std::string> out;
    for (std::size_t i = 0; i < record.moves.size(); ++i) {
        if (record.positions[i].side_to_move() != color) {
            continue;
        }
        const std::span<const shogi::Position> history(record.positions.data(), i + 1);
        const int result = color == shogi::Color::Black ? record.winner : -record.winner;
        out.push_back("{\"sfen\":\"" + record.positions[i].to_sfen() + "\",\"color\":\"" + color_name(color) +
                      "\",\"bucket\":\"" + dataset_bucket_name(classify_bucket(history, color)) + "\",\"move\":\"" +
                      move_usi(record.moves[i]) + "\",\"result\":" + std::to_string(result) + ",\"end\":\"" +
                      record.reason + "\",\"seed\":" + std::to_string(seed) + "}");
    }
    return out;
}

// { 責務: [run_box_benchmark: 先後入れ替えで集計する], 引数: [subject/opponent: 対局者] [openings: 開始局面] [limits: 制限] [max_plies: 上限], 戻り値: [指標] }
BoxMetrics run_box_benchmark(shogi::Engine& subject, shogi::Engine& opponent, std::span<const shogi::Position> openings,
                             const shogi::SearchLimits& limits, int max_plies) {
    BoxMetrics m;
    for (const shogi::Position& start : openings) {
        for (const shogi::Color color : {shogi::Color::Black, shogi::Color::White}) {
            const bool black = color == shogi::Color::Black;
            const GameRecord game =
                play_game(black ? subject : opponent, black ? opponent : subject, start, limits, max_plies);
            const int result = black ? game.winner : -game.winner;
            ++m.games;
            ++(result > 0 ? m.wins : result < 0 ? m.losses : m.draws);
            bool built = false;
            bool escaped = false;
            for (std::size_t i = 0; i < game.positions.size(); ++i) {
                const BoxFeatures f = features_for(game.positions[i], color);
                if (!built && f.king_in_zone && f.defenders >= 2) {
                    built = true;
                    ++m.box_adoption;
                    m.completion_ply_sum += static_cast<std::int64_t>(i);
                }
                m.no_exit_incidents += f.state == BoxState::NoExit ? 1 : 0;
                escaped = escaped || classify_box_phase({game.positions.data(), i + 1}, color) == BoxPhase::Escaped;
            }
            m.successful_escapes += escaped ? 1 : 0;
        }
    }
    return m;
}

// { 責務: [box_detail_json: 詳細を JSON にする], 引数: [history: 局面列] [color: 色], 戻り値: [JSON] }
std::string box_detail_json(std::span<const shogi::Position> history, shogi::Color color) {
    if (history.empty()) {
        throw std::invalid_argument("box detail history must not be empty");
    }
    const shogi::Position& position = history.back();
    const BoxFeatures f = features_for(position, color);
    const BoxPressure p = analyze_box_pressure(position, color);
    const EscapeGraph graph = build_escape_graph(position, color);
    std::string out = std::string("{\"color\":\"") + color_name(color) + "\",\"timeline\":[";
    for (std::size_t i = 0; i < history.size(); ++i) {
        out += std::string(i == 0 ? "\"" : ",\"") + box_state_name(features_for(history[i], color).state) + "\"";
    }
    out += std::string("],\"phase\":\"") + box_phase_name(classify_box_phase(history, color)) +
           "\",\"affinity\":" + std::to_string(box_utility(f)) + ",\"escape_graph\":\"";
    // 81升を S(安全) B(準備で開く) C(閉) の文字列にする。添字は (段-1)*9+(筋-1)
    for (const EscapeNodeKind kind : graph.kinds) {
        out += kind == EscapeNodeKind::Safe ? 'S' : kind == EscapeNodeKind::Blocked ? 'B' : 'C';
    }
    out += "\",\"escape_volume\":" + std::to_string(k_step_escape_volume(graph, kEscapeHorizonDefault)) +
           ",\"bottleneck\":" + std::to_string(p.escape_bottleneck) +
           ",\"pressure\":{\"front\":" + std::to_string(p.front) + ",\"side\":" + std::to_string(p.side) +
           ",\"back\":" + std::to_string(p.back) + ",\"attackers\":" + std::to_string(p.attacker_count) +
           ",\"mating_net_risk\":" + std::to_string(p.mating_net_risk) +
           "},\"defender_lock_cost\":" + std::to_string(defender_lock_cost(defender_lock_terms(position, color))) +
           ",\"immobile_defenders\":" + std::to_string(f.immobile_defenders) +
           ",\"attack_compatibility\":" + std::to_string(attack_compatibility(attack_profile(position, color))) + "}";
    return out;
}

} // namespace kadoka::akizawa
