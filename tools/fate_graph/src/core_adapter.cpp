#include "kadoka/fate/core_adapter.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <optional>
#include <stdexcept>
#include <tuple>

namespace kadoka::fate {
namespace {

using shogi::Color;
using shogi::Move;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

// 壊す費用の下限（0 除算に近い臨界度の膨張を防ぐ。#387 仮の値）
constexpr double kBaseDestroyCost = 0.1; // #387
// どの合法手でも壊せない前提の費用（#387 仮の値）
constexpr double kUnreachableDestroyCost = 10.0; // #387

// { "責務": { "value_of": "露出費用と駒得の判定に使う駒の価値（歩=1、#387 仮の値）を返す" } }
double value_of(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return 1.0;
    case PieceType::Lance:
    case PieceType::Knight:
        return 3.0;
    case PieceType::Silver:
        return 5.0;
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 6.0;
    case PieceType::Bishop:
        return 8.0;
    case PieceType::Rook:
        return 10.0;
    case PieceType::Horse:
        return 11.0;
    case PieceType::Dragon:
        return 13.0;
    default:
        return 0.0;
    }
}

// { "責務": { "square_at": "筋と段の数値からマスを作る" } }
Square square_at(int file, int rank) {
    return Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
}

// { "責務": { "king_square": "指定側の玉のマスを返す。無ければ空" } }
std::optional<Square> king_square(const Position& position, Color color) {
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const auto piece = position.at(square_at(file, rank));
            if (piece.type == PieceType::King && piece.color == color) {
                return square_at(file, rank);
            }
        }
    }
    return std::nullopt;
}

// { "責務": { "pass_turn": "手番だけを入れ替えた局面を返す。手番側に王手がある場合は空" } }
std::optional<Position> pass_turn(const Position& position) {
    if (shogi::is_in_check(position, position.side_to_move())) {
        return std::nullopt;
    }
    std::string sfen = position.to_sfen();
    const auto space = sfen.find(' ');
    sfen[space + 1] = sfen[space + 1] == 'b' ? 'w' : 'b';
    return Position::from_sfen(sfen);
}

// { "責務": { "same_move": "2つの指し手が同じかを返す" } }
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// { "責務": { "escape_count": "自玉が逃げられる隣接マス（味方の駒がなく相手の利きもない）の数を返す" } }
int escape_count(const Position& position, Color defender) {
    const auto king = king_square(position, defender);
    if (!king) {
        return 0;
    }
    int count = 0;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            const Square to = square_at(king->file + df, king->rank + dr);
            if ((df == 0 && dr == 0) || !to.valid()) {
                continue;
            }
            const auto piece = position.at(to);
            if ((piece.empty() || piece.color != defender) &&
                !shogi::is_square_attacked(position, to, shogi::opposite(defender))) {
                ++count;
            }
        }
    }
    return count;
}

// { "責務": { "ray_reach": "飛角（成駒を含む）の直線の利きで届くマス数を返す" } }
int ray_reach(const Position& position, Square from) {
    const auto piece = position.at(from);
    const bool rook = piece.type == PieceType::Rook || piece.type == PieceType::Dragon;
    int count = 0;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            const bool straight = (df == 0) != (dr == 0);
            const bool diagonal = df != 0 && dr != 0;
            if (rook ? !straight : !diagonal) {
                continue;
            }
            for (Square to = square_at(from.file + df, from.rank + dr); to.valid();
                 to = square_at(to.file + df, to.rank + dr)) {
                const auto target = position.at(to);
                if (!target.empty() && target.color == piece.color) {
                    break;
                }
                ++count;
                if (!target.empty()) {
                    break;
                }
            }
        }
    }
    return count;
}

// { "責務": { "hanging": "着地した駒が取られるだけ（こちらの利きがあり相手の支えがない）かを返す" } }
bool hanging(const Position& after, Square to, Color mover) {
    return shogi::is_square_attacked(after, to, shogi::opposite(mover)) && !shogi::is_square_attacked(after, to, mover);
}

// { "責務": { "favorable": "事象が相手の悪手を前提にしないか（詰みか、着地の駒がただ取られでないか）を返す" } }
bool favorable(const Position& after, const Move& move, Color mover, const FutureEvent& event) {
    return event.type == FutureEventType::MateAttack || !hanging(after, move.to, mover);
}

// { "責務": { "replay": "筋を順に指し、最後の手の直前の局面を返す。指せなければ空" } }
std::optional<Position> replay(Position position, const ThreatLine& line,
                               std::vector<Position>* before_steps = nullptr) {
    for (std::size_t i = 0; i < line.size(); ++i) {
        if (position.side_to_move() != line[i].mover) {
            auto passed = pass_turn(position);
            if (!passed) {
                return std::nullopt;
            }
            position = *passed;
        }
        // 全合法手の生成は重いため、擬似合法手と指した後の王手で合法性を確かめる
        const auto legal = shogi::generate_pseudo_legal_moves(position);
        if (std::none_of(legal.begin(), legal.end(), [&](const Move& m) { return same_move(m, line[i].move); }) ||
            shogi::is_in_check(position.after_move(line[i].move), line[i].mover)) {
            return std::nullopt;
        }
        if (before_steps != nullptr) {
            before_steps->push_back(position);
        }
        if (i + 1 < line.size()) {
            position = position.after_move(line[i].move);
        }
    }
    return position;
}

// { "責務": { "reaches": "筋が指せて、最後の手で同じ事象が相手に有利な形で起きるかを返す" } }
bool reaches(const Position& start, const ThreatLine& line, const FutureEvent& event) {
    const auto last = replay(start, line);
    if (!last || line.empty()) {
        return false;
    }
    const auto& step = line.back();
    for (const auto& found : detect_future_events(*last, step.move)) {
        if (found.type == event.type && found.square == event.square) {
            return favorable(last->after_move(step.move), step.move, step.mover, found);
        }
    }
    return false;
}

// { "責務": { "step_prerequisites": "1手が必要とする前提を、現在の局面での成立有無を付けて列挙する" } }
std::vector<PrerequisiteKey> step_prerequisites(const Position& root, const Position& before, const Move& move,
                                                const FutureEvent* event) {
    const Color mover = before.side_to_move();
    const Color us = shogi::opposite(mover);
    const Position after = before.after_move(move);
    std::vector<PrerequisiteKey> keys;
    if (move.is_drop()) {
        keys.push_back({FateNodeType::MaterialResource, Square{}, move.drop_piece, mover,
                        root.hand_count(mover, move.drop_piece) > 0});
    } else {
        const Square from = *move.from;
        const auto piece = before.at(from);
        const auto now = root.at(from);
        keys.push_back(
            {FateNodeType::PiecePresence, from, piece.type, mover, now.type == piece.type && now.color == mover});
        const int df = move.to.file - from.file;
        const int dr = move.to.rank - from.rank;
        if (df == 0 || dr == 0 || std::abs(df) == std::abs(dr)) {
            const int sf = (df > 0) - (df < 0);
            const int sr = (dr > 0) - (dr < 0);
            for (Square s = square_at(from.file + sf, from.rank + sr); !(s == move.to);
                 s = square_at(s.file + sf, s.rank + sr)) {
                keys.push_back({FateNodeType::OpenLine, s, PieceType::None, mover, root.at(s).empty()});
            }
        }
    }
    const auto target = before.at(move.to);
    if (target.empty()) {
        keys.push_back({FateNodeType::PieceAbsence, move.to, PieceType::None, mover, root.at(move.to).empty()});
    } else {
        const auto now = root.at(move.to);
        keys.push_back(
            {FateNodeType::PiecePresence, move.to, target.type, us, now.type == target.type && now.color == us});
    }
    if (shogi::is_square_attacked(after, move.to, mover)) {
        keys.push_back({FateNodeType::SquareControl, move.to, PieceType::None, mover,
                        shogi::is_square_attacked(root, move.to, mover)});
    }
    if (move.promote) {
        keys.push_back({FateNodeType::PromotionAccess, move.to, PieceType::None, mover,
                        root.at(move.to).empty() || root.at(move.to).color == us});
    }
    if (event != nullptr &&
        (event->type == FutureEventType::MateAttack || event->type == FutureEventType::EscapeSquareRemoval)) {
        if (const auto king = king_square(root, us)) {
            keys.push_back({FateNodeType::KingEscapeRemoved, *king, PieceType::King, us, true});
        }
    }
    return keys;
}

// { "責務": { "holds": "こちらの候補手の後も、前提が盤面上で成立しているかを返す" } }
bool holds(const Position& after, const PrerequisiteKey& key) {
    const Color us = shogi::opposite(after.side_to_move());
    const bool blocking = key.type == FateNodeType::PieceAbsence || key.type == FateNodeType::OpenLine;
    if (!key.at_root) {
        return !blocking || after.at(key.square).empty() || after.at(key.square).color != us;
    }
    switch (key.type) {
    case FateNodeType::PiecePresence:
    case FateNodeType::KingEscapeRemoved: {
        const auto piece = after.at(key.square);
        return piece.type == key.piece && piece.color == key.owner;
    }
    case FateNodeType::PieceAbsence:
    case FateNodeType::OpenLine:
        return after.at(key.square).empty();
    case FateNodeType::PromotionAccess:
        return after.at(key.square).empty();
    case FateNodeType::SquareControl:
        return shogi::is_square_attacked(after, key.square, key.owner);
    case FateNodeType::MaterialResource:
        return after.hand_count(key.owner, key.piece) > 0;
    }
    return true;
}

// { "責務": { "exposure": "候補手で相手の利きに差し出す駒の損（取った駒を差し引く。歩=1）を返す" } }
double exposure(const Position& before, const Move& move, const Position& after) {
    if (!shogi::is_square_attacked(after, move.to, after.side_to_move())) {
        return 0.0;
    }
    return std::max(0.0, value_of(after.at(move.to).type) - value_of(before.at(move.to).type));
}

// { "責務": { "base_score_of": "着手後の局面を浅く探索し、こちら視点の評価（歩=1）を返す" } }
double base_score_of(const Position& after, const FateAnalysisConfig& config) {
    // 終局の判定は合法手生成を伴うため、王手の時だけ行う
    if (shogi::is_in_check(after, after.side_to_move()) &&
        shogi::adjudicate_terminal_position(after).status != shogi::TerminalPositionStatus::Ongoing) {
        return alpha_beta::kMateScore / 100.0;
    }
    const alpha_beta::MaterialEvaluator evaluator;
    alpha_beta::SearchOptions options;
    options.max_depth = config.base_depth;
    options.node_limit = config.base_node_limit;
    return -alpha_beta::AlphaBetaSearch(evaluator).search(after, options).score / 100.0;
}

} // namespace

std::vector<FutureEvent> detect_future_events(const Position& before, const Move& move) {
    const Color mover = before.side_to_move();
    const Color us = shogi::opposite(mover);
    const Position after = before.after_move(move);
    const auto king = king_square(before, us);
    const auto captured = before.at(move.to);
    const auto in_our_camp = [us](Square s) { return us == Color::Black ? s.rank >= 7 : s.rank <= 3; };
    std::vector<FutureEvent> events;
    // 危険の大きさは歩=1の固定表。実測まで仮の値（#387）
    const auto add = [&events](FutureEventType type, Square square, double damage) {
        events.push_back({type, square, damage});
    };
    // 詰みの判定は合法手生成を伴うため、王手の時だけ行う
    if (shogi::is_in_check(after, us) &&
        shogi::adjudicate_terminal_position(after).status == shogi::TerminalPositionStatus::Checkmate) {
        add(FutureEventType::MateAttack, move.to, 20.0); // #387
    }
    if (king && std::max(std::abs(move.to.file - king->file), std::abs(move.to.rank - king->rank)) <= 1) {
        add(FutureEventType::KingZoneInvasion, move.to, 4.0); // #387
    }
    if (!captured.empty() && value_of(captured.type) >= value_of(PieceType::Silver)) {
        add(FutureEventType::MajorMaterialGain, move.to, value_of(captured.type));
    }
    if (move.promote) {
        add(FutureEventType::Promotion, move.to, 3.0); // #387
    }
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const Square s = square_at(file, rank);
            const auto piece = before.at(s);
            const bool slider = piece.type == PieceType::Rook || piece.type == PieceType::Bishop ||
                                piece.type == PieceType::Horse || piece.type == PieceType::Dragon;
            if (slider && piece.color == mover && !(move.from && *move.from == s) &&
                ray_reach(after, s) >= ray_reach(before, s) + 2) {
                add(FutureEventType::LineOpening, s, 2.0); // #387
            }
        }
    }
    if (move.from && !in_our_camp(*move.from) && in_our_camp(move.to)) {
        add(FutureEventType::Breakthrough, move.to, 2.0); // #387
    }
    const bool king_head =
        king && move.to.file == king->file && move.to.rank == king->rank + (us == Color::Black ? -1 : 1);
    if (move.to == square_at(5, 5) || king_head) {
        add(FutureEventType::ImportantSquareOccupation, move.to, 1.0); // #387
    }
    if (king && escape_count(after, us) < escape_count(before, us)) {
        add(FutureEventType::EscapeSquareRemoval, *king, 2.0); // #387
    }
    return events;
}

std::vector<ThreatLine> collect_threat_lines(const Position& position, const std::function<bool()>& cancelled,
                                             std::size_t max_routes) {
    std::vector<ThreatLine> lines;
    // 事象の種類・マス・手数ごとの筋の数。上限に達した事象だけの筋は残さない
    std::map<std::tuple<FutureEventType, int, int, std::size_t>, std::size_t> counts;
    const auto take = [&](const std::vector<FutureEvent>& events, const Position& after, const Move& move, Color mover,
                          std::size_t length) {
        bool wanted = false;
        for (const auto& e : events) {
            if (favorable(after, move, mover, e)) {
                std::size_t& count = counts[{e.type, e.square.file, e.square.rank, length}];
                wanted = count < max_routes || wanted;
                ++count;
            }
        }
        return wanted;
    };
    const auto start = pass_turn(position);
    if (!start) {
        return lines;
    }
    const Color opponent = start->side_to_move();
    for (const Move& first : shogi::generate_legal_moves(*start)) {
        if (cancelled && cancelled()) {
            return {};
        }
        const Position next = start->after_move(first);
        const auto events = detect_future_events(*start, first);
        if (take(events, next, first, opponent, 1)) {
            lines.push_back({{opponent, first}});
        }
        const auto again = pass_turn(next);
        if (!again || (first.from && hanging(next, first.to, opponent))) {
            continue;
        }
        for (const Move& second : shogi::generate_legal_moves(*again)) {
            const auto later = detect_future_events(*again, second);
            const Position end = again->after_move(second);
            if (take(later, end, second, opponent, 2)) {
                lines.push_back({{opponent, first}, {opponent, second}});
            }
        }
    }
    return lines;
}

FateAnalysis analyze_fate(const Position& position, const std::vector<ThreatLine>& lines,
                          const FateAnalysisConfig& config, const std::function<bool()>& cancelled) {
    if (config.top_k == 0 || config.max_fate_nodes == 0 || config.max_routes == 0 || config.base_depth < 1) {
        throw std::invalid_argument("top_k・max_fate_nodes・max_routes・base_depth は1以上であること");
    }
    FateAnalysis out;

    // 事象ごとに、最短手数の筋と、その筋の前提をまとめる
    struct Route {
        std::vector<PrerequisiteKey> early; // 先行手の前提
        std::vector<PrerequisiteKey> last;  // 事象の手の前提
    };
    struct Goal {
        FateGoalRoute data;
        std::vector<Route> routes;
    };
    std::vector<Goal> goals;
    for (const auto& line : lines) {
        if (cancelled && cancelled()) {
            out.cancelled = true;
            return out;
        }
        if (line.empty()) {
            continue;
        }
        std::vector<Position> before;
        if (!replay(position, line, &before)) {
            continue;
        }
        const auto& step = line.back();
        const Position after = before.back().after_move(step.move);
        for (const auto& event : detect_future_events(before.back(), step.move)) {
            if (step.mover == position.side_to_move() || !favorable(after, step.move, step.mover, event)) {
                continue;
            }
            auto found = std::find_if(goals.begin(), goals.end(), [&](const Goal& g) {
                return g.data.event.type == event.type && g.data.event.square == event.square;
            });
            if (found == goals.end()) {
                goals.push_back({{event, {}}, {}});
                found = goals.end() - 1;
            } else if (line.size() > found->data.routes.front().size()) {
                continue;
            } else if (line.size() < found->data.routes.front().size()) {
                found->data.routes.clear();
                found->routes.clear();
            }
            found->data.event.damage = std::max(found->data.event.damage, event.damage);
            if (found->data.routes.size() >= config.max_routes) {
                continue;
            }
            found->data.routes.push_back(line);
            Route route;
            for (std::size_t i = 0; i + 1 < line.size(); ++i) {
                if (line[i].mover == step.mover) {
                    const auto keys = step_prerequisites(position, before[i], line[i].move, nullptr);
                    route.early.insert(route.early.end(), keys.begin(), keys.end());
                }
            }
            route.last = step_prerequisites(position, before.back(), step.move, &event);
            found->routes.push_back(std::move(route));
        }
    }
    std::stable_sort(goals.begin(), goals.end(), [](const Goal& a, const Goal& b) {
        if (a.data.event.damage != b.data.event.damage) {
            return a.data.event.damage > b.data.event.damage;
        }
        return a.data.routes.front().size() < b.data.routes.front().size();
    });

    const Color us = position.side_to_move();
    std::vector<std::vector<std::size_t>> dependents; // ノードごとの依存する未来の添字
    const auto contains = [](const std::vector<PrerequisiteKey>& keys, const PrerequisiteKey& key) {
        return std::find(keys.begin(), keys.end(), key) != keys.end();
    };
    for (auto& goal : goals) {
        if (out.goals.size() == config.top_k) {
            break;
        }
        std::vector<PrerequisiteKey> fresh;
        for (const auto& route : goal.routes) {
            for (const auto* part : {&route.early, &route.last}) {
                for (const auto& key : *part) {
                    if (!contains(out.keys, key) && !contains(fresh, key)) {
                        fresh.push_back(key);
                    }
                }
            }
        }
        if (out.graph.nodes.size() + fresh.size() + 1 > config.max_fate_nodes) {
            continue;
        }
        const std::size_t goal_index = out.goals.size();
        const auto add_node = [&](const PrerequisiteKey& key) {
            FateNode node;
            node.id = static_cast<FateNodeId>(out.graph.nodes.size());
            node.type = key.type;
            out.graph.nodes.push_back(node);
            out.keys.push_back(key);
            dependents.emplace_back();
            return node.id;
        };
        for (const auto& key : fresh) {
            add_node(key);
        }
        const FateNodeId root =
            add_node({FateNodeType::SquareControl, goal.data.event.square, PieceType::None, us, false});
        out.graph.goals.push_back({static_cast<std::uint32_t>(goal_index), goal.data.event.type, root});

        const auto id_of = [&](const PrerequisiteKey& key) {
            // 根は識別に使わないため、末尾の根より前を探す
            return static_cast<FateNodeId>(std::find(out.keys.begin(), out.keys.end(), key) - out.keys.begin());
        };
        const auto add_edge = [&](FateNodeId from, FateNodeId to, double strength) {
            const auto same = [&](const FateEdge& e) { return e.prerequisite == from && e.consequence == to; };
            if (from != to && std::none_of(out.graph.edges.begin(), out.graph.edges.end(), same)) {
                out.graph.edges.push_back({from, to, strength, FateEdgeStatus::Unproven});
            }
        };
        const double route_count = static_cast<double>(goal.routes.size());
        for (const auto& route : goal.routes) {
            std::vector<PrerequisiteKey> all = route.early;
            all.insert(all.end(), route.last.begin(), route.last.end());
            for (const auto& key : all) {
                const auto users = std::count_if(goal.routes.begin(), goal.routes.end(), [&](const Route& r) {
                    return contains(r.early, key) || contains(r.last, key);
                });
                const double necessity = static_cast<double>(users) / route_count;
                FateNode& node = out.graph.nodes[id_of(key)];
                auto& used = dependents[node.id];
                if (used.empty() || used.back() != goal_index) {
                    used.push_back(goal_index);
                }
                node.necessity = std::max(node.necessity, necessity);
                node.damage = std::max(node.damage, goal.data.event.damage);
                // 手数が長い未来ほど確からしさを下げる（#387 仮の値）
                node.confidence = std::max(node.confidence, 1.0 / static_cast<double>(goal.data.routes.front().size()));
                if (contains(route.last, key)) {
                    add_edge(node.id, root, necessity);
                }
            }
            // 先行手で作る条件は、先行手の前提の結果にする。根拠は現在成立する条件からだけ引き、巡回を作らない
            for (const auto& later : route.last) {
                if (later.at_root) {
                    continue;
                }
                for (const auto& earlier : route.early) {
                    if (earlier.at_root) {
                        add_edge(id_of(earlier), id_of(later), 1.0);
                    }
                }
            }
            for (const auto& earlier : route.early) {
                const bool linked = std::any_of(route.last.begin(), route.last.end(),
                                                [](const PrerequisiteKey& k) { return !k.at_root; });
                if (!linked || !earlier.at_root) {
                    add_edge(id_of(earlier), root, 1.0);
                }
            }
        }
        out.goals.push_back(std::move(goal.data));
    }

    out.moves = shogi::generate_legal_moves(position);
    std::vector<double> cost(out.graph.nodes.size(), kUnreachableDestroyCost);
    std::vector<std::vector<std::pair<std::size_t, double>>> changes(out.moves.size());
    // 基礎評価を先に求め、壊し具合を調べるのは上位 top_n 手（0 は全手）に絞る
    std::vector<std::size_t> order;
    for (std::size_t m = 0; m < out.moves.size(); ++m) {
        if (cancelled && cancelled()) {
            out.cancelled = true;
            return out;
        }
        const double base = base_score_of(position.after_move(out.moves[m]), config);
        out.candidates.push_back({static_cast<std::uint32_t>(m), base, {}});
        order.push_back(m);
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return out.candidates[a].base_score > out.candidates[b].base_score;
    });
    if (config.top_n > 0 && order.size() > config.top_n) {
        order.resize(config.top_n);
    }
    out.alive.assign(out.moves.size(), std::vector<bool>(out.goals.size(), true));
    for (const std::size_t m : order) {
        if (cancelled && cancelled()) {
            out.cancelled = true;
            return out;
        }
        const Position after = position.after_move(out.moves[m]);
        const bool check = shogi::is_in_check(after, after.side_to_move());
        std::vector<bool> alive(out.goals.size(), true);
        for (std::size_t g = 0; g < out.goals.size() && !check; ++g) {
            // 王手は一時しのぎなので、王手の手では筋が消えたと数えない
            alive[g] = std::any_of(out.goals[g].routes.begin(), out.goals[g].routes.end(),
                                   [&](const ThreatLine& line) { return reaches(after, line, out.goals[g].event); });
        }
        const double price = kBaseDestroyCost + exposure(position, out.moves[m], after);
        for (std::size_t i = 0; i < out.graph.nodes.size(); ++i) {
            if (dependents[i].empty()) {
                continue;
            }
            const auto living =
                std::count_if(dependents[i].begin(), dependents[i].end(), [&](std::size_t g) { return alive[g]; });
            const double ratio = static_cast<double>(living) / static_cast<double>(dependents[i].size());
            if (living == 0 || (!check && !holds(after, out.keys[i]) && ratio < 1.0)) {
                changes[m].push_back({i, out.graph.nodes[i].necessity * ratio});
                cost[i] = std::min(cost[i], price);
            }
        }
        out.alive[m] = std::move(alive);
    }
    for (std::size_t i = 0; i < out.graph.nodes.size(); ++i) {
        out.graph.nodes[i].destroy_cost = cost[i];
    }
    for (std::size_t m = 0; m < out.candidates.size(); ++m) {
        for (const auto& [i, necessity] : changes[m]) {
            const FateNode& node = out.graph.nodes[i];
            out.candidates[m].after.push_back({node.id, necessity, node.confidence, node.destroy_cost});
        }
    }
    return out;
}

} // namespace kadoka::fate
