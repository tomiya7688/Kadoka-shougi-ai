#include "kadoka/linear_eval/features.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <stdexcept>

namespace kadoka::linear_eval {
namespace {

using shogi::Color;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

/* {
  "責務": ["Group: キーの上位に置く特徴群の番号"]
} */
enum class Group : std::uint64_t { material = 1, kp = 2, kpp = 3, kkp = 4 };

/* {
  "責務": ["make_key: 群・玉位置・駒番号からキーを作る"],
  "引数": ["group: 群", "king: 自玉", "other_king: 敵玉", "p1: 駒番号", "p2: 第2駒番号"],
  "戻り値": ["特徴キー"]
} */
constexpr std::uint64_t make_key(const Group group, const std::uint64_t king, const std::uint64_t other_king,
                                 const std::uint64_t p1, const std::uint64_t p2) noexcept {
    return (static_cast<std::uint64_t>(group) << 56) | (king << 40) | (other_king << 32) | (p1 << 16) | p2;
}

/* {
  "責務": ["kHandTypes: 持ち駒の駒種"]
} */
constexpr std::array<PieceType, 7> kHandTypes{PieceType::Pawn, PieceType::Lance,  PieceType::Knight, PieceType::Silver,
                                              PieceType::Gold, PieceType::Bishop, PieceType::Rook};

/* {
  "責務": ["kHandMax: 持ち駒の駒種ごとの最大枚数"]
} */
constexpr std::array<std::uint64_t, 7> kHandMax{18, 4, 4, 4, 4, 2, 2};

/* {
  "責務": ["kBoardPieceCount: 盤上の駒番号の個数（所属2 × 駒種14 × 81マス）。持ち駒番号はその後ろに置く"]
} */
constexpr std::uint64_t kBoardPieceCount = 2 * 14 * 81;
/* {
  "責務": ["kHandSlotCount: 片方の持ち駒番号の個数（各駒種の最大枚数の和）"]
} */
constexpr std::uint64_t kHandSlotCount = 38;

/* {
  "責務": ["View: 片方の対局者から見た局面（後手は盤を180度回す）"],
  "フィールド": ["king: 自玉のマス番号（無ければ -1）", "enemy_king: 敵玉のマス番号", "pieces: 玉以外の駒番号（昇順）"]
} */
struct View {
    int king = -1;
    int enemy_king = -1;
    std::vector<std::uint64_t> pieces;
};

/* {
  "責務": ["build_view: 視点の駒番号一覧を作り、駒価値特徴を通知する"],
  "処理": ["1: 盤上の駒を視点の座標へ直す 2: 持ち駒を枚数ごとの番号にする 3: 番号を整列する"],
  "引数": ["position: 局面", "color: 視点", "material: 駒価値を通知するか", "sign: 通知する符号", "emit: 通知先"],
  "戻り値": ["視点"]
} */
View build_view(const Position& position, const Color color, const bool material, const double sign,
                const std::function<void(std::uint64_t, double)>& emit) {
    View view;
    view.pieces.reserve(64);
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const auto& piece = position.at(Square{file, rank});
            if (piece.empty())
                continue;
            const int raw = (file - 1) * 9 + (rank - 1);
            const int square = color == Color::Black ? raw : 80 - raw;
            const bool own = piece.color == color;
            if (piece.type == PieceType::King) {
                (own ? view.king : view.enemy_king) = square;
                continue;
            }
            if (own && material)
                emit(material_key(piece.type), sign);
            view.pieces.push_back((own ? 0U : 14U * 81U) + static_cast<std::uint64_t>(piece.type) * 81U +
                                  static_cast<std::uint64_t>(square));
        }
    }
    for (const bool own : {true, false}) {
        const Color owner = own ? color : shogi::opposite(color);
        std::uint64_t offset = kBoardPieceCount + (own ? 0U : kHandSlotCount);
        for (std::size_t i = 0; i < kHandTypes.size(); ++i) {
            const std::uint64_t count = position.hand_count(owner, kHandTypes[i]);
            for (std::uint64_t k = 0; k < count; ++k) {
                view.pieces.push_back(offset + k);
                if (own && material)
                    emit(material_key(kHandTypes[i]), sign);
            }
            offset += kHandMax[i];
        }
    }
    std::sort(view.pieces.begin(), view.pieces.end());
    return view;
}

/* {
  "責務": ["append_u64: 8バイトをリトルエンディアンで追加する"],
  "引数": ["bytes: 出力", "value: 値"],
  "戻り値": ["なし"]
} */
void append_u64(std::vector<std::uint8_t>& bytes, const std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8)
        bytes.push_back(static_cast<std::uint8_t>(value >> shift));
}

/* {
  "責務": ["read_u64: 8バイトを読む"],
  "引数": ["bytes: 入力（範囲は呼び出し側が検査する）", "offset: 読み位置（進める）"],
  "戻り値": ["値"]
} */
std::uint64_t read_u64(const std::vector<std::uint8_t>& bytes, std::size_t& offset) {
    std::uint64_t value = 0;
    for (int shift = 0; shift < 64; shift += 8)
        value |= static_cast<std::uint64_t>(bytes[offset++]) << shift;
    return value;
}

/* {
  "責務": ["version_hash: 特徴版の文字列を FNV-1a で数値にする"],
  "引数": ["なし"],
  "戻り値": ["ハッシュ"]
} */
std::uint64_t version_hash() noexcept {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const char c : kFeatureVersion)
        hash = (hash ^ static_cast<std::uint8_t>(c)) * 1099511628211ULL;
    return hash;
}

} /* namespace */

std::uint64_t material_key(const PieceType type) noexcept {
    return make_key(Group::material, 0, 0, static_cast<std::uint64_t>(type), 0);
}

void for_each_feature(const Position& position, const FeatureGroups& groups,
                      const std::function<void(std::uint64_t, double)>& emit) {
    for (const Color color : {Color::Black, Color::White}) {
        const double sign = color == Color::Black ? 1.0 : -1.0;
        const View view = build_view(position, color, groups.material, sign, emit);
        if (view.king < 0)
            continue;
        const auto king = static_cast<std::uint64_t>(view.king);
        const bool kkp = groups.kkp && view.enemy_king >= 0;
        for (std::size_t i = 0; i < view.pieces.size(); ++i) {
            const std::uint64_t p = view.pieces[i];
            if (groups.kp)
                emit(make_key(Group::kp, king, 0, p, 0), sign);
            if (kkp)
                emit(make_key(Group::kkp, king, static_cast<std::uint64_t>(view.enemy_king), p, 0), sign);
            if (groups.kpp) {
                for (std::size_t j = i + 1; j < view.pieces.size(); ++j)
                    emit(make_key(Group::kpp, king, 0, p, view.pieces[j]), sign);
            }
        }
    }
}

KeyedFeatures extract_features(const Position& position, const FeatureGroups& groups) {
    KeyedFeatures raw;
    for_each_feature(position, groups,
                     [&raw](const std::uint64_t key, const double sign) { raw.emplace_back(key, sign); });
    std::sort(raw.begin(), raw.end());
    KeyedFeatures result;
    for (std::size_t i = 0; i < raw.size();) {
        double sum = 0.0;
        std::size_t j = i;
        for (; j < raw.size() && raw[j].first == raw[i].first; ++j)
            sum += raw[j].second;
        if (sum != 0.0)
            result.emplace_back(raw[i].first, sum);
        i = j;
    }
    return result;
}

KeyedFeatures diff_features(const KeyedFeatures& before, const KeyedFeatures& after) {
    KeyedFeatures result;
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < before.size() || j < after.size()) {
        if (j == after.size() || (i < before.size() && before[i].first < after[j].first)) {
            result.emplace_back(before[i].first, -before[i].second);
            ++i;
        } else if (i == before.size() || after[j].first < before[i].first) {
            result.push_back(after[j++]);
        } else {
            if (after[j].second != before[i].second)
                result.emplace_back(after[j].first, after[j].second - before[i].second);
            ++i;
            ++j;
        }
    }
    return result;
}

LinearModel::LinearModel(const FeatureGroups groups) : groups_(groups) {}

LinearModel LinearModel::material_baseline(FeatureGroups groups) {
    groups.material = true;
    LinearModel model(groups);
    // 値は alpha_beta の MaterialEvaluator と同じ手作り評価。
    constexpr std::array<std::pair<PieceType, double>, 13> values{{{PieceType::Pawn, 100},
                                                                   {PieceType::Lance, 300},
                                                                   {PieceType::Knight, 400},
                                                                   {PieceType::Silver, 500},
                                                                   {PieceType::Gold, 600},
                                                                   {PieceType::Bishop, 800},
                                                                   {PieceType::Rook, 1000},
                                                                   {PieceType::ProPawn, 600},
                                                                   {PieceType::ProLance, 600},
                                                                   {PieceType::ProKnight, 600},
                                                                   {PieceType::ProSilver, 600},
                                                                   {PieceType::Horse, 1000},
                                                                   {PieceType::Dragon, 1200}}};
    for (const auto& [type, value] : values)
        model.set_weight(material_key(type), value);
    return model;
}

std::uint32_t LinearModel::index_of(const std::uint64_t key) {
    const auto [it, inserted] = index_.emplace(key, static_cast<std::uint32_t>(keys_.size()));
    if (inserted) {
        keys_.push_back(key);
        weights_.push_back(0.0);
    }
    return it->second;
}

double LinearModel::weight(const std::uint64_t key) const noexcept {
    const auto it = index_.find(key);
    return it == index_.end() ? 0.0 : weights_[it->second];
}

void LinearModel::set_weight(const std::uint64_t key, const double value) {
    if (!std::isfinite(value))
        throw std::invalid_argument("重みは有限値である必要があります");
    const std::uint32_t index = index_of(key);
    weights_[index] = value;
}

double LinearModel::value_of(const KeyedFeatures& features) const noexcept {
    double total = 0.0;
    for (const auto& [key, value] : features)
        total += weight(key) * value;
    return total;
}

double LinearModel::evaluate(const Position& position) const {
    double total = 0.0;
    for_each_feature(position, groups_,
                     [&](const std::uint64_t key, const double sign) { total += weight(key) * sign; });
    return position.side_to_move() == Color::Black ? total : -total;
}

void LinearModel::assign_weights(const std::vector<double>& weights) {
    if (weights.size() != keys_.size())
        throw std::invalid_argument("重みの個数が特徴キー数と一致しません");
    for (const double value : weights) {
        if (!std::isfinite(value))
            throw std::invalid_argument("重みは有限値である必要があります");
    }
    weights_ = weights;
}

LinearModel LinearModel::quantize(const double step) const {
    if (!std::isfinite(step) || step <= 0.0)
        throw std::invalid_argument("step は正の有限値である必要があります");
    LinearModel result = *this;
    for (double& value : result.weights_)
        value = std::round(value / step) * step;
    return result;
}

std::vector<std::uint8_t> LinearModel::serialize() const {
    std::vector<std::uint8_t> bytes;
    bytes.reserve(24 + keys_.size() * 16);
    append_u64(bytes, version_hash());
    append_u64(bytes, (groups_.material ? 1U : 0U) | (groups_.kp ? 2U : 0U) | (groups_.kpp ? 4U : 0U) |
                          (groups_.kkp ? 8U : 0U));
    append_u64(bytes, keys_.size());
    for (std::size_t i = 0; i < keys_.size(); ++i) {
        append_u64(bytes, keys_[i]);
        append_u64(bytes, std::bit_cast<std::uint64_t>(weights_[i]));
    }
    return bytes;
}

LinearModel LinearModel::deserialize(const std::vector<std::uint8_t>& bytes) {
    std::size_t offset = 0;
    if (bytes.size() < 24 || read_u64(bytes, offset) != version_hash())
        throw std::runtime_error("モデルの特徴版が一致しないか破損しています");
    const std::uint64_t flags = read_u64(bytes, offset);
    const std::uint64_t count = read_u64(bytes, offset);
    if (flags > 15 || (bytes.size() - 24) % 16 != 0 || count != (bytes.size() - 24) / 16)
        throw std::runtime_error("モデルの長さが不正です");
    LinearModel model(FeatureGroups{(flags & 1U) != 0, (flags & 2U) != 0, (flags & 4U) != 0, (flags & 8U) != 0});
    for (std::uint64_t i = 0; i < count; ++i) {
        const std::uint64_t key = read_u64(bytes, offset);
        model.set_weight(key, std::bit_cast<double>(read_u64(bytes, offset)));
    }
    if (model.keys_.size() != count)
        throw std::runtime_error("モデルの特徴キーが重複しています");
    return model;
}

int ModelEvaluator::evaluate(const Position& position) const {
    constexpr double kLimit = alpha_beta::kMateScore / 2.0;
    return static_cast<int>(std::lround(std::clamp(model_.evaluate(position), -kLimit, kLimit)));
}

KirikawaEngine::KirikawaEngine(LinearModel model, const int max_depth, const std::int64_t node_limit)
    : model_(std::move(model)), max_depth_(max_depth), node_limit_(node_limit) {}

std::string KirikawaEngine::name() const {
    return "kirikawa-minami";
}

shogi::SearchResult KirikawaEngine::search(const Position& position, const shogi::SearchLimits& limits) {
    shogi::SearchResult result;
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        result.action = shogi::EngineAction::Resign;
        result.info = "stop=terminal";
        return result;
    }
    alpha_beta::SearchOptions options;
    options.max_depth = limits.depth_limit ? static_cast<int>(std::max(1U, *limits.depth_limit)) : max_depth_;
    options.node_limit =
        limits.node_limit ? static_cast<std::int64_t>(std::max<std::uint64_t>(1, *limits.node_limit)) : node_limit_;
    if (limits.time_limit)
        options.time_limit_ms = std::max<std::int64_t>(1, limits.time_limit->count());
    const ModelEvaluator evaluator(model_);
    const auto found = alpha_beta::AlphaBetaSearch(evaluator).search(position, options);
    result.best_move = found.best_move.value_or(moves.front());
    result.score_cp = found.score;
    result.nodes = found.nodes;
    result.depth = static_cast<unsigned>(found.depth_reached);
    result.info = found.depth_reached >= options.max_depth ? "stop=depth" : "stop=budget";
    return result;
}

} /* namespace kadoka::linear_eval */
