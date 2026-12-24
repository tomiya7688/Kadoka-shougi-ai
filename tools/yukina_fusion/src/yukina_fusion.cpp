#include "kadoka/yukina_fusion/yukina_fusion.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace kadoka::yukina_fusion {

namespace {

/*
{
  "責務": "値が有限（NaNと無限大でない）かを判定する",
  "処理": ["std::isfiniteで判定する"],
  "引数": { "value": "判定する値" },
  "戻り値": { "finite": "有限ならtrue" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool is_finite(const double value) {
    return std::isfinite(value);
}

/*
{
  "責務": "範囲内の全要素が有限かを判定する",
  "処理": ["各要素をis_finiteで判定する"],
  "引数": { "values": "判定する値の並び" },
  "戻り値": { "all_finite": "全要素が有限ならtrue" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool all_finite(std::span<const double> values) {
    return std::all_of(values.begin(), values.end(), [](const double v) { return is_finite(v); });
}

/*
{
  "責務": "シグモイド関数で0から1の値を返す",
  "処理": ["1 / (1 + exp(-x)) を計算する"],
  "引数": { "x": "入力値" },
  "戻り値": { "value": "0より大きく1より小さい値" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
double sigmoid(const double x) {
    return 1.0 / (1.0 + std::exp(-x));
}

} // namespace

/*
{
  "責務": "SquareGatedFusionを、射影後の次元とゲートの重み・バイアスで構成する",
  "処理": ["次元が1以上か確かめる", "重みの大きさ（dim x 2dim）とバイアスの大きさ（dim）を確かめる", "全ての値が有限か確かめる", "重みとバイアスを複製して保持する"],
  "引数": {
    "dim": "射影後の特徴次元（1以上）",
    "gate_weight": "ゲートの重み（dim x 2dim を行優先で並べたもの）",
    "gate_bias": "ゲートのバイアス（長さdim）"
  },
  "副作用": { "内部状態": "重みとバイアスを複製して保持する" },
  "エラー": { "std::invalid_argument": "次元0、大きさの不一致、非有限値のいずれか" }
}
*/
SquareGatedFusion::SquareGatedFusion(const std::size_t dim, const std::span<const double> gate_weight,
                                     const std::span<const double> gate_bias)
    : dim_(dim) {
    if (dim == 0)
        throw std::invalid_argument("SquareGatedFusion: dim must be positive");
    // 重みは dim 行 x 2dim 列（CNN特徴の列の後にGNN特徴の列）
    if (gate_weight.size() != dim * 2 * dim)
        throw std::invalid_argument("SquareGatedFusion: gate_weight size must be dim * 2 * dim");
    if (gate_bias.size() != dim)
        throw std::invalid_argument("SquareGatedFusion: gate_bias size must be dim");
    if (!all_finite(gate_weight) || !all_finite(gate_bias))
        throw std::invalid_argument("SquareGatedFusion: gate parameters must be finite");
    gate_weight_.assign(gate_weight.begin(), gate_weight.end());
    gate_bias_.assign(gate_bias.begin(), gate_bias.end());
}

/*
{
  "責務": "射影済みのCNN特徴とGNN特徴を升ごとにゲート融合する",
  "処理": [
    "両入力の大きさ（81*dim）と有限性を確かめる",
    "升ごとに次元ごとのゲートz_sを求める",
    "z_s * c_s + (1 - z_s) * g_s で融合し、ゲートの升平均を求める"
  ],
  "引数": {
    "cnn": "CNN枝の升特徴（升ID順、升あたりdim個、長さ81*dim）",
    "graph": "GNN枝のSquareNode特徴（同じ配置と長さ）"
  },
  "戻り値": { "output": "融合後の特徴、ゲート値、升ごとのゲート平均" },
  "エラー": { "std::invalid_argument": "入力の大きさが81*dimと違う、または非有限値を含む" }
}
*/
SquareGatedFusionOutput SquareGatedFusion::fuse(const std::span<const double> cnn,
                                                const std::span<const double> graph) const {
    const std::size_t expected = kSquareCount * dim_;
    if (cnn.size() != expected || graph.size() != expected)
        throw std::invalid_argument("SquareGatedFusion::fuse: input size must be 81 * dim");
    if (!all_finite(cnn) || !all_finite(graph))
        throw std::invalid_argument("SquareGatedFusion::fuse: input must be finite");

    SquareGatedFusionOutput output;
    output.fused.assign(expected, 0.0);
    output.gate.assign(expected, 0.0);
    output.square_gate_mean.assign(kSquareCount, 0.0);

    for (std::size_t square = 0; square < kSquareCount; ++square) {
        const std::size_t base = square * dim_;
        // 升sの CNN 特徴 c_s と GNN 特徴 g_s
        const auto c = cnn.subspan(base, dim_);
        const auto g = graph.subspan(base, dim_);
        double gate_sum = 0.0;
        for (std::size_t d = 0; d < dim_; ++d) {
            // W の d 行目と b[d] で、ゲートの前活性 W[c;g] + b を計算する
            const std::size_t row = d * 2 * dim_;
            double pre = gate_bias_[d];
            for (std::size_t k = 0; k < dim_; ++k) {
                pre += gate_weight_[row + k] * c[k];
                pre += gate_weight_[row + dim_ + k] * g[k];
            }
            const double z = sigmoid(pre);
            output.gate[base + d] = z;
            // f_s = z_s * c_s + (1 - z_s) * g_s
            output.fused[base + d] = z * c[d] + (1.0 - z) * g[d];
            gate_sum += z;
        }
        output.square_gate_mean[square] = gate_sum / static_cast<double>(dim_);
    }
    return output;
}

/*
{
  "責務": "融合後の特徴の次元を返す",
  "戻り値": { "dim": "射影後の特徴次元" }
}
*/
std::size_t SquareGatedFusion::dim() const noexcept {
    return dim_;
}

/*
{
  "責務": "FusionGainを計算する。融合がCNN単独とGNN単独の良い方をどれだけ上回るかを返す",
  "処理": ["3つの値が有限か確かめる", "CNN単独とGNN単独の大きい方を求める", "融合の値からその大きい方を引く"],
  "引数": { "ratings": "3つの枠のレーティング" },
  "戻り値": { "gain": "FusionGain（正なら融合が単独枝の最良を上回る）" },
  "エラー": { "std::invalid_argument": "いずれかのレーティングが有限でない" },
  "補足": ["同予算での比較が前提。固定時間での比較は呼び出し側で同条件にする"]
}
*/
double fusion_gain(const RatingSet& ratings) {
    if (!is_finite(ratings.yukina) || !is_finite(ratings.cnn_only) || !is_finite(ratings.gnn_only))
        throw std::invalid_argument("fusion_gain: ratings must be finite");
    const double best_single = std::max(ratings.cnn_only, ratings.gnn_only);
    return ratings.yukina - best_single;
}

/*
{
  "責務": "CNN枝とGNN枝の最善手を比べ、不一致なら不一致データの1件を作る",
  "処理": [
    "局面キーが空でないか確かめる",
    "どちらかの枝が候補を持たない（空の手）なら判定しない",
    "両方の手が同じならnulloptを返す",
    "異なる場合は局面と両手を記録する"
  ],
  "引数": {
    "position_key": "局面を識別する文字列",
    "cnn_move": "CNN枝の最善手（空なら候補なし）",
    "gnn_move": "GNN枝の最善手（空なら候補なし）"
  },
  "戻り値": { "record": "不一致なら1件の記録。一致または判定不能ならnullopt" },
  "エラー": { "std::invalid_argument": "局面キーが空" },
  "補足": ["不一致の局面は追加学習・再解析・不確実性の候補に使う（保存先は本関数の対象外）"]
}
*/
std::optional<DisagreementRecord> make_disagreement_record(const std::string& position_key, const std::string& cnn_move,
                                                           const std::string& gnn_move) {
    if (position_key.empty())
        throw std::invalid_argument("make_disagreement_record: position_key must not be empty");
    // どちらかの枝が候補を持たない場合は、不一致とも一致とも判定しない
    if (cnn_move.empty() || gnn_move.empty())
        return std::nullopt;
    if (cnn_move == gnn_move)
        return std::nullopt;
    return DisagreementRecord{position_key, cnn_move, gnn_move};
}

/*
{
  "責務": "不一致データを1件追加する（同じ局面キーは重複として無視する）",
  "処理": ["局面キーが空でないか確かめる", "両手が空でなく、かつ異なるか確かめる", "局面キーが未登録なら登録して追加する"],
  "引数": { "record": "追加する不一致データ" },
  "戻り値": { "added": "新たに追加したらtrue。同じ局面キーが登録済みならfalse" },
  "副作用": { "内部状態": "登録済みの記録と局面キーの集合を更新する" },
  "エラー": { "std::invalid_argument": "局面キーが空、いずれかの手が空、または両手が同じ" }
}
*/
bool DisagreementDataset::add(DisagreementRecord record) {
    if (record.position_key.empty())
        throw std::invalid_argument("DisagreementDataset: position_key must not be empty");
    if (record.cnn_move.empty() || record.gnn_move.empty() || record.cnn_move == record.gnn_move)
        throw std::invalid_argument("DisagreementDataset: both moves must be non-empty and different");
    if (keys_.contains(record.position_key))
        return false;
    keys_.insert(record.position_key);
    records_.push_back(std::move(record));
    return true;
}

/*
{
  "責務": "局面キーが登録済みかを返す",
  "引数": { "position_key": "判定する局面キー" },
  "戻り値": { "contained": "登録済みならtrue" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool DisagreementDataset::contains(const std::string& position_key) const {
    return keys_.contains(position_key);
}

/*
{
  "責務": "登録済みの不一致データの件数を返す",
  "引数": "なし",
  "戻り値": { "count": "登録件数" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::size_t DisagreementDataset::size() const noexcept {
    return records_.size();
}

/*
{
  "責務": "登録済みの不一致データを登録順に読み取り専用で返す",
  "引数": "なし",
  "戻り値": { "records": "登録順の不一致データ（参照は次の変更まで有効）" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::span<const DisagreementRecord> DisagreementDataset::records() const noexcept {
    return records_;
}

/*
{
  "責務": "参加者識別子が#317で定義された案山子のユキナの比較参加者のいずれかかを判定する",
  "処理": ["定義済み7件の識別子と完全一致するかを順に調べる"],
  "引数": { "participant_id": "判定する参加者識別子" },
  "戻り値": { "known": "定義済みならtrue" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool is_known_yukina_participant(const std::string_view participant_id) noexcept {
    constexpr std::string_view kKnownIds[] = {
        kPureCnnGnnFusionV1,       kPureSquareGatedFusionV1, kPureDualBranchPolicyValueV1,
        kPureCnnGnnGuidedSearchV1, kYukinaCnnOnlyV1,         kYukinaGnnOnlyV1,
        kYukinaFusionV1,
    };
    return std::find(std::begin(kKnownIds), std::end(kKnownIds), participant_id) != std::end(kKnownIds);
}

} // namespace kadoka::yukina_fusion
