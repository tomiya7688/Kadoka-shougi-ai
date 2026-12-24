#include "kadoka/kirari_policy/kirari_policy.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::kirari {

namespace {

// 盤の升数と駒の表現。駒種は Pawn から Dragon までの 14 種
constexpr std::size_t kSquareCount = 81;
constexpr std::size_t kPieceKinds = 14;
constexpr std::size_t kHandTypes = 7;

// 局面側の入力: 升 × 自分/相手 28 種の one-hot、続いて持ち駒（自分 7・相手 7）
constexpr std::size_t kPieceCodes = 2 * kPieceKinds;
constexpr std::size_t kBoardInputDim = kSquareCount * kPieceCodes;
constexpr std::size_t kHandInputOffset = kBoardInputDim;
constexpr std::size_t kStateInputDim = kHandInputOffset + 2 * kHandTypes;

// 遷移スロットの成分: 移動先 81、移動元 82（打ちは 81 番）、捕獲・成り・手番・存在・欠損
constexpr std::size_t kSlotToOffset = 0;
constexpr std::size_t kSlotFromOffset = kSquareCount;
constexpr std::size_t kSlotCaptureOffset = kSlotFromOffset + kSquareCount + 1;
constexpr std::size_t kSlotPromoteOffset = kSlotCaptureOffset + 1;
constexpr std::size_t kSlotSelfOffset = kSlotPromoteOffset + 1;
constexpr std::size_t kSlotPresentOffset = kSlotSelfOffset + 1;
constexpr std::size_t kSlotMissingOffset = kSlotPresentOffset + 1;
constexpr std::size_t kSlotDim = kSlotMissingOffset + 1;

// 着手側の入力の区切り
constexpr std::size_t kMoveFromOffset = 0;
constexpr std::size_t kMoveToOffset = kSquareCount + 1;
constexpr std::size_t kMovePieceOffset = kMoveToOffset + kSquareCount;
constexpr std::size_t kMovePromoteOffset = kMovePieceOffset + kPieceKinds;
constexpr std::size_t kMoveCapturedOffset = kMovePromoteOffset + 1;

static_assert(kMoveCapturedOffset + kPieceKinds == kMoveInputDim, "move input layout must match the dimension");

/*
{
  "責務": { "square_index": "升の座標を Position の盤の添字に直す" },
  "処理": ["段を 9 倍して筋を足す。Position::index_of と同じ式を使う"],
  "引数": { "square": "1..9 の筋と段を持つ升" },
  "戻り値": { "index": "0 から 80 の盤の添字" }
}
*/
std::size_t square_index(Square square) {
    return (static_cast<std::size_t>(square.rank) - 1U) * 9U + (static_cast<std::size_t>(square.file) - 1U);
}

/*
{
  "責務": { "perspective_index": "盤の添字を手番から見た向きに直す。先手番はそのまま、後手番は 180 度回転する" },
  "処理": ["後手番なら 80 から添字を引く。180 度回転は升の対応を保ったまま先後の見え方を揃える"],
  "引数": {
    "index": "盤の添字 0 から 80",
    "side": "手番"
  },
  "戻り値": { "index": "手番から見た盤の添字" },
  "補足": ["先後反転した同形の局面が同じ入力になるための変換（未来情報は使わない）"]
}
*/
std::size_t perspective_index(std::size_t index, Color side) {
    return side == Color::Black ? index : kSquareCount - 1U - index;
}

/*
{
  "責務": { "piece_kind_offset": "駒種を 0 から 13 の添字にする。None は呼び出し側で除く" },
  "引数": { "type": "駒種（None 以外）" },
  "戻り値": { "offset": "Pawn を 0、Dragon を 13 とする添字" }
}
*/
std::size_t piece_kind_offset(PieceType type) {
    return static_cast<std::size_t>(type) - 1U;
}

/*
{
  "責務": { "Transition": "連続する 2 局面の間の 1 手の要点（移動元・移動先・捕獲・成り・手番）を保持する" },
  "フィールド": {
    "present": "解析できた遷移なら true。解析できない組は欠損扱い",
    "has_from": "盤上の移動なら true。打ちなら false",
    "from_index": "移動元の盤の添字。打ちでは無効",
    "to_index": "移動先の盤の添字",
    "capture": "移動先に相手の駒があった",
    "promote": "成ったと判定できた",
    "self": "動かした側が現局面の手番と同じ"
  }
}
*/
struct Transition {
    bool present{false};
    bool has_from{false};
    std::size_t from_index{0};
    std::size_t to_index{0};
    bool capture{false};
    bool promote{false};
    bool self{false};
};

/*
{
  "責務": { "derive_transition": "連続する 2 局面から 1 手の移動を盤の差分で読み取る" },
  "処理": [
    "手番側の駒が消えた升を移動元の候補、手番側の駒が現れた升を移動先の候補とする",
    "移動元が 1 つ、移動先が 1 つなら盤上の移動とし、移動先の相手駒で捕獲、駒種の変化で成りを判定する",
    "移動元が無く移動先が 1 つなら打ちとする",
    "それ以外は解析不能として present を false にする"
  ],
  "引数": {
    "before": "着手前の局面",
    "after": "着手後の局面",
    "current_side": "現局面の手番。self の基準"
  },
  "戻り値": { "transition": "読み取った遷移" },
  "補足": ["盤の差分だけを使い、着手の記録は使わない。未来の局面は読まない"]
}
*/
Transition derive_transition(const Position& before, const Position& after, Color current_side) {
    Transition result;
    const Color mover = before.side_to_move();
    const Board& previous = before.board();
    const Board& next = after.board();
    std::vector<std::size_t> vacated;
    std::vector<std::size_t> arrived;
    for (std::size_t i = 0; i < kSquareCount; ++i) {
        const bool was_mover = !previous[i].empty() && previous[i].color == mover;
        const bool is_mover = !next[i].empty() && next[i].color == mover;
        if (was_mover && !is_mover) {
            vacated.push_back(i);
        }
        if (is_mover && !was_mover) {
            arrived.push_back(i);
        }
    }
    if (arrived.size() != 1U) {
        return result;
    }
    result.to_index = arrived.front();
    result.self = mover == current_side;
    if (vacated.size() == 1U) {
        result.present = true;
        result.has_from = true;
        result.from_index = vacated.front();
        result.capture = !previous[result.to_index].empty();
        result.promote = previous[result.from_index].type != next[result.to_index].type;
        return result;
    }
    if (vacated.empty()) {
        result.present = true;
        return result;
    }
    return Transition{};
}

/*
{
  "責務": { "validate_config": "設定の範囲を確かめ、外れた値を拒否する" },
  "処理": [
    "履歴長は kMaxHistoryLength 以下にする",
    "隠れ層は 1 以上 256 以下にする",
    "init_scale と intuition_margin は 0 以上の有限値にする",
    "top_k は 1 以上、temperature は正の有限値にする"
  ],
  "引数": { "config": "検査する設定" },
  "エラー": { "std::invalid_argument": "範囲外の値" }
}
*/
void validate_config(const KirariPolicyConfig& config) {
    if (config.history_length > kMaxHistoryLength) {
        throw std::invalid_argument("kirari history_length must be at most 64");
    }
    if (config.hidden_dim == 0U || config.hidden_dim > 256U) {
        throw std::invalid_argument("kirari hidden_dim must be between 1 and 256");
    }
    if (!std::isfinite(config.init_scale) || config.init_scale < 0.0) {
        throw std::invalid_argument("kirari init_scale must be a finite non-negative value");
    }
    if (!std::isfinite(config.intuition_margin) || config.intuition_margin < 0.0) {
        throw std::invalid_argument("kirari intuition_margin must be a finite non-negative value");
    }
    if (config.top_k == 0U) {
        throw std::invalid_argument("kirari top_k must be at least 1");
    }
    if (!std::isfinite(config.temperature) || config.temperature <= 0.0) {
        throw std::invalid_argument("kirari temperature must be a positive finite value");
    }
}

/*
{
  "責務": { "splitmix64": "状態を進めて決定的な 64 bit 乱数を返す。処理系に依存しない" },
  "引数": { "state": "乱数の内部状態。呼ぶたびに進む" },
  "戻り値": { "value": "64 bit の一様な乱数" },
  "副作用": { "state": "1 つ進む" }
}
*/
std::uint64_t splitmix64(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31U);
}

/*
{
  "責務": { "unit_from": "64 bit 乱数を [0,1) の実数にする" },
  "引数": { "value": "64 bit の乱数" },
  "戻り値": { "unit": "上位 53 bit を 2^-53 倍した値" }
}
*/
double unit_from(std::uint64_t value) {
    return static_cast<double>(value >> 11U) * (1.0 / 9007199254740992.0);
}

/*
{
  "責務": { "fnv1a": "文字列から決定的なハッシュを作る。局面ごとの SampleTopK の種に使う" },
  "引数": { "text": "ハッシュ対象の文字列" },
  "戻り値": { "hash": "FNV-1a の 64 bit 値" }
}
*/
std::uint64_t fnv1a(const std::string& text) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const char ch : text) {
        hash ^= static_cast<std::uint64_t>(static_cast<unsigned char>(ch));
        hash *= 1099511628211ULL;
    }
    return hash;
}

/*
{
  "責務": { "ranked_indices": "logit の並びを、最大の手が先頭になる順に並べる。同点は手の並びが先のものを先にする" },
  "引数": { "logits": "合法手ごとの logit" },
  "戻り値": { "order": "logit の降順・同点は添字の昇順に並べた添字列" }
}
*/
std::vector<std::size_t> ranked_indices(const std::vector<double>& logits) {
    std::vector<std::size_t> order(logits.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&logits](std::size_t lhs, std::size_t rhs) { return logits[lhs] > logits[rhs]; });
    return order;
}

/*
{
  "責務": { "sample_top_k": "上位 top_k 手から温度付き softmax で seed 付きに 1 手を抽出する" },
  "処理": [
    "上位 top_k 手の logit を温度で割り、最大値を引いて指数をとる",
    "局面ごとの種から乱数を 1 つ作り、累積の重みで手を選ぶ"
  ],
  "引数": {
    "order": "logit の降順に並べた添字列",
    "logits": "合法手ごとの logit",
    "config": "top_k と温度と seed",
    "position_key": "局面を表す文字列。同じ局面なら同じ抽出になる"
  },
  "戻り値": { "index": "抽出された合法手の添字" }
}
*/
std::size_t sample_top_k(const std::vector<std::size_t>& order, const std::vector<double>& logits,
                         const KirariPolicyConfig& config, const std::string& position_key) {
    const std::size_t count = std::min<std::size_t>(config.top_k, order.size());
    const double top = logits[order.front()];
    std::vector<double> weights(count);
    double total = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
        weights[i] = std::exp((logits[order[i]] - top) / config.temperature);
        total += weights[i];
    }
    std::uint64_t state = config.seed ^ fnv1a(position_key);
    const double pick = unit_from(splitmix64(state)) * total;
    double accumulated = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
        accumulated += weights[i];
        if (pick < accumulated) {
            return order[i];
        }
    }
    return order[count - 1U];
}

/*
{
  "責務": { "is_flow_changed": "直近の遷移が捕獲か成りだったかを返す（trace の直感ラベル用）" },
  "引数": { "transition": "直近の遷移" },
  "戻り値": { "changed": "捕獲か成りなら true" }
}
*/
bool is_flow_changed(const Transition& transition) {
    return transition.present && (transition.capture || transition.promote);
}

/*
{
  "責務": { "repetition_excluded_moves": "各合法手を指した後の局面を Core の千日手判定にかけ、判定が None 以外の手に除外の印を付ける（Issue #469）" },
  "処理": [
    "履歴の末尾に着手後の局面を足した列で adjudicate_repetition を呼ぶ",
    "判定が None 以外（同形反復の引き分けや連続王手の反則）なら除外する",
    "履歴の列は 1 本の vector を使い回し、手ごとに末尾を取り除く"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "局面履歴。末尾は position",
    "moves": "Core が列挙した合法手"
  },
  "戻り値": { "excluded": "合法手ごとに、除外するなら true" },
  "補足": [
    "全ての手が除外される場合の扱いは呼び出し側が決める（仮の既定は全手から選ぶ。#469）",
    "履歴は呼び出し側が渡した窓をそのまま使う。窓より前の反復は判定できない（#469）"
  ]
}
*/
std::vector<bool> repetition_excluded_moves(const Position& position, std::span<const Position> history,
                                            const std::vector<Move>& moves) {
    std::vector<bool> excluded(moves.size(), false);
    std::vector<Position> extended(history.begin(), history.end());
    for (std::size_t i = 0; i < moves.size(); ++i) {
        extended.push_back(position.after_move(moves[i]));
        excluded[i] = adjudicate_repetition(extended).status != RepetitionStatus::None;
        extended.pop_back();
    }
    return excluded;
}

} // namespace

/*
{
  "責務": { "input_dimension": "履歴長 H の入力全体の幅を返す" },
  "引数": { "history_length": "直近の遷移数 H" },
  "戻り値": { "dimension": "局面側の幅と H 個の遷移スロットの幅の合計" }
}
*/
std::size_t input_dimension(std::uint32_t history_length) {
    return kStateInputDim + static_cast<std::size_t>(history_length) * kSlotDim;
}

/*
{
  "責務": { "build_position_input": "現局面と直近 H 手の遷移から、局面側の疎な入力を作る" },
  "処理": [
    "履歴の末尾が現局面と一致することを確かめる",
    "盤上の駒を手番基準の 28 種の one-hot にする",
    "持ち駒を手番基準で 7 種ずつ枚数にする",
    "新しい遷移から H 個まで、遷移の成分とスロットの存在成分を入れる。足りない分は欠損成分にする"
  ],
  "引数": {
    "position": "現局面",
    "history": "局面履歴。末尾は position",
    "history_length": "使う遷移数 H"
  },
  "戻り値": { "entries": "非ゼロの成分の列" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が position と一致しない" }
}
*/
std::vector<SparseEntry> build_position_input(const Position& position, std::span<const Position> history,
                                              std::uint32_t history_length) {
    if (history.empty() || !detail::same_position(history.back(), position)) {
        throw std::invalid_argument("kirari history must end at the position");
    }
    const Color side = position.side_to_move();
    std::vector<SparseEntry> entries;
    entries.reserve(kSquareCount + 2U * kHandTypes + static_cast<std::size_t>(history_length) * 4U);

    const Board& board = position.board();
    for (std::size_t square = 0; square < kSquareCount; ++square) {
        const Piece& piece = board[square];
        if (piece.empty()) {
            continue;
        }
        const std::size_t side_offset = piece.color == side ? 0U : kPieceKinds;
        const auto code = static_cast<std::uint32_t>(side_offset + piece_kind_offset(piece.type));
        entries.push_back({static_cast<std::uint32_t>(perspective_index(square, side) * kPieceCodes + code), 1.0});
    }

    const Hands& hands = position.hands();
    const auto& own = side == Color::Black ? hands.black : hands.white;
    const auto& opponent = side == Color::Black ? hands.white : hands.black;
    for (std::size_t type = 0; type < kHandTypes; ++type) {
        if (own[type] > 0U) {
            entries.push_back({static_cast<std::uint32_t>(kHandInputOffset + type), own[type] / 4.0});
        }
        if (opponent[type] > 0U) {
            entries.push_back({static_cast<std::uint32_t>(kHandInputOffset + kHandTypes + type), opponent[type] / 4.0});
        }
    }

    for (std::uint32_t slot = 0; slot < history_length; ++slot) {
        const std::size_t base = kStateInputDim + static_cast<std::size_t>(slot) * kSlotDim;
        // スロット 0 は最も新しい遷移 history[n-2] → history[n-1]。足りなければ欠損にする
        if (history.size() < static_cast<std::size_t>(slot) + 2U) {
            entries.push_back({static_cast<std::uint32_t>(base + kSlotMissingOffset), 1.0});
            continue;
        }
        const std::size_t newest = history.size() - 1U - slot;
        const Transition transition = derive_transition(history[newest - 1U], history[newest], side);
        if (!transition.present) {
            entries.push_back({static_cast<std::uint32_t>(base + kSlotMissingOffset), 1.0});
            continue;
        }
        entries.push_back(
            {static_cast<std::uint32_t>(base + kSlotToOffset + perspective_index(transition.to_index, side)), 1.0});
        const std::size_t from = transition.has_from ? perspective_index(transition.from_index, side) : kSquareCount;
        entries.push_back({static_cast<std::uint32_t>(base + kSlotFromOffset + from), 1.0});
        if (transition.capture) {
            entries.push_back({static_cast<std::uint32_t>(base + kSlotCaptureOffset), 1.0});
        }
        if (transition.promote) {
            entries.push_back({static_cast<std::uint32_t>(base + kSlotPromoteOffset), 1.0});
        }
        if (transition.self) {
            entries.push_back({static_cast<std::uint32_t>(base + kSlotSelfOffset), 1.0});
        }
        entries.push_back({static_cast<std::uint32_t>(base + kSlotPresentOffset), 1.0});
    }
    return entries;
}

/*
{
  "責務": { "build_move_input": "現局面で着手する手を、疎な入力（移動元・移動先・駒種・成り・捕獲駒）にする" },
  "処理": [
    "移動元が無ければ打ちとして移動元の成分を 81 に置く",
    "移動先、動かす駒種、成り、移動先の駒（捕獲駒）があれば、それぞれの成分を足す"
  ],
  "引数": {
    "position": "着手前の局面",
    "move": "合法手として生成された手"
  },
  "戻り値": { "entries": "非ゼロの成分の列" },
  "補足": ["打ちの駒種は drop_piece を使う"]
}
*/
std::vector<SparseEntry> build_move_input(const Position& position, const Move& move) {
    std::vector<SparseEntry> entries;
    entries.reserve(5);
    const Color side = position.side_to_move();
    PieceType moved = move.drop_piece;
    if (move.from) {
        entries.push_back(
            {static_cast<std::uint32_t>(kMoveFromOffset + perspective_index(square_index(*move.from), side)), 1.0});
        moved = position.at(*move.from).type;
    } else {
        entries.push_back({static_cast<std::uint32_t>(kMoveFromOffset + kSquareCount), 1.0});
    }
    entries.push_back(
        {static_cast<std::uint32_t>(kMoveToOffset + perspective_index(square_index(move.to), side)), 1.0});
    if (moved != PieceType::None) {
        entries.push_back({static_cast<std::uint32_t>(kMovePieceOffset + piece_kind_offset(moved)), 1.0});
    }
    if (move.promote) {
        entries.push_back({static_cast<std::uint32_t>(kMovePromoteOffset), 1.0});
    }
    const Piece& target = position.at(move.to);
    if (!target.empty()) {
        entries.push_back({static_cast<std::uint32_t>(kMoveCapturedOffset + piece_kind_offset(target.type)), 1.0});
    }
    return entries;
}

/*
{
  "責務": { "KirariPolicyNetwork": "設定から未学習の重みを作る" },
  "処理": [
    "設定を検証する",
    "seed から splitmix64 で隠れ層の重み、着手側の重み、出力層の重みを ±init_scale の一様乱数にする",
    "隠れ層のバイアスは 0 にする"
  ],
  "引数": { "config": "入力幅・隠れ層・初期重みの設定" },
  "副作用": { "重み": "内部の重みを作る" },
  "エラー": { "std::invalid_argument": "設定が範囲外" }
}
*/
KirariPolicyNetwork::KirariPolicyNetwork(const KirariPolicyConfig& config)
    : history_length_(config.history_length), hidden_(config.hidden_dim),
      input_dim_(input_dimension(config.history_length)), w_input_(hidden_ * input_dim_, 0.0),
      w_move_(hidden_ * kMoveInputDim, 0.0), bias_(hidden_, 0.0), out_(hidden_, 0.0) {
    validate_config(config);
    std::uint64_t state = config.seed;
    const auto draw = [&state, &config]() { return (2.0 * unit_from(splitmix64(state)) - 1.0) * config.init_scale; };
    for (double& weight : w_input_) {
        weight = draw();
    }
    for (double& weight : w_move_) {
        weight = draw();
    }
    for (double& weight : out_) {
        weight = draw();
    }
}

/*
{
  "責務": { "score_moves": "合法手の列それぞれの方策 logit を返す" },
  "処理": [
    "局面側の入力から隠れ層の前活性を 1 回だけ作る",
    "各手について着手入力を作り、前活性に足して tanh を通し、出力層の重みで和をとる"
  ],
  "引数": {
    "position": "現局面",
    "history": "局面履歴。末尾は position",
    "moves": "Core の合法手の列"
  },
  "戻り値": { "logits": "moves と同じ長さの logit 列" },
  "エラー": { "std::invalid_argument": "履歴が不正" },
  "補足": ["合法手以外は入力されない前提。合法性は Core の列挙に任せる"]
}
*/
std::vector<double> KirariPolicyNetwork::score_moves(const Position& position, std::span<const Position> history,
                                                     const std::vector<Move>& moves) const {
    const std::vector<SparseEntry> state = build_position_input(position, history, history_length_);
    std::vector<double> pre(bias_);
    for (const SparseEntry& entry : state) {
        for (std::size_t unit = 0; unit < hidden_; ++unit) {
            pre[unit] += w_input_[unit * input_dim_ + entry.index] * entry.value;
        }
    }
    std::vector<double> logits;
    logits.reserve(moves.size());
    for (const Move& move : moves) {
        const std::vector<SparseEntry> move_input = build_move_input(position, move);
        double logit = 0.0;
        for (std::size_t unit = 0; unit < hidden_; ++unit) {
            double activation = pre[unit];
            for (const SparseEntry& entry : move_input) {
                activation += w_move_[unit * kMoveInputDim + entry.index] * entry.value;
            }
            logit += out_[unit] * std::tanh(activation);
        }
        logits.push_back(logit);
    }
    return logits;
}

/*
{
  "責務": { "history_length": "使う遷移数 H を返す" },
  "戻り値": { "history_length": "設定どおりの H" }
}
*/
std::uint32_t KirariPolicyNetwork::history_length() const noexcept {
    return history_length_;
}

/*
{
  "責務": { "parameter_count": "モデルの重みの総数を返す（モデルサイズの測定に使う）" },
  "処理": ["隠れ層・着手側・バイアス・出力層の重みの個数を合計する"],
  "戻り値": { "count": "保存テキストに書かれる重みの総数" }
}
*/
std::size_t KirariPolicyNetwork::parameter_count() const noexcept {
    return w_input_.size() + w_move_.size() + bias_.size() + out_.size();
}

/*
{
  "責務": { "train_step_cross_entropy": "教師の着手 1 手について、合法手上の softmax 交差エントロピーで重みを 1 回だけ更新する" },
  "処理": [
    "入力と引数を検証する",
    "合法手ごとに着手入力と隠れ層の活性 tanh(前活性 + 着手側の和) を作り、logit を求める",
    "softmax の確率から教師の手の損失を求める",
    "logit の勾配から出力層・着手側・局面側・バイアスの勾配を、更新前の重みで求める",
    "勾配を学習率で掛けて重みを引く"
  ],
  "引数": {
    "position": "現局面",
    "history": "局面履歴。末尾は position",
    "moves": "Core の合法手の列",
    "teacher_index": "教師の着手の添字",
    "learning_rate": "学習率"
  },
  "戻り値": { "loss": "更新前の損失" },
  "副作用": { "重み": "一回の勾配降下で更新する" },
  "エラー": { "std::invalid_argument": "入力が不正（重みは変わらない）" },
  "補足": ["局面側の入力は score_moves と同じ前活性の式を使う"]
}
*/
double KirariPolicyNetwork::train_step_cross_entropy(const Position& position, std::span<const Position> history,
                                                     const std::vector<Move>& moves, std::size_t teacher_index,
                                                     double learning_rate) {
    if (moves.empty() || teacher_index >= moves.size()) {
        throw std::invalid_argument("kirari teacher_index must index a legal move");
    }
    if (!std::isfinite(learning_rate) || learning_rate <= 0.0) {
        throw std::invalid_argument("kirari learning_rate must be a positive finite value");
    }
    const std::vector<SparseEntry> state = build_position_input(position, history, history_length_);
    std::vector<double> pre(bias_);
    for (const SparseEntry& entry : state) {
        for (std::size_t unit = 0; unit < hidden_; ++unit) {
            pre[unit] += w_input_[unit * input_dim_ + entry.index] * entry.value;
        }
    }

    // 合法手ごとの着手入力と隠れ層の活性（tanh の値）、logit を作る
    const std::size_t count = moves.size();
    std::vector<std::vector<SparseEntry>> move_inputs;
    move_inputs.reserve(count);
    std::vector<std::vector<double>> activations(count, std::vector<double>(hidden_, 0.0));
    std::vector<double> logits(count, 0.0);
    for (std::size_t move = 0; move < count; ++move) {
        move_inputs.push_back(build_move_input(position, moves[move]));
        for (std::size_t unit = 0; unit < hidden_; ++unit) {
            double activation = pre[unit];
            for (const SparseEntry& entry : move_inputs[move]) {
                activation += w_move_[unit * kMoveInputDim + entry.index] * entry.value;
            }
            const double value = std::tanh(activation);
            activations[move][unit] = value;
            logits[move] += out_[unit] * value;
        }
    }

    // softmax の確率と教師の手の損失（数値安定のため最大値を引く）
    const double top = *std::max_element(logits.begin(), logits.end());
    double denominator = 0.0;
    for (const double logit : logits) {
        denominator += std::exp(logit - top);
    }
    std::vector<double> probabilities(count, 0.0);
    for (std::size_t move = 0; move < count; ++move) {
        probabilities[move] = std::exp(logits[move] - top) / denominator;
    }
    const double loss = -(logits[teacher_index] - top - std::log(denominator));

    // 勾配は更新前の重みから作り、最後にまとめて適用する
    std::vector<double> grad_out(hidden_, 0.0);
    std::vector<double> grad_pre(hidden_, 0.0);
    std::vector<double> grad_move(hidden_ * kMoveInputDim, 0.0);
    for (std::size_t move = 0; move < count; ++move) {
        const double logit_grad = probabilities[move] - (move == teacher_index ? 1.0 : 0.0);
        for (std::size_t unit = 0; unit < hidden_; ++unit) {
            const double value = activations[move][unit];
            grad_out[unit] += logit_grad * value;
            // 活性の前の値に対する勾配（tanh の微分は 1 - tanh^2）
            const double activation_grad = logit_grad * out_[unit] * (1.0 - value * value);
            grad_pre[unit] += activation_grad;
            for (const SparseEntry& entry : move_inputs[move]) {
                grad_move[unit * kMoveInputDim + entry.index] += activation_grad * entry.value;
            }
        }
    }
    for (std::size_t unit = 0; unit < hidden_; ++unit) {
        out_[unit] -= learning_rate * grad_out[unit];
        bias_[unit] -= learning_rate * grad_pre[unit];
        for (const SparseEntry& entry : state) {
            w_input_[unit * input_dim_ + entry.index] -= learning_rate * grad_pre[unit] * entry.value;
        }
    }
    for (std::size_t index = 0; index < grad_move.size(); ++index) {
        w_move_[index] -= learning_rate * grad_move[index];
    }
    return loss;
}

/*
{
  "責務": { "save_text": "重みと構造を、読み戻せる 1 つのテキストにする" },
  "処理": [
    "形式名と版、H、隠れ層の幅、局面側の入力幅を 1 行ずつ書く",
    "各重み列を空白区切りで 17 桁の有効数字で書く"
  ],
  "戻り値": { "text": "保存用のテキスト" }
}
*/
std::string KirariPolicyNetwork::save_text() const {
    std::ostringstream out;
    out << std::setprecision(17);
    out << "kirari_policy_weights v1\n";
    out << history_length_ << ' ' << hidden_ << ' ' << input_dim_ << '\n';
    const auto write_block = [&out](const std::vector<double>& values) {
        for (std::size_t index = 0; index < values.size(); ++index) {
            out << (index == 0 ? "" : " ") << values[index];
        }
        out << '\n';
    };
    write_block(w_input_);
    write_block(w_move_);
    write_block(bias_);
    write_block(out_);
    return out.str();
}

/*
{
  "責務": { "load_text": "save_text の出力から重みを復元する" },
  "処理": [
    "形式名と版を確かめる",
    "H・隠れ層の幅・入力幅を符号付きで読み、範囲を確かめてから構造を作る",
    "各重みを読み、有限値であることを確かめる",
    "末尾に余分な値があれば拒否する"
  ],
  "引数": { "text": "save_text が作ったテキスト" },
  "戻り値": { "network": "保存時と同じ構造と重み" },
  "エラー": { "std::invalid_argument": "形式・版・範囲・個数・有限性のいずれかが不正" }
}
*/
KirariPolicyNetwork KirariPolicyNetwork::load_text(const std::string& text) {
    const auto reject = [](const char* message) { throw std::invalid_argument(message); };
    std::istringstream in(text);
    std::string magic;
    std::string version;
    if (!(in >> magic >> version) || magic != "kirari_policy_weights" || version != "v1") {
        reject("kirari weights header must be kirari_policy_weights v1");
    }
    // 負の値を符号なしに読むと巨大な値になるため、符号付きで読んでから範囲を確かめる
    long long history = 0;
    long long hidden = 0;
    long long input_dim = 0;
    if (!(in >> history >> hidden >> input_dim)) {
        reject("kirari weights shape is missing");
    }
    if (history < 0 || history > static_cast<long long>(kMaxHistoryLength)) {
        reject("kirari weights history_length is out of range");
    }
    if (hidden < 1 || hidden > 256) {
        reject("kirari weights hidden_dim is out of range");
    }
    KirariPolicyConfig config;
    config.history_length = static_cast<std::uint32_t>(history);
    config.hidden_dim = static_cast<std::uint32_t>(hidden);
    config.init_scale = 0.0;
    KirariPolicyNetwork network(config);
    if (input_dim != static_cast<long long>(network.input_dim_)) {
        reject("kirari weights input_dim does not match history_length");
    }
    const auto read_block = [&in, &reject](std::vector<double>& values) {
        for (double& value : values) {
            if (!(in >> value) || !std::isfinite(value)) {
                reject("kirari weights value is missing or not finite");
            }
        }
    };
    read_block(network.w_input_);
    read_block(network.w_move_);
    read_block(network.bias_);
    read_block(network.out_);
    std::string extra;
    if (in >> extra) {
        reject("kirari weights has trailing data");
    }
    return network;
}

/*
{
  "責務": { "KirariPolicyEngine": "設定を受けて Engine を作る" },
  "引数": { "config": "入力幅・重み・選択方式の設定" },
  "エラー": { "std::invalid_argument": "設定が範囲外" }
}
*/
KirariPolicyEngine::KirariPolicyEngine(KirariPolicyConfig config) : config_(config), network_(config_) {}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "kirari_policy" }
}
*/
std::string KirariPolicyEngine::name() const {
    return "kirari_policy";
}

/*
{
  "責務": { "search": "履歴なしの探索。現局面だけを履歴とみなして方策で 1 手を選ぶ" },
  "引数": {
    "position": "探索対象の局面",
    "limits": "時間・ノード・深さの上限。使わない"
  },
  "戻り値": { "result": "探索結果。info に停止理由を書く" }
}
*/
SearchResult KirariPolicyEngine::search(const Position& position, const SearchLimits& limits) {
    static_cast<void>(limits);
    const Position single[1] = {position};
    return decide(position, std::span<const Position>(single, 1));
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool KirariPolicyEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理し、直近 H 手の遷移を方策の入力にする" },
  "処理": [
    "履歴が空、または末尾が探索対象と一致しなければ std::invalid_argument を投げる",
    "探索本体へ履歴を渡す"
  ],
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
SearchResult KirariPolicyEngine::search(const SearchRequest& request) {
    if (request.history.positions.empty() ||
        !detail::same_position(request.history.positions.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    return decide(request.position, request.history.positions);
}

/*
{
  "責務": { "request_cancel": "次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は中断される" }
}
*/
void KirariPolicyEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void KirariPolicyEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool KirariPolicyEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "config": "設定を読み取り専用で返す" },
  "戻り値": { "config": "この Engine の設定" }
}
*/
const KirariPolicyConfig& KirariPolicyEngine::config() const noexcept {
    return config_;
}

/*
{
  "責務": { "decide": "履歴を受けて方策で 1 手を選ぶ探索本体" },
  "処理": [
    "根の終局を Core で確かめ、終局なら指さずに理由を info へ書く",
    "合法手を列挙し、先頭を fallback として確保する。空なら理由を書いて返す",
    "中断旗が立っていれば fallback を返す",
    "方策 logit を計算し、千日手になる手を除いて、選択方式で 1 手を選ぶ（全手が除外なら全手から選ぶ）",
    "直近の遷移（捕獲・成り）と logit 差から直感ラベルを作り、info に書く"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "局面履歴。末尾は position"
  },
  "戻り値": { "result": "best_move は合法手。nodes は評価した合法手の数。depth は 1 手分の方策呼び出し（指したとき 1）" },
  "副作用": { "状態": "なし" },
  "補足": [
    "直感ラベルは flow_changed（直近が捕獲か成り）、sure（logit 差が閾値以上）、unsure の順に決める",
    "score_cp は方策が評価値を持たないため 0 にする。換算は未達（#469）"
  ]
}
*/
SearchResult KirariPolicyEngine::decide(const Position& position, std::span<const Position> history) const {
    SearchResult result;
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        result.info = "kirari_policy stop=terminal";
        return result;
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        result.info = "kirari_policy stop=no_legal_moves";
        return result;
    }
    result.best_move = moves.front();
    if (cancel_requested()) {
        result.info = "kirari_policy stop=cancel";
        return result;
    }

    const std::vector<double> logits = network_.score_moves(position, history, moves);
    // 千日手になる手は除外する。全手が除外される時は仮に全手から選び、info に書く（#469）
    const std::vector<bool> excluded = repetition_excluded_moves(position, history, moves);
    const std::size_t excluded_count = static_cast<std::size_t>(std::count(excluded.begin(), excluded.end(), true));
    const std::vector<std::size_t> all_order = ranked_indices(logits);
    std::vector<std::size_t> order;
    order.reserve(all_order.size());
    for (const std::size_t index : all_order) {
        if (!excluded[index]) {
            order.push_back(index);
        }
    }
    const bool all_excluded = order.empty();
    if (all_excluded) {
        order = all_order;
    }
    std::size_t chosen = order.front();
    if (config_.selection == KirariSelection::SampleTopK) {
        chosen = sample_top_k(order, logits, config_, position.to_sfen());
    }
    result.best_move = moves[chosen];
    result.nodes = moves.size();
    result.depth = 1;

    // 直感ラベル。台詞への対応づけは UI 側の未達項目（#469）
    const double margin = order.size() >= 2U ? logits[order[0]] - logits[order[1]] : 0.0;
    const bool sure = order.size() == 1U || margin >= config_.intuition_margin;
    Transition latest;
    const std::size_t count = history.size();
    if (count >= 2U) {
        latest = derive_transition(history[count - 2U], history[count - 1U], position.side_to_move());
    }
    std::string intuition = "unsure";
    if (is_flow_changed(latest)) {
        intuition = "flow_changed";
    } else if (sure) {
        intuition = "sure";
    }
    const std::size_t available = std::min<std::size_t>(config_.history_length, count >= 1U ? count - 1U : 0U);
    result.info = "kirari_policy stop=scored selection=" +
                  std::string(config_.selection == KirariSelection::Argmax ? "argmax" : "sample_topk") +
                  " history=" + std::to_string(available) + "/" + std::to_string(config_.history_length) +
                  " legal=" + std::to_string(moves.size()) + " margin=" + std::to_string(margin) +
                  " repetition_excluded=" + std::to_string(excluded_count) +
                  std::string(all_excluded ? " repetition=all_excluded" : "") + " intuition=" + intuition;
    return result;
}

/*
{
  "責務": { "nearest_rank_percentile": "測定値の列から最近値法で百分位を返す（推論時間の p50 と p95 の算出に使う）" },
  "処理": [
    "空の列、範囲外の百分位、有限でない測定値を拒否する",
    "測定値を昇順に並べ、順位を ceil(percent / 100 × 件数) を 1 以上件数以下に丸めた値とする"
  ],
  "引数": {
    "samples": "測定値の列",
    "percent": "百分位。0 より大きく 100 以下"
  },
  "戻り値": { "value": "百分位の値" },
  "エラー": { "std::invalid_argument": "測定値が空、percent が範囲外、または有限でない値がある" }
}
*/
double nearest_rank_percentile(std::vector<double> samples, double percent) {
    if (samples.empty()) {
        throw std::invalid_argument("nearest_rank_percentile needs at least one sample");
    }
    if (!(percent > 0.0 && percent <= 100.0)) {
        throw std::invalid_argument("percent must be in (0, 100]");
    }
    for (const double sample : samples) {
        if (!std::isfinite(sample)) {
            throw std::invalid_argument("samples must be finite");
        }
    }
    std::sort(samples.begin(), samples.end());
    // 先に掛けてから割り、浮動小数の丸めで順位が 1 つ増えないようにする
    const double scaled = std::ceil(percent * static_cast<double>(samples.size()) / 100.0);
    const auto rank = static_cast<std::size_t>(std::clamp(scaled, 1.0, static_cast<double>(samples.size())));
    return samples[rank - 1U];
}

} // namespace kadoka::shogi::kirari
