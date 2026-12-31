#include "kadoka/subway/anti_subway.hpp"

#include "kadoka/subway/root_search.hpp"
#include "kadoka/subway/route_planner.hpp"

#include <algorithm>
#include <cstdlib>
#include <vector>

namespace kadoka::shogi::subway {

namespace {

// 加点の上限、安全床、深さ、ノード上限
constexpr int kAntiBonusCap = 100;              // 初期値 #338
constexpr int kAntiMarginCp = 150;              // 初期値 #338
constexpr int kAntiDepth = 2;                   // 初期値 #338
constexpr std::int64_t kAntiNodeLimit = 200000; // 初期値 #338

/*
{
  "責務": { "count_near": "中心の升から距離以内にある、指定の色の駒数を数える（中心は除く）" },
  "引数": { "position": "局面", "center": "中心の升", "color": "数える色", "distance": "筋と段の最大差" },
  "戻り値": { "count": "駒数" }
}
*/
int count_near(const Position& position, Square center, Color color, int distance) {
    int count = 0;
    for (int file = 1; file <= 9; ++file) {
        for (int rank = 1; rank <= 9; ++rank) {
            const Square square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            const int gap = std::max(std::abs(file - center.file), std::abs(rank - center.rank));
            const Piece& piece = position.at(square);
            if (gap > 0 && gap <= distance && !piece.empty() && piece.color == color) {
                ++count;
            }
        }
    }
    return count;
}

/*
{
  "責務": { "tactic_name": "対策の固定名を返す" },
  "引数": { "tactic": "対策" },
  "戻り値": { "name": "英字の名前" }
}
*/
const char* tactic_name(AntiSubwayTactic tactic) {
    switch (tactic) {
    case AntiSubwayTactic::BlockBottomRank:
        return "block_bottom_rank";
    case AntiSubwayTactic::RestrictLateral:
        return "restrict_lateral";
    case AntiSubwayTactic::PunishTempo:
        return "punish_tempo";
    case AntiSubwayTactic::KingSideFirst:
        return "king_side_first";
    case AntiSubwayTactic::IsolateRook:
        return "isolate_rook";
    case AntiSubwayTactic::FakeWeakness:
        return "fake_weakness";
    case AntiSubwayTactic::PreemptTransfer:
        return "preempt_transfer";
    }
    return "unknown";
}

} /* namespace */

/*
{
  "責務": { "anti_subway_bonus": "対策ごとの加点を計算して 0〜上限に切る" },
  "引数": { "child": "指した後の局面", "attacker": "地下鉄側", "tactic": "対策" },
  "戻り値": { "bonus": "加点" }
}
*/
int anti_subway_bonus(const Position& child, Color attacker, AntiSubwayTactic tactic) {
    const TerritoryFeatures features = extract_territory(child, attacker);
    const Color defender = opposite(attacker);
    int bonus = 0;
    if (tactic == AntiSubwayTactic::KingSideFirst) {
        for (int file = 1; file <= 9; ++file) {
            for (int rank = 1; rank <= 9; ++rank) {
                const Square square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
                const Piece& piece = child.at(square);
                if (piece.type == PieceType::King && piece.color == attacker) {
                    bonus = 20 * count_near(child, square, defender, 3); // 初期値 #338
                }
            }
        }
        return std::clamp(bonus, 0, kAntiBonusCap);
    }
    if (!features.has_rook) {
        return 0;
    }
    const std::vector<RookRoute> routes = plan_routes(child, attacker);
    switch (tactic) {
    case AntiSubwayTactic::BlockBottomRank:
        bonus = !features.underground && !features.descent_clear ? kAntiBonusCap : 0;
        break;
    case AntiSubwayTactic::RestrictLateral:
        bonus = 20 * (5 - features.horizontal_reach); // 初期値 #338
        break;
    case AntiSubwayTactic::PunishTempo:
        bonus = routes.empty() ? kAntiBonusCap : 20 * routes.front().estimated_tempo; // 初期値 #338
        break;
    case AntiSubwayTactic::IsolateRook:
        bonus = features.underground ? 20 * (5 - count_near(child, features.rook, attacker, 1)) : 0; // 初期値 #338
        break;
    case AntiSubwayTactic::FakeWeakness: {
        const int reserve = child.hand_count(defender, PieceType::Pawn) +
                            child.hand_count(defender, PieceType::Silver) + child.hand_count(defender, PieceType::Gold);
        bonus = reserve > 0 && !routes.empty() ? 5 * routes.front().destination_weakness : 0; // 初期値 #338
        break;
    }
    case AntiSubwayTactic::PreemptTransfer:
        bonus = routes.empty() ? kAntiBonusCap : kAntiBonusCap - 8 * routes.front().destination_weakness; // 初期値 #338
        break;
    case AntiSubwayTactic::KingSideFirst:
        break;
    }
    return std::clamp(bonus, 0, kAntiBonusCap);
}

/*
{
  "責務": { "AntiSubwayEngine": "狙う対策を設定する" },
  "引数": { "tactic": "対策" }
}
*/
AntiSubwayEngine::AntiSubwayEngine(AntiSubwayTactic tactic) : tactic_(tactic) {}

/*
{
  "責務": { "name": "対策ごとの名前を返す" },
  "戻り値": { "name": "名前" }
}
*/
std::string AntiSubwayEngine::name() const {
    return std::string("anti_subway_") + tactic_name(tactic_) + "_v1";
}

/*
{
  "責務": { "search": "相手を地下鉄側として、安全床の内側で対策の加点を足して選ぶ" },
  "引数": { "position": "局面", "limits": "制限" },
  "戻り値": { "result": "探索結果" }
}
*/
shogi::SearchResult AntiSubwayEngine::search(const Position& position, const SearchLimits& limits) {
    const Color attacker = opposite(position.side_to_move());
    return select_with_safety_floor(
        position, limits, kAntiDepth, kAntiNodeLimit, kAntiMarginCp, name(),
        [&](const Position& child, const Move&) { return anti_subway_bonus(child, attacker, tactic_); });
}

std::vector<AntiSubwayFinding> detect_static_anti_subway(const TerritoryFeatures& features) {
    std::vector<AntiSubwayFinding> findings;
    /* 飛車が無ければ、止める対象が無い */
    if (!features.has_rook) {
        return findings;
    }
    /* 地下に無く降下路が塞がれている時は、最下段へ降ろせなくする対策 */
    if (!features.underground && !features.descent_clear) {
        AntiSubwayFinding finding;
        finding.tactic = AntiSubwayTactic::BlockBottomRank;
        findings.push_back(finding);
    }
    /* 地下にあり横の到達幅が 1 以下の時は、横移動を制限する対策 */
    if (features.underground && features.horizontal_reach <= 1) {
        AntiSubwayFinding finding;
        finding.tactic = AntiSubwayTactic::RestrictLateral;
        findings.push_back(finding);
    }
    return findings;
}

} /* namespace kadoka::shogi::subway */
