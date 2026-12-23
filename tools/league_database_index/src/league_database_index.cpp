#include "kadoka/league_index/league_database_index.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::league_index {

namespace {

// FNV-1a 64 ビットの初期値と素数（checksum の計算に使う）
constexpr std::uint64_t kFnvOffset = 1469598103934665603ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

// 文脈の段階の数。細かい順に fine・structural・phase_material_king・coarse
constexpr std::size_t kContextLevelCount = 4;

/*
{
  "責務": { "fnv_update": "状態に文字列を混ぜて FNV-1a の状態を進める" },
  "引数": {
    "state": "現在の状態",
    "text": "混ぜる文字列"
  },
  "戻り値": { "state": "更新後の状態" }
}
*/
std::uint64_t fnv_update(std::uint64_t state, std::string_view text) {
    // 1 バイトずつ XOR して素数を掛ける
    for (const char c : text) {
        state ^= static_cast<unsigned char>(c);
        state *= kFnvPrime;
    }
    return state;
}

/*
{
  "責務": { "hex64": "64 ビット値を 16 桁の小文字の 16 進数にする" },
  "引数": { "value": "変換する値" },
  "戻り値": { "text": "16 桁の 16 進表記" }
}
*/
std::string hex64(std::uint64_t value) {
    char buffer[17];
    std::snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(value));
    return std::string(buffer);
}

/*
{
  "責務": { "piece_name": "駒の種類を手型や文脈で使う短い固定名にする" },
  "引数": { "type": "駒の種類" },
  "戻り値": { "name": "固定名" }
}
*/
const char* piece_name(PieceType type) {
    switch (type) {
    case PieceType::Pawn:
        return "P";
    case PieceType::Lance:
        return "L";
    case PieceType::Knight:
        return "N";
    case PieceType::Silver:
        return "S";
    case PieceType::Gold:
        return "G";
    case PieceType::Bishop:
        return "B";
    case PieceType::Rook:
        return "R";
    case PieceType::King:
        return "K";
    case PieceType::ProPawn:
        return "+P";
    case PieceType::ProLance:
        return "+L";
    case PieceType::ProKnight:
        return "+N";
    case PieceType::ProSilver:
        return "+S";
    case PieceType::Horse:
        return "+B";
    case PieceType::Dragon:
        return "+R";
    case PieceType::None:
        break;
    }
    return "?";
}

/*
{
  "責務": { "piece_value": "素材の大まかな価値を返す（文脈の素材バケツに使う）" },
  "引数": { "type": "駒の種類" },
  "戻り値": { "value": "素材の価値。王は 0" },
  "補足": ["値は素材バケツの粗い区切りに使うだけで、棋力の評価には使わない（#346 暫定）"]
}
*/
int piece_value(PieceType type) {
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
    case PieceType::Horse:
        return 9;
    case PieceType::Rook:
        return 10;
    case PieceType::Dragon:
        return 12;
    case PieceType::King:
    case PieceType::None:
        break;
    }
    return 0;
}

// 持ち駒として数える基本の駒の種類
constexpr PieceType kHandTypes[] = {PieceType::Pawn, PieceType::Lance,  PieceType::Knight, PieceType::Silver,
                                    PieceType::Gold, PieceType::Bishop, PieceType::Rook};

/*
{
  "責務": { "exact_key": "SFEN から手数を除き、完全一致局面の鍵にする" },
  "引数": { "sfen": "局面の SFEN" },
  "戻り値": { "key": "盤面・手番・持ち駒の 3 項目" }
}
*/
std::string exact_key(const std::string& sfen) {
    // 先頭の 3 項目（盤面・手番・持ち駒）だけを使う。手数は比べない
    std::string key;
    std::size_t fields = 0;
    std::size_t start = 0;
    while (start < sfen.size() && fields < 3) {
        std::size_t end = sfen.find(' ', start);
        if (end == std::string::npos) {
            end = sfen.size();
        }
        if (!key.empty()) {
            key += ' ';
        }
        key += sfen.substr(start, end - start);
        ++fields;
        start = end + 1;
    }
    return key;
}

/*
{
  "責務": { "king_square": "指定の色の玉の位置を探す" },
  "引数": {
    "position": "探す局面",
    "color": "玉の色"
  },
  "戻り値": { "square": "玉の位置。盤上に無ければ空" }
}
*/
std::optional<Square> king_square(const Position& position, Color color) {
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Piece piece = position.at(Square{file, rank});
            if (piece.type == PieceType::King && piece.color == color) {
                return Square{file, rank};
            }
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "chebyshev": "2 マス間のチェス盤距離（王手の距離などに使う）" },
  "引数": {
    "lhs": "一方のマス",
    "rhs": "もう一方のマス"
  },
  "戻り値": { "distance": "最大の筋・段の差" }
}
*/
int chebyshev(Square lhs, Square rhs) {
    const int df = std::abs(static_cast<int>(lhs.file) - static_cast<int>(rhs.file));
    const int dr = std::abs(static_cast<int>(lhs.rank) - static_cast<int>(rhs.rank));
    return std::max(df, dr);
}

/*
{
  "責務": { "direction_class": "移動の向きを手番から見た相対の類型にする" },
  "処理": [
    "段の差を手番から見た前進量にする（先手は段が減る方向が前）",
    "前進量 0 は横、筋の差 0 は縦、絶対値が等しければ斜め、桂の形は桂として分類する",
    "どれにも当たらなければ other にする"
  ],
  "引数": {
    "side": "指した側",
    "from": "移動元",
    "to": "移動先"
  },
  "戻り値": { "name": "向きの類型名" }
}
*/
std::string direction_class(Color side, Square from, Square to) {
    const int df = static_cast<int>(to.file) - static_cast<int>(from.file);
    const int dr = static_cast<int>(to.rank) - static_cast<int>(from.rank);
    // 手番から見て前へ進む量（正が前）
    const int forward = side == Color::Black ? -dr : dr;
    const int abs_file = std::abs(df);
    if (forward == 0) {
        return "side_line";
    }
    if (abs_file == 0) {
        return forward > 0 ? "fwd_line" : "back_line";
    }
    if (abs_file == std::abs(forward)) {
        return forward > 0 ? "fwd_diag" : "back_diag";
    }
    if (abs_file == 1 && forward == 2) {
        return "knight_fwd";
    }
    if (abs_file == 1 && forward == -2) {
        return "knight_back";
    }
    return "other";
}

/*
{
  "責務": { "king_zone": "玉の位置を筋の 3 区分と段の 3 区分（手番から見て前・中・後）で表す" },
  "引数": {
    "position": "局面",
    "color": "玉の色"
  },
  "戻り値": { "zone": "例 LH。玉が無ければ none" }
}
*/
std::string king_zone(const Position& position, Color color) {
    const std::optional<Square> king = king_square(position, color);
    if (!king) {
        return "none";
    }
    const char* file = king->file <= 3 ? "L" : (king->file <= 6 ? "C" : "R");
    // 色ごとに自陣の側を 7 以上にそろえる（後手は段を反転する）
    const int relative_rank = color == Color::Black ? king->rank : 10 - king->rank;
    const char* rank = relative_rank >= 7 ? "H" : (relative_rank <= 3 ? "F" : "M");
    return std::string(file) + rank;
}

/*
{
  "責務": { "material_bucket": "手番側と相手の素材差を粗い区分にする" },
  "引数": {
    "position": "局面",
    "side": "基準の手番"
  },
  "戻り値": { "bucket": "区分名" }
}
*/
std::string material_bucket(const Position& position, Color side) {
    int own = 0;
    int enemy = 0;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Piece piece = position.at(Square{file, rank});
            if (piece.empty()) {
                continue;
            }
            if (piece.color == side) {
                own += piece_value(piece.type);
            } else {
                enemy += piece_value(piece.type);
            }
        }
    }
    for (const PieceType type : kHandTypes) {
        own += piece_value(type) * position.hand_count(side, type);
        enemy += piece_value(type) * position.hand_count(opposite(side), type);
    }
    const int diff = own - enemy;
    if (diff <= -6) {
        return "m6-";
    }
    if (diff < 0) {
        return "m-";
    }
    if (diff == 0) {
        return "m0";
    }
    if (diff < 6) {
        return "m+";
    }
    return "m6+";
}

/*
{
  "責務": { "hands_bucket": "手番側の持ち駒の総数を粗い区分にする" },
  "引数": {
    "position": "局面",
    "side": "基準の手番"
  },
  "戻り値": { "bucket": "h0・h1・h5 のいずれか" }
}
*/
std::string hands_bucket(const Position& position, Color side) {
    unsigned total = 0;
    for (const PieceType type : kHandTypes) {
        total += position.hand_count(side, type);
    }
    if (total == 0) {
        return "h0";
    }
    return total <= 4 ? "h1" : "h5";
}

/*
{
  "責務": { "context_keys": "局面から 4 段階の文脈キーを作る（細かい順）" },
  "処理": [
    "手番・手数の区分・素材差・両玉の区分・持ち駒の区分を集める",
    "細かい順に、fine・structural・phase_material_king・coarse の鍵を組む"
  ],
  "引数": { "position": "局面" },
  "戻り値": { "keys": "段階ごとの文脈キー（細かい順）" },
  "補足": ["鍵の内容は設計書 #346 節に書く。段階ごとに別の表で持つ"]
}
*/
std::array<std::string, kContextLevelCount> context_keys(const Position& position) {
    const Color side = position.side_to_move();
    const std::uint32_t ply = position.ply();
    // 手数の区分（区切りは暫定、#346）
    const char* phase = ply <= 40 ? "opening" : (ply <= 100 ? "middle" : "endgame");
    const std::string side_name = side == Color::Black ? "B" : "W";
    const std::string material = material_bucket(position, side);
    const std::string own_zone = king_zone(position, side);
    const std::string enemy_zone = king_zone(position, opposite(side));
    const std::string hands = hands_bucket(position, side);

    const std::string sep = "|";
    std::array<std::string, kContextLevelCount> keys;
    keys[0] = side_name + sep + phase + sep + material + sep + own_zone + sep + enemy_zone + sep + hands;
    keys[1] = side_name + sep + phase + sep + material + sep + own_zone + sep + enemy_zone;
    keys[2] = side_name + sep + phase + sep + material + sep + own_zone;
    keys[3] = side_name + sep + phase;
    return keys;
}

/*
{
  "責務": { "move_pattern": "合法手を、盤面の絶対座標に依らない手型の鍵にする" },
  "処理": [
    "打ちは駒の種類と王手の有無にする",
    "盤上の手は駒の種類、向き、距離（3 以上は 3）、取り、成り、王手、相手玉への接近を連ねる"
  ],
  "引数": {
    "position": "指す前の局面",
    "move": "合法手"
  },
  "戻り値": { "pattern": "手型の鍵" },
  "補足": ["王手の有無は Core の攻撃判定で求める"]
}
*/
std::string move_pattern(const Position& position, const Move& move) {
    const Color side = position.side_to_move();
    const Position after = position.after_move(move);
    const bool check = is_in_check(after, opposite(side));
    const std::string check_flag = check ? "1" : "0";
    if (move.is_drop()) {
        return std::string("drop|") + piece_name(move.drop_piece) + "|chk" + check_flag;
    }
    const Square from = *move.from;
    const Piece moving = position.at(from);
    const bool capture = !position.at(move.to).empty();
    // 相手玉へ近づく手かどうか（玉が無ければ false）
    bool toward_enemy = false;
    if (const std::optional<Square> enemy_king = king_square(position, opposite(side))) {
        toward_enemy = chebyshev(move.to, *enemy_king) < chebyshev(from, *enemy_king);
    }
    const int distance = std::min(chebyshev(from, move.to), 3);
    return std::string("mv|") + piece_name(moving.type) + "|" + direction_class(side, from, move.to) + "|d" +
           std::to_string(distance) + "|cap" + (capture ? "1" : "0") + "|pro" + (move.promote ? "1" : "0") + "|chk" +
           check_flag + "|tk" + (toward_enemy ? "1" : "0");
}

/*
{
  "責務": { "Decision": "棋譜の 1 手を、統計へ入れる鍵と結果に変換した一時の値" },
  "フィールド": {
    "exact_key": "完全一致局面の鍵",
    "move_usi": "指した手の USI",
    "pattern": "手型の鍵",
    "context": "段階ごとの文脈キー",
    "mover_won": "指した側が勝ったか",
    "drawn": "引き分けか"
  }
}
*/
struct Decision {
    std::string exact_key;
    std::string move_usi;
    std::string pattern;
    std::array<std::string, kContextLevelCount> context;
    bool mover_won{false};
    bool drawn{false};
};

/*
{
  "責務": { "is_eligible_result": "結果名が eligible かを判定する" },
  "引数": { "result": "結果名" },
  "戻り値": { "eligible": "black_win・white_win・draw なら true" }
}
*/
bool is_eligible_result(const std::string& result) {
    return result == "black_win" || result == "white_win" || result == "draw";
}

/*
{
  "責務": { "canonical_text": "棋譜を checksum 用の固定の文字列にする" },
  "引数": { "record": "棋譜" },
  "戻り値": { "text": "項目を区切った 1 行" }
}
*/
std::string canonical_text(const LeagueGameRecord& record) {
    std::string text = std::to_string(record.game_seq) + "|" + record.game_id + "|" + std::to_string(record.timestamp) +
                       "|" + record.family + "|" + record.result + "|" + record.start_sfen + "|";
    for (const std::string& usi : record.moves_usi) {
        text += usi;
        text += ' ';
    }
    text += '\n';
    return text;
}

/*
{
  "責務": { "argmax_index": "候補ごとの得点が最大の位置を返す。同点は USI の辞書順で最小の手" },
  "処理": [
    "得点が 0 の候補は除く",
    "最大得点の候補の中で USI が最小のものを選ぶ"
  ],
  "引数": {
    "usi": "合法手の USI 列",
    "scores": "候補ごとの得点"
  },
  "戻り値": { "index": "選んだ位置。得点が全て 0 なら空" }
}
*/
std::optional<std::size_t> argmax_index(const std::vector<std::string>& usi, const std::vector<std::uint64_t>& scores) {
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < scores.size(); ++i) {
        if (scores[i] == 0) {
            continue;
        }
        if (!best || scores[i] > scores[*best] || (scores[i] == scores[*best] && usi[i] < usi[*best])) {
            best = i;
        }
    }
    return best;
}

} // namespace

/*
{
  "責務": { "index_level_name": "段階を保存・表示用の固定名へ変換する" },
  "引数": { "level": "段階" },
  "戻り値": { "name": "固定名" }
}
*/
std::string_view index_level_name(IndexLevel level) noexcept {
    switch (level) {
    case IndexLevel::Exact:
        return "exact";
    case IndexLevel::Fine:
        return "fine";
    case IndexLevel::Structural:
        return "structural";
    case IndexLevel::PhaseMaterialKing:
        return "phase_material_king";
    case IndexLevel::Coarse:
        return "coarse";
    case IndexLevel::Global:
        return "global";
    case IndexLevel::Fallback:
        return "fallback";
    }
    return "fallback";
}

/*
{
  "責務": { "policy_reference_name": "方針を参照名（Pure/Reference の名前）へ変換する" },
  "引数": { "mode": "着手方針" },
  "戻り値": { "name": "参照名" }
}
*/
std::string_view policy_reference_name(IndexPolicyMode mode) noexcept {
    switch (mode) {
    case IndexPolicyMode::ExactFrequency:
        return "pure_league_frequency_policy_v1";
    case IndexPolicyMode::HierarchicalBackoff:
        return "pure_hierarchical_index_backoff_v1";
    case IndexPolicyMode::GlobalPattern:
        return "pure_global_move_pattern_v1";
    }
    return "pure_hierarchical_index_backoff_v1";
}

/*
{
  "責務": { "LeagueDatabaseIndex": "空の索引を設定付きで作る" },
  "引数": { "config": "集計と選択の設定" }
}
*/
LeagueDatabaseIndex::LeagueDatabaseIndex(IndexConfig config) : config_(config), checksum_state_(kFnvOffset) {}

/*
{
  "責務": { "add_game": "1局を Core で再生し、eligible なら統計へ増分に取り込む" },
  "処理": [
    "結果名を確かめ、開始局面を読み、各手を Core の合法手で検証する",
    "終局後の手が見つかったら不正として扱う",
    "途中で不正が見つかったら何も更新せず false を返す",
    "全手が有効なら統計と checksum と規模を更新する"
  ],
  "引数": { "record": "取り込む棋譜" },
  "戻り値": { "accepted": "取り込めたら true、不正なら false" },
  "副作用": { "統計": "exact・文脈・大域・系統・checksum を増分に更新する" }
}
*/
bool LeagueDatabaseIndex::add_game(const LeagueGameRecord& record) {
    if (!is_eligible_result(record.result)) {
        return false;
    }
    Position position;
    try {
        position = Position::from_sfen(record.start_sfen);
    } catch (const std::exception&) {
        return false;
    }

    // まず全手を検証して Decision を作る。途中で不正なら統計は更新しない
    std::vector<Decision> decisions;
    decisions.reserve(record.moves_usi.size());
    for (const std::string& usi : record.moves_usi) {
        if (adjudicate_terminal_position(position).status != TerminalPositionStatus::Ongoing) {
            return false;
        }
        const std::optional<Move> move = move_from_usi(position, usi);
        if (!move) {
            return false;
        }
        const Color side = position.side_to_move();
        Decision decision;
        decision.exact_key = exact_key(position.to_sfen());
        decision.move_usi = usi;
        decision.pattern = move_pattern(position, *move);
        decision.context = context_keys(position);
        decision.drawn = record.result == "draw";
        decision.mover_won = (record.result == "black_win" && side == Color::Black) ||
                             (record.result == "white_win" && side == Color::White);
        decisions.push_back(std::move(decision));
        position = position.after_move(*move);
    }

    // 検証が終わったので統計へ反映する
    for (const Decision& decision : decisions) {
        ExactStats& exact = exact_[decision.exact_key];
        ++exact.total;
        MoveStats& stats = exact.moves[decision.move_usi];
        ++stats.count;
        if (decision.mover_won) {
            ++stats.wins;
        }
        if (decision.drawn) {
            ++stats.draws;
        }
        for (std::size_t level = 0; level < kContextLevelCount; ++level) {
            ContextStats& context = levels_[level][decision.context[level]];
            ++context.samples;
            ++context.patterns[decision.pattern];
        }
        ++global_.samples;
        ++global_.patterns[decision.pattern];
    }
    ++families_[record.family];
    checksum_state_ = fnv_update(checksum_state_, canonical_text(record));
    max_game_id_ = std::max(max_game_id_, record.game_seq);
    max_timestamp_ = std::max(max_timestamp_, record.timestamp);
    ++game_count_;
    position_count_ += decisions.size();
    return true;
}

/*
{
  "責務": { "snapshot": "現在の取り込み状態を LeagueDBSnapshot として返す" },
  "戻り値": { "snapshot": "識別情報と規模" }
}
*/
LeagueDBSnapshot LeagueDatabaseIndex::snapshot() const {
    LeagueDBSnapshot result;
    result.checksum = hex64(checksum_state_);
    result.snapshot_id = "lidb-" + result.checksum;
    result.max_game_id = max_game_id_;
    result.max_timestamp = max_timestamp_;
    result.game_count = game_count_;
    result.position_count = position_count_;
    return result;
}

/*
{
  "責務": { "select": "合法手から統計に基づく 1 手を決める。同じ入力なら同じ結果になる" },
  "処理": [
    "exact の段階（方針が許す場合）で、候補の最頻手を選ぶ",
    "Hierarchical の場合、文脈の段階を細かい順に試す",
    "最後に大域の手型の段階を試す",
    "同点は USI の辞書順で最小の手にする"
  ],
  "引数": {
    "position": "着手を決める局面",
    "legal": "Core が返した合法手の列"
  },
  "戻り値": { "selection": "選んだ手の位置と段階。どの段階も使えなければ空" }
}
*/
std::optional<IndexSelection> LeagueDatabaseIndex::select(const Position& position,
                                                          const std::vector<Move>& legal) const {
    if (legal.empty()) {
        return std::nullopt;
    }
    std::vector<std::string> usi;
    usi.reserve(legal.size());
    for (const Move& move : legal) {
        usi.push_back(move_to_usi(move));
    }
    const std::uint64_t min_samples = config_.min_samples;

    // 既知局面: 完全一致局面の手の頻度（GlobalPattern では使わない）
    if (config_.mode != IndexPolicyMode::GlobalPattern) {
        const auto found = exact_.find(exact_key(position.to_sfen()));
        if (found != exact_.end() && found->second.total >= min_samples) {
            std::vector<std::uint64_t> scores;
            scores.reserve(legal.size());
            for (const std::string& text : usi) {
                const auto move = found->second.moves.find(text);
                scores.push_back(move == found->second.moves.end() ? 0 : move->second.count);
            }
            if (const std::optional<std::size_t> best = argmax_index(usi, scores)) {
                return IndexSelection{*best, IndexLevel::Exact, found->second.total};
            }
        }
    }

    // 未知局面: 文脈の段階を細かい順に試す（Hierarchical のみ）
    if (config_.mode == IndexPolicyMode::HierarchicalBackoff) {
        static constexpr IndexLevel kContextLevels[kContextLevelCount] = {
            IndexLevel::Fine, IndexLevel::Structural, IndexLevel::PhaseMaterialKing, IndexLevel::Coarse};
        const std::array<std::string, kContextLevelCount> keys = context_keys(position);
        std::vector<std::string> patterns;
        patterns.reserve(legal.size());
        for (const Move& move : legal) {
            patterns.push_back(move_pattern(position, move));
        }
        for (std::size_t level = 0; level < kContextLevelCount; ++level) {
            const auto found = levels_[level].find(keys[level]);
            if (found == levels_[level].end() || found->second.samples < min_samples) {
                continue;
            }
            std::vector<std::uint64_t> scores;
            scores.reserve(legal.size());
            for (const std::string& pattern : patterns) {
                const auto count = found->second.patterns.find(pattern);
                scores.push_back(count == found->second.patterns.end() ? 0 : count->second);
            }
            if (const std::optional<std::size_t> best = argmax_index(usi, scores)) {
                return IndexSelection{*best, kContextLevels[level], found->second.samples};
            }
        }
    }

    // 最後の段階: 大域の手型（ExactFrequency で既知局面を外れた場合もここへ戻る）
    if (global_.samples >= min_samples) {
        std::vector<std::string> patterns;
        patterns.reserve(legal.size());
        for (const Move& move : legal) {
            patterns.push_back(move_pattern(position, move));
        }
        std::vector<std::uint64_t> scores;
        scores.reserve(legal.size());
        for (const std::string& pattern : patterns) {
            const auto count = global_.patterns.find(pattern);
            scores.push_back(count == global_.patterns.end() ? 0 : count->second);
        }
        if (const std::optional<std::size_t> best = argmax_index(usi, scores)) {
            return IndexSelection{*best, IndexLevel::Global, global_.samples};
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "select_by_win_rate": "参照用。完全一致局面で勝率（引き分けは 0.5）最大の合法手を返す。公式選択には使わない" },
  "引数": {
    "position": "局面",
    "legal": "合法手の列"
  },
  "戻り値": { "index": "合法手の位置。統計が無ければ空" }
}
*/
std::optional<std::size_t> LeagueDatabaseIndex::select_by_win_rate(const Position& position,
                                                                   const std::vector<Move>& legal) const {
    const auto found = exact_.find(exact_key(position.to_sfen()));
    if (found == exact_.end()) {
        return std::nullopt;
    }
    std::optional<std::size_t> best;
    double best_rate = -1.0;
    std::string best_usi;
    for (std::size_t i = 0; i < legal.size(); ++i) {
        const std::string text = move_to_usi(legal[i]);
        const auto stats = found->second.moves.find(text);
        if (stats == found->second.moves.end() || stats->second.count == 0) {
            continue;
        }
        // 勝ちを 1、引き分けを 0.5 として数える
        const double rate = (static_cast<double>(stats->second.wins) + 0.5 * static_cast<double>(stats->second.draws)) /
                            static_cast<double>(stats->second.count);
        if (!best || rate > best_rate || (rate == best_rate && text < best_usi)) {
            best = i;
            best_rate = rate;
            best_usi = text;
        }
    }
    return best;
}

/*
{
  "責務": { "global_pattern_distribution": "大域の手型の確率分布を返す（スタイル比較用）" },
  "戻り値": { "distribution": "手型ごとの確率。合計は 1（空なら空）" }
}
*/
std::map<std::string, double> LeagueDatabaseIndex::global_pattern_distribution() const {
    std::map<std::string, double> distribution;
    if (global_.samples == 0) {
        return distribution;
    }
    const double total = static_cast<double>(global_.samples);
    for (const auto& [pattern, count] : global_.patterns) {
        distribution[pattern] = static_cast<double>(count) / total;
    }
    return distribution;
}

/*
{
  "責務": { "config": "集計と選択の設定を返す" },
  "戻り値": { "config": "設定" }
}
*/
const IndexConfig& LeagueDatabaseIndex::config() const noexcept {
    return config_;
}

/*
{
  "責務": { "family_counts": "系統ごとに取り込んだ eligible 棋譜の数を返す（人口の重みの公開値）" },
  "戻り値": { "counts": "系統名から棋譜数へのマップ。取り込みが無ければ空" }
}
*/
std::map<std::string, std::uint64_t> LeagueDatabaseIndex::family_counts() const {
    return families_;
}

/*
{
  "責務": { "family_shares": "系統ごとの棋譜数の割合を返す（人口比の公開値）" },
  "処理": ["各系統の棋譜数を、取り込んだ棋譜の総数で割る"],
  "戻り値": { "shares": "系統名から割合へのマップ。合計は 1（空なら空）" }
}
*/
std::map<std::string, double> LeagueDatabaseIndex::family_shares() const {
    std::map<std::string, double> shares;
    std::uint64_t total = 0;
    for (const auto& entry : families_) {
        total += entry.second;
    }
    if (total == 0) {
        return shares;
    }
    const double denominator = static_cast<double>(total);
    for (const auto& [family, count] : families_) {
        shares[family] = static_cast<double>(count) / denominator;
    }
    return shares;
}

/*
{
  "責務": { "freeze_league_snapshot": "開始時刻より前に確定した eligible 棋譜だけで索引を作り、以後の棋譜を参照しないようにする" },
  "処理": [
    "game_seq の昇順に並べる",
    "timestamp が game_start_timestamp 未満の棋譜だけを add_game へ渡す",
    "取り込めた棋譜で索引を作って返す"
  ],
  "引数": {
    "records": "全棋譜",
    "game_start_timestamp": "対局開始の時刻。これ以降の棋譜は参照しない",
    "config": "集計と選択の設定"
  },
  "戻り値": { "index": "凍結された索引" }
}
*/
LeagueDatabaseIndex freeze_league_snapshot(const std::vector<LeagueGameRecord>& records,
                                           std::int64_t game_start_timestamp, IndexConfig config) {
    std::vector<LeagueGameRecord> ordered = records;
    std::stable_sort(ordered.begin(), ordered.end(), [](const LeagueGameRecord& lhs, const LeagueGameRecord& rhs) {
        return lhs.game_seq < rhs.game_seq;
    });
    LeagueDatabaseIndex index(config);
    for (const LeagueGameRecord& record : ordered) {
        // 開始後に確定した棋譜は参照しない（#346 の temporal snapshot）
        if (record.timestamp < game_start_timestamp) {
            index.add_game(record);
        }
    }
    return index;
}

/*
{
  "責務": { "style_drift": "2 つの凍結索引の大域の手型分布の総変動距離を返す（Zeitgeist の比較用）" },
  "処理": ["両分布の差の絶対値の和の半分を求める"],
  "引数": {
    "lhs": "比較する一方の索引",
    "rhs": "比較するもう一方の索引"
  },
  "戻り値": { "distance": "[0,1]。同じ分布なら 0" }
}
*/
double style_drift(const LeagueDatabaseIndex& lhs, const LeagueDatabaseIndex& rhs) {
    const std::map<std::string, double> left = lhs.global_pattern_distribution();
    const std::map<std::string, double> right = rhs.global_pattern_distribution();
    std::set<std::string> keys;
    for (const auto& entry : left) {
        keys.insert(entry.first);
    }
    for (const auto& entry : right) {
        keys.insert(entry.first);
    }
    double sum = 0.0;
    for (const std::string& key : keys) {
        const auto a = left.find(key);
        const auto b = right.find(key);
        const double pa = a == left.end() ? 0.0 : a->second;
        const double pb = b == right.end() ? 0.0 : b->second;
        sum += std::abs(pa - pb);
    }
    return sum / 2.0;
}

/*
{
  "責務": { "zeitgeist_record_row": "2 つの索引 snapshot の棋風の差を、設計書へ貼る Markdown の表の 1 行にする（League Zeitgeist の記録用）" },
  "処理": ["両 snapshot_id と総変動距離を固定の書式で並べる"],
  "引数": {
    "lhs": "比較する一方の索引の識別情報",
    "rhs": "比較するもう一方の索引の識別情報",
    "distance": "style_drift の戻り値"
  },
  "戻り値": { "row": "先頭と末尾に | を付けた 1 行の文字列（改行なし）" }
}
*/
std::string zeitgeist_record_row(const LeagueDBSnapshot& lhs, const LeagueDBSnapshot& rhs, double distance) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(4);
    out << "| " << lhs.snapshot_id << " | " << rhs.snapshot_id << " | " << distance << " |";
    return out.str();
}

/*
{
  "責務": { "compare_with_go": "同一索引で既知局面の INDEX（最頻手）と GO 型（勝率最大手）の一致を数える（#346 の GO 比較ベンチ用）" },
  "処理": [
    "各 SFEN を局面にし、Core の合法手を列挙する。合法手が無い局面は飛ばす",
    "GO 型の選択が無い局面は known に数えない",
    "INDEX の選択が完全一致段階で GO 型と同じ位置なら agreed に数える",
    "agreed を known で割って一致率にする"
  ],
  "引数": {
    "index": "比べる凍結済みの索引",
    "sfens": "比べる局面の SFEN 列"
  },
  "戻り値": { "comparison": "局面数・既知局面数・一致数・一致率" },
  "エラー": { "std::invalid_argument": "SFEN が読めない場合（Position::from_sfen の例外をそのまま返す）" },
  "補足": ["公式の選択は変えない。比較の参照だけを行う"]
}
*/
GoComparison compare_with_go(const LeagueDatabaseIndex& index, const std::vector<std::string>& sfens) {
    GoComparison comparison;
    comparison.positions = sfens.size();
    for (const std::string& sfen : sfens) {
        const Position position = Position::from_sfen(sfen);
        const std::vector<Move> legal = generate_legal_moves(position);
        if (legal.empty()) {
            continue;
        }
        const std::optional<std::size_t> go = index.select_by_win_rate(position, legal);
        if (!go) {
            continue;
        }
        ++comparison.known;
        /* INDEX 側が完全一致段階で選んだ場合だけ、GO 型と同じ手かを比べる */
        const std::optional<IndexSelection> chosen = index.select(position, legal);
        if (chosen && chosen->level == IndexLevel::Exact && chosen->move_index == *go) {
            ++comparison.agreed;
        }
    }
    if (comparison.known > 0) {
        comparison.agreement_rate = static_cast<double>(comparison.agreed) / static_cast<double>(comparison.known);
    }
    return comparison;
}

/*
{
  "責務": { "league_percentile": "個体の評価値が、リーグ全体の評価値の中で占める位置を 0 から 1 で返す（中位仮説の計測用）" },
  "処理": ["自分より低い評価の割合に、同点の半分を足す"],
  "引数": {
    "rating": "対象個体の評価値",
    "ratings": "リーグ全体の評価値（空なら 0.5）"
  },
  "戻り値": { "percentile": "[0,1] の位置" }
}
*/
double league_percentile(double rating, const std::vector<double>& ratings) {
    if (ratings.empty()) {
        return 0.5;
    }
    double below = 0.0;
    double equal = 0.0;
    for (const double other : ratings) {
        if (other < rating) {
            below += 1.0;
        } else if (other == rating) {
            equal += 1.0;
        }
    }
    return (below + 0.5 * equal) / static_cast<double>(ratings.size());
}

/*
{
  "責務": { "make_league_index_participant": "凍結した索引と設定から Registry の競技個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 classical・層 raw にする",
    "snapshot_id・checksum・方針・min_samples・データ方針を config hash に入れる",
    "個体 ID を生成する"
  ],
  "引数": {
    "snapshot": "凍結した索引の識別情報",
    "config": "集計と選択の設定"
  },
  "戻り値": { "participant": "設定を含む個体" }
}
*/
best::Participant make_league_index_participant(const LeagueDBSnapshot& snapshot, const IndexConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(kLeagueIndexRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kLeagueIndexRegistryId);
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"data_access_policy", std::string(kDataAccessPolicy)},
        {"snapshot_id", snapshot.snapshot_id},
        {"checksum", snapshot.checksum},
        {"schema_version", std::to_string(snapshot.schema_version)},
        {"eligible_filter", snapshot.eligible_filter},
        {"policy", std::string(policy_reference_name(config.mode))},
        {"min_samples", std::to_string(config.min_samples)},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "instant"}});
    participant.id = best::participant_id(participant);
    return participant;
}

/*
{
  "責務": { "register_league_index_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": {
    "registry": "登録先の共通 Registry",
    "snapshot": "凍結した索引の識別情報",
    "config": "集計と選択の設定"
  },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_league_index_participant(best::ParticipantRegistry& registry,
                                                    const LeagueDBSnapshot& snapshot, const IndexConfig& config) {
    best::Participant participant = make_league_index_participant(snapshot, config);
    registry.register_participant(participant);
    return participant;
}

/*
{
  "責務": { "evaluate_middle_rank": "索引個体の評価値がリーグの中位に入るかを、リーグ全体の評価値から判定する（中位仮説の実測用）" },
  "処理": [
    "リーグ評価が空、または評価値・帯の幅が不正なら例外を投げる",
    "リーグ評価の中央値を求める",
    "league_percentile で位置を求める",
    "位置と 0.5 の差が帯の半幅以下なら中位とする"
  ],
  "引数": {
    "index_rating": "索引個体の評価値（リーグ対局などで実測した値）",
    "league_ratings": "リーグ全体の評価値",
    "band_half_width": "中位の帯の半幅。0 以上 0.5 以下"
  },
  "戻り値": { "evaluation": "実測結果" },
  "エラー": { "std::invalid_argument": "リーグ評価が空、有限でない値がある、または帯の幅が範囲外" }
}
*/
MiddleRankEvaluation evaluate_middle_rank(double index_rating, const std::vector<double>& league_ratings,
                                          double band_half_width) {
    if (league_ratings.empty()) {
        throw std::invalid_argument("リーグの評価が空です");
    }
    if (!std::isfinite(index_rating)) {
        throw std::invalid_argument("索引の評価値が有限ではありません");
    }
    if (!(band_half_width >= 0.0 && band_half_width <= 0.5)) {
        throw std::invalid_argument("中位の帯の半幅は 0 以上 0.5 以下にしてください");
    }
    std::vector<double> sorted = league_ratings;
    for (const double value : sorted) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("リーグの評価値が有限ではありません");
        }
    }
    std::sort(sorted.begin(), sorted.end());
    const std::size_t middle = sorted.size() / 2;
    const double median = sorted.size() % 2 == 1 ? sorted[middle] : (sorted[middle - 1] + sorted[middle]) / 2.0;

    MiddleRankEvaluation evaluation;
    evaluation.rating = index_rating;
    evaluation.median = median;
    evaluation.distance_from_median = std::abs(index_rating - median);
    evaluation.percentile = league_percentile(index_rating, league_ratings);
    evaluation.in_middle_band = std::abs(evaluation.percentile - 0.5) <= band_half_width;
    return evaluation;
}

/*
{
  "責務": { "middle_rank_record_row": "中位仮説の実測結果を、設計書へ貼る Markdown の表の 1 行にする" },
  "処理": ["索引の snapshot_id・評価値・中央値・距離・位置・中位の可否を固定の書式で並べる"],
  "引数": {
    "snapshot": "評価した索引の識別情報",
    "evaluation": "実測結果"
  },
  "戻り値": { "row": "先頭と末尾に | を付けた 1 行の文字列（改行なし）" }
}
*/
std::string middle_rank_record_row(const LeagueDBSnapshot& snapshot, const MiddleRankEvaluation& evaluation) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(4);
    out << "| " << snapshot.snapshot_id << " | " << evaluation.rating << " | " << evaluation.median << " | "
        << evaluation.distance_from_median << " | " << evaluation.percentile << " | "
        << (evaluation.in_middle_band ? "yes" : "no") << " |";
    return out.str();
}

} // namespace kadoka::shogi::league_index
