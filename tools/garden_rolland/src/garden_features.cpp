#include "kadoka/garden/garden_features.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::garden {

namespace {

/* 腰掛け銀の枠（先手視点の中央 4-6 筋・自陣 3 段）の下限と上限。#349 の既定値 */
constexpr std::uint8_t kFormationFileMin = 4;
constexpr std::uint8_t kFormationFileMax = 6;
constexpr std::uint8_t kFormationRankMin = 7;
constexpr std::uint8_t kFormationRankMax = 9;

/* 信頼度の重み。#349 の既定値 */
constexpr double kAngleWeight = 0.35;
constexpr double kSilverWeight = 0.25;
constexpr double kGoldWeight = 0.2;
constexpr double kRookWeight = 0.2;

/* 手待ちの構造コスト。#349 の既定値 */
constexpr double kKingWaitCost = 1.0;
constexpr double kEdgePawnWaitCost = 1.0;
constexpr double kSilverGoldWaitCost = 2.0;
constexpr double kRookWaitCost = 2.5;

/* 仕掛けの値の重み。#349 の既定値 */
constexpr double kBishopCheckValue = 0.5;
constexpr double kBishopDiagonalValue = 0.25;
constexpr double kBishopCentralValue = 0.25;

/* 定跡の深さの正規化の分母。#349 の既定値 */
constexpr double kTheoryDepthScale = 40.0;

/* 駒の価値（取った駒の評価用）。#349 の既定値 */
std::int32_t piece_value(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return 1;
    case PieceType::Lance:
    case PieceType::Knight:
        return 3;
    case PieceType::Silver:
        return 5;
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 6;
    case PieceType::Bishop:
        return 8;
    case PieceType::Rook:
        return 10;
    case PieceType::Horse:
        return 10;
    case PieceType::Dragon:
        return 12;
    case PieceType::King:
    case PieceType::None:
        return 0;
    }
    return 0;
}

/*
{
  "責務": { "clamp01": "値を [0,1] に丸める" },
  "引数": { "value": "丸める値" },
  "戻り値": "丸めた値"
}
*/
double clamp01(double value) {
    return std::clamp(value, 0.0, 1.0);
}

/*
{
  "責務": { "in_formation_box": "先手視点の升が腰掛け銀の枠の中かを判定する" },
  "引数": { "square": "先手視点の升" },
  "戻り値": "枠の中なら true"
}
*/
bool in_formation_box(Square square) {
    return square.file >= kFormationFileMin && square.file <= kFormationFileMax && square.rank >= kFormationRankMin &&
           square.rank <= kFormationRankMax;
}

/*
{
  "責務": { "piece_at_me": "升の駒が me の駒で、その種類かを判定する" },
  "引数": { "position": "局面", "square": "升", "me": "駒の持ち主", "type": "駒の種類" },
  "戻り値": "一致すれば true"
}
*/
bool is_own_piece(const Position& position, Square square, Color me, PieceType type) {
    const Piece& piece = position.at(square);
    return piece.type == type && piece.color == me;
}

/*
{
  "責務": { "is_drop_or_capture_or_promotion": "合法手が打ち・取り・成りのいずれかかを判定する" },
  "引数": { "position": "指す前の局面", "move": "合法手" },
  "戻り値": "いずれかなら true"
}
*/
bool is_drop_or_capture_or_promotion(const Position& position, const Move& move) {
    return move.is_drop() || move.promote || !position.at(move.to).empty();
}

} /* namespace */

/*
{
  "責務": { "dataset_bucket_name": "区分を保存用の名前（Issue #349 の表記）にする" },
  "引数": { "bucket": "区分" },
  "戻り値": { "name": "保存用の名前。未知の値は unknown" }
}
*/
std::string_view dataset_bucket_name(DatasetBucket bucket) {
    switch (bucket) {
    case DatasetBucket::ProfessionalKoshikakegin:
        return "PROFESSIONAL_KOSHIKAKEGIN";
    case DatasetBucket::FujiiGames:
        return "FUJII_GAMES";
    case DatasetBucket::OtherTopPlayerGames:
        return "OTHER_TOP_PLAYER_GAMES";
    case DatasetBucket::Modern48g29r:
        return "MODERN_48G_29R";
    case DatasetBucket::TempoWait:
        return "TEMPO_WAIT";
    case DatasetBucket::Knight45:
        return "45KNIGHT";
    case DatasetBucket::AttackGate:
        return "ATTACK_GATE";
    case DatasetBucket::BishopDrop:
        return "BISHOP_DROP";
    case DatasetBucket::KnownCounter:
        return "KNOWN_COUNTER";
    case DatasetBucket::AntiBookDeviation:
        return "ANTI_BOOK_DEVIATION";
    case DatasetBucket::StrongEngineReanalysis:
        return "STRONG_ENGINE_REANALYSIS";
    case DatasetBucket::SelfPlay:
        return "SELF_PLAY";
    case DatasetBucket::Frontier:
        return "FRONTIER";
    case DatasetBucket::Novelty:
        return "NOVELTY";
    case DatasetBucket::Descendant:
        return "DESCENDANT";
    }
    return "unknown";
}

/*
{
  "責務": { "garden_state_name": "局面の段階を Issue #349 の表記（大文字の名前）にする" },
  "引数": { "state": "局面の段階" },
  "戻り値": { "name": "保存用の名前。未知の値は UNKNOWN" }
}
*/
std::string_view garden_state_name(GardenState state) {
    switch (state) {
    case GardenState::Foundation:
        return "FOUNDATION";
    case GardenState::Terrace:
        return "TERRACE";
    case GardenState::FloatingGarden:
        return "FLOATING_GARDEN";
    case GardenState::TempoDance:
        return "TEMPO_DANCE";
    case GardenState::GateSelection:
        return "GATE_SELECTION";
    case GardenState::Bloom:
        return "BLOOM";
    case GardenState::AirBattle:
        return "AIR_BATTLE";
    case GardenState::CollapseLine:
        return "COLLAPSE_LINE";
    case GardenState::Replant:
        return "REPLANT";
    case GardenState::DeepGarden:
        return "DEEP_GARDEN";
    case GardenState::Descendant:
        return "DESCENDANT";
    case GardenState::Outside:
        return "OUTSIDE";
    }
    return "UNKNOWN";
}

/*
{
  "責務": { "static_garden_state": "領域の特徴から静的な段階を判定する" },
  "処理": ["角交換が無ければ空を返す（#349 に定義が無い）。腰掛け銀 2 枚で金と飛車も揃えば FLOATING_GARDEN、腰掛け銀 2 枚なら TERRACE、それ以外は FOUNDATION"],
  "引数": { "features": "領域の特徴" },
  "戻り値": { "state": "判定した段階。判定できなければ空" }
}
*/
std::optional<GardenState> static_garden_state(const TerritoryFeatures& features) {
    if (!features.angle_exchanged) {
        /* 角交換前の段階は #349 に定義が無いため判定しない（仕様不足） */
        return std::nullopt;
    }
    if (features.formation_silvers >= 2) {
        if (features.gold_placed && features.rook_placed) {
            return GardenState::FloatingGarden;
        }
        return GardenState::Terrace;
    }
    return GardenState::Foundation;
}

/*
{
  "責務": { "opponent_kind_name": "相手の種類を保存用の名前（大文字の名前）にする" },
  "引数": { "kind": "相手の種類" },
  "戻り値": { "name": "保存用の名前。未知の値は UNKNOWN" }
}
*/
std::string_view opponent_kind_name(OpponentKind kind) {
    switch (kind) {
    case OpponentKind::SameSpecialist:
        return "SAME_SPECIALIST";
    case OpponentKind::StrongGeneralEngine:
        return "STRONG_GENERAL_ENGINE";
    case OpponentKind::AntiBookDeviator:
        return "ANTI_BOOK_DEVIATOR";
    case OpponentKind::EarlyHayakuriGin:
        return "EARLY_HAYAKURI_GIN";
    case OpponentKind::BoginSwitch:
        return "BOGIN_SWITCH";
    case OpponentKind::UnusualKing:
        return "UNUSUAL_KING";
    case OpponentKind::EarlyKnight:
        return "EARLY_KNIGHT";
    case OpponentKind::DelayedAttack:
        return "DELAYED_ATTACK";
    case OpponentKind::WaitingMoveSpecialist:
        return "WAITING_MOVE_SPECIALIST";
    case OpponentKind::NoveltyGenerator:
        return "NOVELTY_GENERATOR";
    case OpponentKind::ExternalStrongEngine:
        return "EXTERNAL_STRONG_ENGINE";
    }
    return "UNKNOWN";
}

/*
{
  "責務": { "add": "定跡 1 件を検査して保存する" },
  "処理": [
    "sfen と best_usi が空でなければ通す。空なら invalid_argument",
    "由来の必須項目（出典・主体・日付・出典種別・正確な手順）が空なら invalid_argument",
    "同じ sfen が既にあれば invalid_argument",
    "branch_confidence と各比率が [0,1] の外なら invalid_argument"
  ],
  "引数": { "entry": "保存する定跡" },
  "副作用": { "entries_": "1 件増える" },
  "エラー": { "std::invalid_argument": "検査に失敗した場合" }
}
*/
void TheoryBook::add(BookEntry entry) {
    if (entry.sfen.empty() || entry.best_usi.empty()) {
        throw std::invalid_argument("theory book entry needs sfen and best_usi");
    }
    const Provenance& p = entry.provenance;
    if (p.source_game.empty() || p.player.empty() || p.date_event.empty() || p.source_kind.empty() ||
        p.exact_line.empty()) {
        throw std::invalid_argument("theory book entry needs complete provenance");
    }
    const auto in_unit = [](double v) { return v >= 0.0 && v <= 1.0; };
    if (!in_unit(entry.branch_confidence) || !in_unit(entry.branch_saturation) || !in_unit(entry.engine_agreement)) {
        throw std::invalid_argument("theory book ratios must be within [0,1]");
    }
    if (entries_.count(entry.sfen) != 0) {
        throw std::invalid_argument("theory book sfen already registered");
    }
    entries_.emplace(entry.sfen, std::move(entry));
}

/*
{
  "責務": { "find": "SFEN に一致する定跡を返す" },
  "引数": { "sfen": "局面の SFEN" },
  "戻り値": { "entry": "一致した定跡。無ければ nullptr" }
}
*/
const BookEntry* TheoryBook::find(const std::string& sfen) const {
    const auto found = entries_.find(sfen);
    return found == entries_.end() ? nullptr : &found->second;
}

/*
{
  "責務": { "size": "保存している定跡の数を返す" },
  "戻り値": { "count": "件数" }
}
*/
std::size_t TheoryBook::size() const noexcept {
    return entries_.size();
}

/*
{
  "責務": { "bucket_counts": "区分ごとの件数を返し、区分の偏りを確かめられるようにする" },
  "戻り値": { "counts": "区分 → 件数（件数 0 の区分は含めない）" }
}
*/
std::map<DatasetBucket, std::size_t> TheoryBook::bucket_counts() const {
    std::map<DatasetBucket, std::size_t> counts;
    for (const auto& [sfen, entry] : entries_) {
        ++counts[entry.provenance.bucket];
    }
    return counts;
}

/*
{
  "責務": { "mirror_square": "先後の手番を、盤面の 180 度回転（後手視点）へ写す" },
  "引数": { "side": "手番", "square": "先手視点の升" },
  "戻り値": { "mirrored": "side 視点の升。先手は同じ、後手は 180 度回転" }
}
*/
Square mirror_square(Color side, Square square) {
    if (side == Color::Black) {
        return square;
    }
    return Square{static_cast<std::uint8_t>(10 - square.file), static_cast<std::uint8_t>(10 - square.rank)};
}

/*
{
  "責務": { "territory_features": "局面から角換わり腰掛け銀の領域の特徴を数える" },
  "処理": [
    "両者の持ち駒に角があれば angle_exchanged を true にする",
    "自分の銀のうち、腰掛け銀の枠にある数を数える（上限 2）",
    "▲4八金・▲2九飛 に相当する升の駒を調べる"
  ],
  "引数": { "position": "局面", "me": "特徴を数える側" },
  "戻り値": { "features": "数えた特徴" }
}
*/
TerritoryFeatures territory_features(const Position& position, Color me) {
    TerritoryFeatures features;
    features.angle_exchanged = position.hand_count(Color::Black, PieceType::Bishop) >= 1 &&
                               position.hand_count(Color::White, PieceType::Bishop) >= 1;
    std::uint8_t silvers = 0;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Square square{file, rank};
            if (is_own_piece(position, square, me, PieceType::Silver) && in_formation_box(mirror_square(me, square))) {
                ++silvers;
            }
        }
    }
    features.formation_silvers = std::min<std::uint8_t>(silvers, 2);
    features.gold_placed = is_own_piece(position, mirror_square(me, Square{4, 8}), me, PieceType::Gold);
    features.rook_placed = is_own_piece(position, mirror_square(me, Square{2, 9}), me, PieceType::Rook);
    features.ply = position.ply();
    return features;
}

/*
{
  "責務": { "territory_confidence": "特徴から角換わり腰掛け銀の領域に入っている信頼度を [0,1] で返す" },
  "処理": [
    "角交換済みは 0.35、銀の数は 0.25 を 2 で割って比例配分、金と飛車は各 0.2 を加える",
    "合計を [0,1] に丸める"
  ],
  "引数": { "features": "領域の特徴" },
  "戻り値": { "confidence": "信頼度 [0,1]。重みは #349 の既定値" }
}
*/
double territory_confidence(const TerritoryFeatures& features) {
    double value = 0.0;
    if (features.angle_exchanged) {
        value += kAngleWeight;
    }
    value += kSilverWeight * static_cast<double>(features.formation_silvers) / 2.0;
    if (features.gold_placed) {
        value += kGoldWeight;
    }
    if (features.rook_placed) {
        value += kRookWeight;
    }
    return clamp01(value);
}

/*
{
  "責務": { "wait_kind": "合法手が手待ちとしてどの種類か判定する" },
  "処理": [
    "打ち・取り・成りは手待ちではない",
    "玉・飛車・金銀の非取りの移動、端筋（1 筋と 9 筋）の歩の突きを、それぞれの種類にする"
  ],
  "引数": { "position": "指す前の局面", "move": "合法手", "me": "指す側" },
  "戻り値": { "kind": "手待ちの種類" }
}
*/
WaitKind wait_kind(const Position& position, const Move& move, Color me) {
    if (is_drop_or_capture_or_promotion(position, move) || !move.from) {
        return WaitKind::None;
    }
    const Piece& piece = position.at(*move.from);
    if (piece.color != me) {
        return WaitKind::None;
    }
    switch (piece.type) {
    case PieceType::King:
        return WaitKind::King;
    case PieceType::Rook:
        return WaitKind::Rook;
    case PieceType::Gold:
    case PieceType::Silver:
        return WaitKind::SilverGold;
    case PieceType::Pawn:
        return (move.to.file == 1 || move.to.file == 9) ? WaitKind::EdgePawn : WaitKind::None;
    default:
        return WaitKind::None;
    }
}

/*
{
  "責務": { "wait_cost": "手待ちの種類ごとの構造コストを返す（#349 の既定値）" },
  "引数": { "kind": "手待ちの種類" },
  "戻り値": { "cost": "玉・端歩は 1、金銀は 2、飛車は 2.5。手待ちでなければ 0" }
}
*/
double wait_cost(WaitKind kind) {
    switch (kind) {
    case WaitKind::King:
        return kKingWaitCost;
    case WaitKind::EdgePawn:
        return kEdgePawnWaitCost;
    case WaitKind::SilverGold:
        return kSilverGoldWaitCost;
    case WaitKind::Rook:
        return kRookWaitCost;
    case WaitKind::None:
        return 0.0;
    }
    return 0.0;
}

/*
{
  "責務": { "waiting_move_graph": "合法手のうち手待ちを辺として集める" },
  "処理": ["各合法手の手待ちの種類を調べ、手待ちなら辺にする", "辺の順序は合法手の順序を保つ"],
  "引数": { "position": "局面", "legal": "合法手（Core が生成したもの）", "me": "指す側" },
  "戻り値": { "edges": "手待ちの辺の列" }
}
*/
std::vector<WaitEdge> waiting_move_graph(const Position& position, const std::vector<Move>& legal, Color me) {
    std::vector<WaitEdge> edges;
    for (const Move& move : legal) {
        const WaitKind kind = wait_kind(position, move, me);
        if (kind != WaitKind::None) {
            edges.push_back(WaitEdge{move, kind, wait_cost(kind)});
        }
    }
    return edges;
}

/*
{
  "責務": { "best_wait": "手待ちグラフで最もコストの小さい手待ちを返す" },
  "処理": ["コストが最小の辺を選ぶ", "同じコストなら USI の文字列の小さい方を選ぶ（決定的にする）"],
  "引数": { "edges": "手待ちグラフの辺" },
  "戻り値": { "edge": "選んだ辺。辺が無ければ空" }
}
*/
std::optional<WaitEdge> best_wait(const std::vector<WaitEdge>& edges) {
    std::optional<WaitEdge> best;
    std::string best_usi;
    for (const WaitEdge& edge : edges) {
        const std::string usi = move_to_usi(edge.move);
        if (!best || edge.cost < best->cost || (edge.cost == best->cost && usi < best_usi)) {
            best = edge;
            best_usi = usi;
        }
    }
    return best;
}

/*
{
  "責務": { "tempo_state": "手番の順番（手待ち・仕掛け権）の状態を作る" },
  "処理": [
    "手数の偶奇を parity にする",
    "手待ちグラフのうちコスト 1 以下の数を useful_waits にする",
    "王手または取りがあれば forced_commitment を true にする",
    "仕掛け候補（▲4五桂相当の桂馬の移動）があれば desired_attack_timing を true にする"
  ],
  "引数": { "position": "局面", "legal": "合法手", "me": "指す側" },
  "戻り値": { "state": "手番の状態" }
}
*/
TempoState tempo_state(const Position& position, const std::vector<Move>& legal, Color me) {
    TempoState state;
    state.parity = position.ply() % 2;
    for (const WaitEdge& edge : waiting_move_graph(position, legal, me)) {
        if (edge.cost <= 1.0) {
            ++state.useful_waits;
        }
    }
    const Color opponent = me == Color::Black ? Color::White : Color::Black;
    for (const Move& move : legal) {
        if (!position.at(move.to).empty() || is_in_check(position.after_move(move), opponent)) {
            state.forced_commitment = true;
        }
        if (is_knight_launch(position, move, me)) {
            state.desired_attack_timing = true;
        }
    }
    return state;
}

/*
{
  "責務": { "is_bishop_drop": "合法手が角打ちかを判定する" },
  "引数": { "move": "合法手" },
  "戻り値": { "drop": "打ちで駒種が角なら true" }
}
*/
bool is_bishop_drop(const Move& move) {
    return move.is_drop() && move.drop_piece == PieceType::Bishop;
}

/*
{
  "責務": { "bishop_drop_score": "角打ちの BishopDropGraph の値を 1 手先で評価する" },
  "処理": [
    "角打ちでなければ 0 を返す",
    "打った後の局面で相手に王手が掛かるかを Core の is_in_check で調べる",
    "打つ升が長い斜めか中央の筋かを数える",
    "王手 0.5、長い斜め 0.25、中央の筋 0.25 を合計する"
  ],
  "引数": { "position": "指す前の局面", "move": "合法手", "me": "指す側" },
  "戻り値": { "score": "角打ちの値 [0,1]。角打ちでなければ 0" }
}
*/
double bishop_drop_score(const Position& position, const Move& move, Color me) {
    if (!is_bishop_drop(move)) {
        return 0.0;
    }
    const Color opponent = me == Color::Black ? Color::White : Color::Black;
    BishopDropInputs inputs;
    inputs.gives_check = is_in_check(position.after_move(move), opponent);
    const Square target = mirror_square(me, move.to);
    inputs.long_diagonal = std::abs(static_cast<int>(target.file) - 5) == std::abs(static_cast<int>(target.rank) - 5);
    inputs.central_file = target.file >= 3 && target.file <= 7;
    double value = 0.0;
    if (inputs.gives_check) {
        value += kBishopCheckValue;
    }
    if (inputs.long_diagonal) {
        value += kBishopDiagonalValue;
    }
    if (inputs.central_file) {
        value += kBishopCentralValue;
    }
    return clamp01(value);
}

/*
{
  "責務": { "knight_value": "KnightLaunchValue を計算する（Issue #349 の 11 節の式）" },
  "処理": [
    "KnightLaunchValue = attack_tempo + silver_pressure + bishop_synergy + rook_synergy + forced_response",
    "  - knight_capture_risk - counterattack - premature を引く",
    "ただし各項の重みは 1（式どおり）。#349 の既定値"
  ],
  "引数": { "inputs": "入力" },
  "戻り値": { "value": "桂馬の突撃の値" }
}
*/
double knight_launch_value(const KnightLaunchInputs& inputs) {
    return inputs.attack_tempo + inputs.silver_pressure + inputs.bishop_synergy + inputs.rook_synergy +
           inputs.forced_response - inputs.knight_capture_risk - inputs.counterattack - inputs.premature;
}

/*
{
  "責務": { "is_knight_launch": "合法手が▲4五桂相当（桂馬を 4 五・6 五へ動かす手）かを判定する" },
  "処理": ["盤上の桂の移動で、移動先を me 視点に写した升が 4 五か 6 五なら true"],
  "引数": { "position": "指す前の局面", "move": "合法手", "me": "指す側" },
  "戻り値": { "launch": "桂馬の突撃なら true" }
}
*/
bool is_knight_launch(const Position& position, const Move& move, Color me) {
    if (move.is_drop() || !move.from) {
        return false;
    }
    const Piece& piece = position.at(*move.from);
    if (piece.type != PieceType::Knight || piece.color != me) {
        return false;
    }
    const Square target = mirror_square(me, move.to);
    return target.rank == 5 && (target.file == 4 || target.file == 6);
}

/*
{
  "責務": { "knight_launch_score": "桂馬の突撃を 1 手先の入力で評価する" },
  "処理": [
    "突撃でなければ 0 を返す",
    "腰掛け銀・角・飛車の有無から入力を作り、knight_launch_value に渡す",
    "premature は腰掛け銀が無い（formation_silvers が 0）時に 1"
  ],
  "引数": { "position": "指す前の局面", "move": "合法手", "me": "指す側" },
  "戻り値": { "score": "突撃の値" }
}
*/
double knight_launch_score(const Position& position, const Move& move, Color me) {
    if (!is_knight_launch(position, move, me)) {
        return 0.0;
    }
    const TerritoryFeatures features = territory_features(position, me);
    const Color opponent = me == Color::Black ? Color::White : Color::Black;
    KnightLaunchInputs inputs;
    inputs.attack_tempo = 1.0;
    inputs.silver_pressure = static_cast<double>(features.formation_silvers) / 2.0;
    inputs.bishop_synergy = position.hand_count(me, PieceType::Bishop) >= 1 ? 1.0 : 0.0;
    inputs.rook_synergy = features.rook_placed ? 1.0 : 0.0;
    inputs.forced_response =
        (!position.at(move.to).empty() || is_in_check(position.after_move(move), opponent)) ? 1.0 : 0.0;
    inputs.knight_capture_risk = knight_capture_risk_1ply(position, move, me);
    inputs.premature = features.formation_silvers == 0 ? 1.0 : 0.0;
    return knight_launch_value(inputs);
}

/*
{
  "責務": { "knight_capture_risk_1ply": "桂馬の突撃で、移動先の桂が取られる危険を 1 手先の利きで数える" },
  "処理": [
    "突撃でなければ 0 を返す",
    "指した後の局面で、移動先に相手の利きが無ければ 0",
    "相手の利きがあり、味方の利きも無ければ 1",
    "相手の利きがあり、味方の利きで守られていれば 0.5（#349 の既定値）"
  ],
  "引数": { "position": "指す前の局面", "move": "合法手", "me": "指す側" },
  "戻り値": { "risk": "取られる危険（0・0.5・1）" }
}
*/
double knight_capture_risk_1ply(const Position& position, const Move& move, Color me) {
    if (!is_knight_launch(position, move, me)) {
        return 0.0;
    }
    const Color opponent = me == Color::Black ? Color::White : Color::Black;
    const Position after = position.after_move(move);
    if (!is_square_attacked(after, move.to, opponent)) {
        return 0.0;
    }
    // 味方の利きがあれば、取り合いは交換になるため危険を半分とする（#349 の既定値）
    return is_square_attacked(after, move.to, me) ? 0.5 : 1.0;
}

/*
{
  "責務": { "gate_value": "GateValue（Issue #349 の 9 節の式）を計算する" },
  "処理": ["GateValue = pwin + initiative + research_depth + tactical_forcingness + descendant_familiarity - counterattack_risk - novelty_uncertainty"],
  "引数": { "inputs": "仕掛けの入力" },
  "戻り値": { "value": "仕掛けの値" }
}
*/
double gate_value(const GateInputs& inputs) {
    return inputs.pwin_after_defense + inputs.initiative + inputs.research_depth + inputs.tactical_forcingness +
           inputs.descendant_familiarity - inputs.counterattack_risk - inputs.novelty_uncertainty;
}

/*
{
  "責務": { "is_attack_gate": "合法手が仕掛け候補（5 段目への歩の突きか、桂馬の突撃）かを判定する" },
  "処理": [
    "歩の移動で、移動先を me 視点に写した段が 5 段目なら true",
    "桂馬の突撃なら true"
  ],
  "引数": { "position": "指す前の局面", "move": "合法手", "me": "指す側" },
  "戻り値": { "gate": "仕掛け候補なら true" }
}
*/
bool is_attack_gate(const Position& position, const Move& move, Color me) {
    if (is_knight_launch(position, move, me)) {
        return true;
    }
    if (move.is_drop() || !move.from) {
        return false;
    }
    const Piece& piece = position.at(*move.from);
    return piece.type == PieceType::Pawn && piece.color == me && mirror_square(me, move.to).rank == 5;
}

/*
{
  "責務": { "material_gain": "合法手で取る駒の価値を返す（終局の判定には使わない）" },
  "引数": { "position": "指す前の局面", "move": "合法手" },
  "戻り値": { "gain": "取る駒の価値。取りでなければ 0" }
}
*/
std::int32_t material_gain(const Position& position, const Move& move) {
    const Piece& captured = position.at(move.to);
    return captured.empty() ? 0 : piece_value(captured.type);
}

/*
{
  "責務": { "research_frontier": "定跡の深さと研究の指標から ResearchFrontier を計算する" },
  "処理": [
    "定跡が無ければ 0（frontier より先。計算を集中させる）",
    "定跡があれば theory_depth を 40 で割った値（上限 1）と、branch_saturation と engine_agreement を足し、1 - branch_confidence を引く"
  ],
  "引数": { "entry": "定跡。無ければ nullptr" },
  "戻り値": { "frontier": "研究の深さの値" }
}
*/
double research_frontier(const BookEntry* entry) {
    if (entry == nullptr) {
        return 0.0;
    }
    const double depth = std::min(1.0, static_cast<double>(entry->theory_depth) / kTheoryDepthScale);
    return depth + entry->branch_saturation + entry->engine_agreement - (1.0 - entry->branch_confidence);
}

/*
{
  "責務": { "branch_saturation_ratio": "枝の飽和度を、研究済みの子の数と合法な子の数の比で返す（本 v1 の定義）" },
  "処理": [
    "合法な子が 0 なら 0 を返す",
    "研究済みの子の数を合法な子の数で割り、[0,1] に丸める"
  ],
  "引数": { "explored": "定跡に登録された子の数", "legal": "局面の合法手の数（Core が生成したもの）" },
  "戻り値": { "saturation": "飽和度 [0,1]" }
}
*/
double branch_saturation_ratio(std::size_t explored, std::size_t legal) {
    if (legal == 0) {
        return 0.0;
    }
    return clamp01(static_cast<double>(explored) / static_cast<double>(legal));
}

/*
{
  "責務": { "branch_saturation_from_book": "合法な子のうち定跡に登録されている数を数え、枝の飽和度を返す" },
  "処理": [
    "legal_child_sfens の各局面について book.find が非 nullptr なら explored を 1 増やす",
    "explored と legal_child_sfens.size() を branch_saturation_ratio へ渡す"
  ],
  "引数": {
    "book": "定跡。空なら explored は 0 になる",
    "legal_child_sfens": "現局面の各合法手を適用した後の局面の SFEN（重複は含めない）"
  },
  "戻り値": { "saturation": "飽和度 [0,1]。合法な子が 0 なら 0" }
}
*/
double branch_saturation_from_book(const TheoryBook& book, const std::vector<std::string>& legal_child_sfens) {
    std::size_t explored = 0;
    for (const std::string& child : legal_child_sfens) {
        if (book.find(child) != nullptr) {
            ++explored;
        }
    }
    return branch_saturation_ratio(explored, legal_child_sfens.size());
}

/*
{
  "責務": { "preparation_asymmetry": "自分と相手の研究の深さの差（PreparationAsymmetry）を返す" },
  "引数": { "own_depth": "自分の研究の深さ", "opponent_depth": "相手の推定の研究の深さ" },
  "戻り値": { "asymmetry": "own_depth - opponent_depth" }
}
*/
double preparation_asymmetry(std::uint32_t own_depth, std::uint32_t opponent_depth) {
    return static_cast<double>(own_depth) - static_cast<double>(opponent_depth);
}

/*
{
  "責務": { "branch_priority": "枝の優先度（BranchPriority）を 6 項の和で返す" },
  "引数": { "inputs": "枝の入力" },
  "戻り値": { "priority": "優先度" }
}
*/
double branch_priority(const BranchPriorityInputs& inputs) {
    return inputs.strategic_importance + inputs.uncertainty + inputs.opponent_plausibility + inputs.novelty +
           inputs.exploiter_success + inputs.professional_frequency;
}

/*
{
  "責務": { "novelty_value": "新手の値（NoveltyValue）を計算する" },
  "処理": ["NoveltyValue = pwin_gain + opponent_preparation_escape + research_asymmetry - own_uncertainty"],
  "引数": { "inputs": "新手の入力" },
  "戻り値": { "value": "新手の値" }
}
*/
double novelty_value(const NoveltyInputs& inputs) {
    return inputs.pwin_gain + inputs.opponent_preparation_escape + inputs.research_asymmetry - inputs.own_uncertainty;
}

/*
{
  "責務": { "specialist_elo_delta": "専門 AI と同条件の汎用 AI のレートの差（Specialist Elo Delta）を返す" },
  "引数": { "specialist": "専門 AI のレート", "general": "同 base の汎用 AI のレート" },
  "戻り値": { "delta": "specialist - general" }
}
*/
double specialist_elo_delta(double specialist, double general) {
    return specialist - general;
}

/*
{
  "責務": { "promotion_gate_passes": "Specialist Elo Delta の昇格条件を満たすかを判定する" },
  "処理": ["差が正で、対局数が min_games 以上なら満たす"],
  "引数": { "delta": "Specialist Elo Delta", "games": "対局数", "min_games": "必要な対局数（#349 の既定値）" },
  "戻り値": { "passes": "満たせば true" }
}
*/
bool promotion_gate_passes(double delta, std::uint64_t games, std::uint64_t min_games) {
    return delta > 0.0 && games >= min_games;
}

} /* namespace kadoka::shogi::garden */
