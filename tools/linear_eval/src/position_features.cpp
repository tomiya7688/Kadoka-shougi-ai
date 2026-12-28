#include "kadoka/linear_eval/position_features.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace kadoka::linear_eval {
namespace {

using shogi::Color;
using shogi::PieceType;

/* {
  "責務": ["kBoardCodes: 視点内の盤上の駒の符号の数（自他2×駒種14×81マス）"]
} */
constexpr std::uint32_t kBoardCodes = 2 * 14 * 81;

/* {
  "責務": ["View: ある色から見た駒の配置を保持する"],
  "フィールド": ["own_king: 自玉のマス（無ければ81）", "opp_king: 相手玉のマス（無ければ81）",
                 "pieces: 玉以外の駒の符号（昇順、持ち駒は枚数ごとに別の符号）"]
} */
struct View {
    std::uint32_t own_king = 81;
    std::uint32_t opp_king = 81;
    std::vector<std::uint32_t> pieces;
};

/* {
  "責務": ["make_view: 局面を指定した色の視点へ変換する"],
  "処理": ["1: 後手視点はマスを180度回転する 2: 盤上の駒と持ち駒を符号にする 3: 符号を並べる"],
  "引数": ["position: 局面", "color: 視点の色"],
  "戻り値": ["視点の配置"]
} */
View make_view(const shogi::Position& position, const Color color) {
    View view;
    const shogi::Board& board = position.board();
    for (std::uint32_t i = 0; i < board.size(); ++i) {
        const shogi::Piece& piece = board[i];
        if (piece.empty()) {
            continue;
        }
        const std::uint32_t square = color == Color::Black ? i : 80 - i;
        const bool own = piece.color == color;
        if (piece.type == PieceType::King) {
            (own ? view.own_king : view.opp_king) = square;
            continue;
        }
        const std::uint32_t type = static_cast<std::uint32_t>(piece.type) - 1;
        view.pieces.push_back(((own ? 0U : 1U) * 14U + type) * 81U + square);
    }
    for (const Color owner : {Color::Black, Color::White}) {
        const std::uint32_t side = owner == color ? 0U : 1U;
        for (std::uint32_t type = 1; type <= 7; ++type) {
            const std::uint32_t count = position.hand_count(owner, static_cast<PieceType>(type));
            for (std::uint32_t n = 0; n < count; ++n) {
                view.pieces.push_back(kBoardCodes + ((side * 7U + type - 1U) * 32U) + n);
            }
        }
    }
    std::sort(view.pieces.begin(), view.pieces.end());
    return view;
}

/* {
  "責務": ["material_index: 視点内の駒の符号から駒価値の添字と自他の符号を返す"],
  "引数": ["code: 駒の符号"],
  "戻り値": ["添字と、自分の駒なら+1・相手の駒なら-1"]
} */
std::pair<std::uint32_t, double> material_index(const std::uint32_t code) {
    if (code < kBoardCodes) {
        const std::uint32_t kind = code / 81U;
        return {kind % 14U, kind < 14U ? 1.0 : -1.0};
    }
    const std::uint32_t kind = (code - kBoardCodes) / 32U;
    return {14U + kind % 7U, kind < 7U ? 1.0 : -1.0};
}

/* {
  "責務": ["hashed_index: KKP・KPP の組を hash 表の添字へ畳む（splitmix64）"],
  "引数": ["key: 組を一意に詰めた整数", "buckets: 表の大きさ"],
  "戻り値": ["駒価値の後ろに置いた添字"]
} */
std::uint32_t hashed_index(std::uint64_t key, const std::size_t buckets) {
    key += 0x9e3779b97f4a7c15ULL;
    key = (key ^ (key >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    key = (key ^ (key >> 27U)) * 0x94d049bb133111ebULL;
    key ^= key >> 31U;
    return static_cast<std::uint32_t>(kMaterialFeatureCount + key % buckets);
}

/* {
  "責務": ["emit_piece: 駒1個の寄与（駒価値と KKP）を出力する"],
  "引数": ["view: 視点の玉位置", "code: 駒の符号", "sign: 視点の符号", "spec: 特徴の指定", "emit: 添字と値の受け口"]
} */
template <typename Emit>
void emit_piece(const View& view, const std::uint32_t code, const double sign, const FeatureSpec& spec, Emit&& emit) {
    const auto [material, owner] = material_index(code);
    /* 駒価値は両視点で同じ値が出るため、半分ずつにして1駒あたり1にする。 */
    emit(material, 0.5 * sign * owner);
    if (spec.set != FeatureSet::material) {
        const std::uint64_t key = ((static_cast<std::uint64_t>(view.own_king) * 82U + view.opp_king) << 20U) | code;
        emit(hashed_index(key, spec.hash_buckets), sign);
    }
}

/* {
  "責務": ["emit_pair: 玉と二駒（KPP）の寄与を出力する"],
  "引数": ["view: 視点の玉位置", "a: 駒の符号", "b: 駒の符号", "sign: 視点の符号", "spec: 特徴の指定",
           "emit: 添字と値の受け口"]
} */
template <typename Emit>
void emit_pair(const View& view, const std::uint32_t a, const std::uint32_t b, const double sign,
               const FeatureSpec& spec, Emit&& emit) {
    const std::uint64_t key = (1ULL << 63U) | (static_cast<std::uint64_t>(view.own_king) << 40U) |
                              (static_cast<std::uint64_t>(std::min(a, b)) << 20U) | std::max(a, b);
    emit(hashed_index(key, spec.hash_buckets), sign);
}

/* {
  "責務": ["emit_view: 1つの視点の全寄与を出力する"],
  "引数": ["view: 視点の配置", "sign: 先手視点は+1、後手視点は-1", "spec: 特徴の指定", "emit: 添字と値の受け口"]
} */
template <typename Emit> void emit_view(const View& view, const double sign, const FeatureSpec& spec, Emit&& emit) {
    for (std::size_t i = 0; i < view.pieces.size(); ++i) {
        emit_piece(view, view.pieces[i], sign, spec, emit);
        if (spec.set != FeatureSet::material_kkp_kpp) {
            continue;
        }
        for (std::size_t j = i + 1; j < view.pieces.size(); ++j) {
            emit_pair(view, view.pieces[i], view.pieces[j], sign, spec, emit);
        }
    }
}

/* {
  "責務": ["emit_changed: 変化した駒が関わる寄与（単独、変化駒と不変駒の組、変化駒同士の組）を出力する"],
  "引数": ["view: 玉位置", "changed: 消えた駒または増えた駒", "kept: 変化していない駒", "sign: 足すか引くかを含む符号",
           "spec: 特徴の指定", "emit: 添字と値の受け口"]
} */
template <typename Emit>
void emit_changed(const View& view, const std::vector<std::uint32_t>& changed, const std::vector<std::uint32_t>& kept,
                  const double sign, const FeatureSpec& spec, Emit&& emit) {
    for (std::size_t i = 0; i < changed.size(); ++i) {
        emit_piece(view, changed[i], sign, spec, emit);
        if (spec.set != FeatureSet::material_kkp_kpp) {
            continue;
        }
        for (const std::uint32_t other : kept) {
            emit_pair(view, changed[i], other, sign, spec, emit);
        }
        for (std::size_t j = i + 1; j < changed.size(); ++j) {
            emit_pair(view, changed[i], changed[j], sign, spec, emit);
        }
    }
}

} /* namespace */

std::size_t feature_count(const FeatureSpec& spec) {
    if (spec.hash_buckets == 0) {
        throw std::invalid_argument("hash_buckets は1以上である必要があります");
    }
    return spec.set == FeatureSet::material ? kMaterialFeatureCount : kMaterialFeatureCount + spec.hash_buckets;
}

std::string feature_version(const FeatureSpec& spec) {
    const std::array<const char*, 3> names{"material", "kkp", "kpp"};
    std::string version = std::string("linear.v1.") + names.at(static_cast<std::size_t>(spec.set));
    if (spec.set != FeatureSet::material) {
        version += ".h" + std::to_string(spec.hash_buckets);
    }
    return version;
}

SparseFeatures extract_features(const shogi::Position& position, const FeatureSpec& spec) {
    static_cast<void>(feature_count(spec));
    SparseFeatures raw;
    const auto emit = [&raw](const std::uint32_t index, const double value) { raw.push_back({index, value}); };
    emit_view(make_view(position, Color::Black), 1.0, spec, emit);
    emit_view(make_view(position, Color::White), -1.0, spec, emit);
    std::sort(raw.begin(), raw.end(),
              [](const SparseFeatureEntry& a, const SparseFeatureEntry& b) { return a.index < b.index; });
    SparseFeatures merged;
    for (std::size_t i = 0; i < raw.size();) {
        SparseFeatureEntry sum{raw[i].index, 0.0};
        for (; i < raw.size() && raw[i].index == sum.index; ++i) {
            sum.value += raw[i].value;
        }
        if (sum.value != 0.0) {
            merged.push_back(sum);
        }
    }
    return merged;
}

IncrementalPositionScore::IncrementalPositionScore(const LinearEvaluator& evaluator, const FeatureSpec& spec,
                                                   const shogi::Position& position)
    : evaluator_(&evaluator), spec_(spec), position_(position) {
    if (evaluator.feature_count() != feature_count(spec)) {
        throw std::invalid_argument("重みの個数が特徴数と一致しません");
    }
    score_ = evaluator.evaluate(extract_features(position, spec));
}

void IncrementalPositionScore::update(const shogi::Position& next) {
    const std::vector<double>& weights = evaluator_->weights();
    const auto emit = [this, &weights](const std::uint32_t index, const double value) {
        score_ += weights[index] * value;
    };
    for (const Color color : {Color::Black, Color::White}) {
        const double sign = color == Color::Black ? 1.0 : -1.0;
        const View before = make_view(position_, color);
        const View after = make_view(next, color);
        if (before.own_king != after.own_king || before.opp_king != after.opp_king) {
            emit_view(before, -sign, spec_, emit);
            emit_view(after, sign, spec_, emit);
            continue;
        }
        std::vector<std::uint32_t> removed;
        std::vector<std::uint32_t> added;
        std::vector<std::uint32_t> kept;
        std::set_difference(before.pieces.begin(), before.pieces.end(), after.pieces.begin(), after.pieces.end(),
                            std::back_inserter(removed));
        std::set_difference(after.pieces.begin(), after.pieces.end(), before.pieces.begin(), before.pieces.end(),
                            std::back_inserter(added));
        std::set_intersection(before.pieces.begin(), before.pieces.end(), after.pieces.begin(), after.pieces.end(),
                              std::back_inserter(kept));
        emit_changed(before, removed, kept, -sign, spec_, emit);
        emit_changed(after, added, kept, sign, spec_, emit);
    }
    position_ = next;
}

} /* namespace kadoka::linear_eval */
