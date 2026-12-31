#include "kadoka/akizawa/box_analysis.hpp"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace kadoka::akizawa {

namespace {

// { 責務: [square_at: 0..80 の番号を升にする], 引数: [index: 番号], 戻り値: [升] }
shogi::Square square_at(std::size_t index) {
    return {static_cast<std::uint8_t>(index % 9U + 1U), static_cast<std::uint8_t>(index / 9U + 1U)};
}

// { 責務: [distance: 2升の玉の手数の距離を返す], 引数: [a: 升] [b: 升], 戻り値: [距離] }
int distance(shogi::Square a, shogi::Square b) {
    return std::max(std::abs(int{a.file} - int{b.file}), std::abs(int{a.rank} - int{b.rank}));
}

// { 責務: [king_of: 指定の色の玉の升を探す], 引数: [position: 局面] [color: 色], 戻り値: [升。無ければ空] }
std::optional<shogi::Square> king_of(const shogi::Position& position, shogi::Color color) {
    for (std::size_t i = 0; i < 81; ++i) {
        const shogi::Piece& piece = position.at(square_at(i));
        if (piece.type == shogi::PieceType::King && piece.color == color) {
            return square_at(i);
        }
    }
    return std::nullopt;
}

// { 責務: [moves_from: 指定の升からの手の数を返す], 引数: [moves: 手の一覧] [from: 升], 戻り値: [手の数] }
int moves_from(const std::vector<shogi::Move>& moves, shogi::Square from) {
    return static_cast<int>(
        std::count_if(moves.begin(), moves.end(), [&](const shogi::Move& m) { return m.from && *m.from == from; }));
}

// { 責務: [rank_advance: from から to が色の前方向へ進む段数を返す], 引数: [color: 色] [from: 升] [to: 升], 戻り値: [正なら前] }
int rank_advance(shogi::Color color, shogi::Square from, shogi::Square to) {
    return color == shogi::Color::Black ? int{from.rank} - int{to.rank} : int{to.rank} - int{from.rank};
}

// { 責務: [is_guard: 金銀かを調べる], 引数: [piece: 駒], 戻り値: [金か銀なら true] }
bool is_guard(const shogi::Piece& piece) {
    return piece.type == shogi::PieceType::Gold || piece.type == shogi::PieceType::Silver;
}

} // namespace

// { 責務: [with_side_to_move: SFEN の手番の欄を置き換えて読み直す], 引数: [position: 局面] [color: 手番], 戻り値: [局面] }
shogi::Position with_side_to_move(const shogi::Position& position, shogi::Color color) {
    if (position.side_to_move() == color) {
        return position;
    }
    std::string sfen = position.to_sfen();
    sfen[sfen.find(' ') + 1] = color == shogi::Color::Black ? 'b' : 'w';
    return shogi::Position::from_sfen(sfen);
}

// { 責務: [legal_moves_for: 玉を取る手と自玉を危険にする手を除く], 引数: [position: 局面] [color: 色], 戻り値: [手] }
std::vector<shogi::Move> legal_moves_for(const shogi::Position& position, shogi::Color color) {
    const shogi::Position view = with_side_to_move(position, color);
    std::vector<shogi::Move> out;
    for (const shogi::Move& move : shogi::generate_pseudo_legal_moves(view)) {
        if (view.at(move.to).type != shogi::PieceType::King && !shogi::is_in_check(view.after_move(move), color)) {
            out.push_back(move);
        }
    }
    return out;
}

// { 責務: [features_for: 手番を合わせて特徴量を抽出する], 引数: [position: 局面] [color: 色], 戻り値: [特徴量] }
BoxFeatures features_for(const shogi::Position& position, shogi::Color color) {
    const shogi::Position view = with_side_to_move(position, color);
    return extract_box_features(view, legal_moves_for(view, color));
}

// { 責務: [build_escape_graph: 81升の種類と8近傍の辺を作る], 引数: [position: 局面] [color: 玉の色], 戻り値: [graph] }
EscapeGraph build_escape_graph(const shogi::Position& position, shogi::Color color) {
    EscapeGraph graph;
    const auto king = king_of(position, color);
    if (!king) {
        return graph;
    }
    const auto moves = legal_moves_for(position, color);
    graph.kinds.assign(81, EscapeNodeKind::Closed);
    graph.adjacency.resize(81);
    for (std::size_t i = 0; i < 81; ++i) {
        const shogi::Square square = square_at(i);
        const shogi::Piece& piece = position.at(square);
        if (square == *king) {
            graph.start = i;
            graph.kinds[i] = EscapeNodeKind::Safe;
        } else if (!shogi::is_square_attacked(position, square, shogi::opposite(color))) {
            if (piece.empty() || piece.color != color) {
                graph.kinds[i] = EscapeNodeKind::Safe;
            } else if (moves_from(moves, square) > 0) {
                graph.kinds[i] = EscapeNodeKind::Blocked;
            }
        }
        for (std::size_t j = 0; j < 81; ++j) {
            if (distance(square, square_at(j)) == 1) {
                graph.adjacency[i].push_back(j);
            }
        }
    }
    return graph;
}

// { 責務: [dead_end_probability: 行き止まりの隣接安全升の割合を返す], 引数: [graph: graph], 戻り値: [0..1] }
double dead_end_probability(const EscapeGraph& graph) noexcept {
    if (graph.start >= graph.adjacency.size()) {
        return 1.0;
    }
    const auto& near = graph.adjacency[graph.start];
    const auto is_near = [&](std::size_t v) { return std::find(near.begin(), near.end(), v) != near.end(); };
    int safe = 0;
    int dead = 0;
    for (const std::size_t u : near) {
        if (u >= graph.kinds.size() || u >= graph.adjacency.size() || graph.kinds[u] != EscapeNodeKind::Safe) {
            continue;
        }
        ++safe;
        const bool onward = std::any_of(graph.adjacency[u].begin(), graph.adjacency[u].end(), [&](std::size_t v) {
            return v < graph.kinds.size() && v != graph.start && !is_near(v) && graph.kinds[v] == EscapeNodeKind::Safe;
        });
        dead += onward ? 0 : 1;
    }
    return safe == 0 ? 1.0 : static_cast<double>(dead) / safe;
}

// { 責務: [analyze_box_pressure: 相手番の局面の合法手から圧力を数える], 引数: [position: 局面] [color: 守る色], 戻り値: [圧力] }
BoxPressure analyze_box_pressure(const shogi::Position& position, shogi::Color color) {
    BoxPressure out;
    const auto king = king_of(position, color);
    if (!king) {
        return out;
    }
    const shogi::Color enemy = shogi::opposite(color);
    int attacked = 0;
    int defenders = 0;
    for (std::size_t i = 0; i < 81; ++i) {
        const shogi::Square square = square_at(i);
        if (distance(square, *king) != 1) {
            continue;
        }
        const shogi::Piece& piece = position.at(square);
        defenders += (!piece.empty() && piece.color == color && is_guard(piece)) ? 1 : 0;
        if (shogi::is_square_attacked(position, square, enemy)) {
            ++attacked;
            const int advance = rank_advance(color, *king, square);
            (advance > 0 ? out.front : advance < 0 ? out.back : out.side) += 1;
        }
    }
    std::set<std::size_t> attackers;
    for (const shogi::Move& move : legal_moves_for(position, enemy)) {
        if (!move.from || distance(move.to, *king) > 1) {
            continue;
        }
        attackers.insert((move.from->rank - 1U) * 9U + move.from->file - 1U);
        const shogi::Piece& target = position.at(move.to);
        out.sacrifice_potential += (!target.empty() && target.color == color && is_guard(target)) ? 1 : 0;
    }
    out.attacker_count = static_cast<int>(attackers.size());
    for (int type = static_cast<int>(shogi::PieceType::Pawn); type <= static_cast<int>(shogi::PieceType::Rook);
         ++type) {
        out.sacrifice_potential += position.hand_count(enemy, static_cast<shogi::PieceType>(type));
    }
    const EscapeGraph graph = build_escape_graph(position, color);
    out.escape_bottleneck = bottleneck_width(graph, kEscapeHorizonDefault);
    out.defender_overload = std::max(0, attacked - defenders);
    const int risk = 10 * attacked + 8 * out.attacker_count + 3 * std::min(out.sacrifice_potential, 5) +
                     (is_dead_end(graph, kEscapeHorizonDefault) ? 30 : 0) +
                     static_cast<int>(10.0 * dead_end_probability(graph)); // 仮の重み #340
    // 相手の利きも攻め駒も無い局面は、狭いだけでは詰み網としない
    out.mating_net_risk = (attacked == 0 && out.attacker_count == 0) ? 0 : std::min(risk, 100);
    return out;
}

// { 責務: [defender_lock_terms: 玉の隣の金銀の動きから4項を数える], 引数: [position: 局面] [color: 色], 戻り値: [4項] }
DefenderLockTerms defender_lock_terms(const shogi::Position& position, shogi::Color color) {
    DefenderLockTerms out;
    const auto king = king_of(position, color);
    if (!king) {
        return out;
    }
    const auto moves = legal_moves_for(position, color);
    int own_near = 0;
    for (std::size_t i = 0; i < 81; ++i) {
        const shogi::Square square = square_at(i);
        const shogi::Piece& piece = position.at(square);
        if (distance(square, *king) != 1 || piece.empty() || piece.color != color) {
            continue;
        }
        ++own_near;
        if (!is_guard(piece)) {
            continue;
        }
        const bool forward = std::any_of(moves.begin(), moves.end(), [&](const shogi::Move& m) {
            return m.from && *m.from == square && rank_advance(color, square, m.to) > 0;
        });
        out.lost_attack_options += forward ? 0 : 1;
        out.lost_redeployment += moves_from(moves, square) <= 1 ? 1 : 0;
        out.future_escape_obstruction += shogi::is_square_attacked(position, square, shogi::opposite(color)) ? 0 : 1;
    }
    out.congestion = std::max(0, own_near - 2);
    return out;
}

// { 責務: [attack_profile: 銀・飛角の準備と敵陣へ届く手を数える], 引数: [position: 局面] [color: 色], 戻り値: [攻撃資源] }
AttackProfile attack_profile(const shogi::Position& position, shogi::Color color) {
    AttackProfile out;
    const auto moves = legal_moves_for(position, color);
    for (std::size_t i = 0; i < 81; ++i) {
        const shogi::Square square = square_at(i);
        const shogi::Piece& piece = position.at(square);
        if (piece.empty() || piece.color != color) {
            continue;
        }
        const bool back = color == shogi::Color::Black ? square.rank >= 8 : square.rank <= 2;
        out.active_silvers += (piece.type == shogi::PieceType::Silver && !back) ? 1 : 0;
        if (piece.type == shogi::PieceType::Rook || piece.type == shogi::PieceType::Dragon) {
            out.rook_ready = out.rook_ready || moves_from(moves, square) >= 3;
        }
        if (piece.type == shogi::PieceType::Bishop || piece.type == shogi::PieceType::Horse) {
            out.bishop_ready = out.bishop_ready || moves_from(moves, square) >= 3;
        }
    }
    out.rook_ready = out.rook_ready || position.hand_count(color, shogi::PieceType::Rook) > 0;
    out.bishop_ready = out.bishop_ready || position.hand_count(color, shogi::PieceType::Bishop) > 0;
    for (const shogi::Move& move : moves) {
        const bool enemy_camp = color == shogi::Color::Black ? move.to.rank <= 3 : move.to.rank >= 7;
        out.initiative += (move.from && enemy_camp) ? 1 : 0;
    }
    out.initiative = std::min(out.initiative, 6);
    const auto king = king_of(position, color);
    if (king && position.ply() < 40) {
        const bool zone = color == shogi::Color::Black ? king->rank >= 8 && (king->file == 6 || king->file == 7)
                                                       : king->rank <= 2 && (king->file == 4 || king->file == 3);
        out.tempo = zone ? 1 : 0;
    }
    return out;
}

// { 責務: [attack_compatibility: 攻撃資源の重み和を返す], 引数: [profile: 資源], 戻り値: [0..80] }
int attack_compatibility(const AttackProfile& profile) noexcept {
    const int score = 15 * profile.active_silvers + (profile.rook_ready ? 15 : 0) + (profile.bishop_ready ? 10 : 0) +
                      5 * profile.initiative + 10 * profile.tempo; // 仮の重み #340
    return std::min(score, 80);
}

// { 責務: [unbox_terms: 指し手の前後の差から6項を作る], 引数: [position: 局面] [move: 手], 戻り値: [6項] }
UnboxTerms unbox_terms(const shogi::Position& position, const shogi::Move& move) {
    const shogi::Color own = position.side_to_move();
    const shogi::Position after = position.after_move(move);
    const BoxFeatures f0 = features_for(position, own);
    const BoxFeatures f1 = features_for(after, own);
    const int risk0 = analyze_box_pressure(position, own).mating_net_risk;
    const int risk1 = analyze_box_pressure(after, own).mating_net_risk;
    UnboxTerms out; // 以下の重みは仮の値 #340
    out.survival_gain = std::max(0, risk0 - risk1);
    out.escape_volume_gain = 5 * std::max(0, f1.escape_volume - f0.escape_volume);
    out.defender_activation = 15 * std::max(0, f0.immobile_defenders - f1.immobile_defenders);
    out.counterattack_gain = 10 * std::max(0, f1.active_attackers - f0.active_attackers);
    out.immediate_safety_loss = 15 * std::max(0, f1.pressure - f0.pressure) +
                                40 * std::max(0, f0.defenders - f1.defenders) + std::max(0, risk1 - risk0);
    out.tempo_cost = 10;
    return out;
}

// { 責務: [box_phase_name: 表示名を返す], 引数: [phase: 状態], 戻り値: [名前] }
const char* box_phase_name(BoxPhase phase) noexcept {
    switch (phase) {
    case BoxPhase::Current:
        return "current";
    case BoxPhase::Unboxing:
        return "unboxing";
    case BoxPhase::Escaped:
        return "escaped";
    case BoxPhase::Reboxing:
        return "reboxing";
    case BoxPhase::Descendant:
        return "descendant";
    }
    return "unknown";
}

// { 責務: [classify_box_phase: 箱に入った・出た・作った履歴を順に追う], 引数: [history: 局面列] [color: 色], 戻り値: [状態] }
BoxPhase classify_box_phase(std::span<const shogi::Position> history, shogi::Color color) {
    bool entered = false;
    bool left = false;
    bool built = false;
    BoxPhase phase = BoxPhase::Current;
    for (const shogi::Position& position : history) {
        const auto king = king_of(position, color);
        if (!king) {
            phase = BoxPhase::Current;
            continue;
        }
        const BoxFeatures f = features_for(position, color);
        phase = BoxPhase::Current;
        if (f.king_in_zone) {
            if (left) {
                phase = BoxPhase::Reboxing;
            } else if (built && f.defenders < 2) {
                phase = BoxPhase::Descendant;
            }
            entered = true;
            built = built || f.defenders >= 2;
        } else if (entered) {
            left = true;
            const int file0 = color == shogi::Color::Black ? 6 : 3;
            const int rank0 = color == shogi::Color::Black ? 8 : 1;
            const int df = std::max({file0 - int{king->file}, int{king->file} - file0 - 1, 0});
            const int dr = std::max({rank0 - int{king->rank}, int{king->rank} - rank0 - 1, 0});
            phase = std::max(df, dr) <= 1 ? BoxPhase::Unboxing : BoxPhase::Escaped;
        }
    }
    return phase;
}

} // namespace kadoka::akizawa
