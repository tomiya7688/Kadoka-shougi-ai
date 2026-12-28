#include "kadoka/yukina_fusion/yukina_fusion.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::yukina_fusion::DisagreementRecord;
using kadoka::yukina_fusion::kSquareCount;
using kadoka::yukina_fusion::RatingSet;
using kadoka::yukina_fusion::SquareGatedFusion;

/*
{
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": ["条件が偽なら例外を送出する"],
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待条件が偽のとき" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": "near: 2つの浮動小数が許容誤差内で等しいかを判定する",
  "処理": ["差の絶対値を許容誤差と比べる"],
  "引数": { "lhs": "比較値", "rhs": "比較値" },
  "戻り値": { "same": "許容誤差内ならtrue" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-9;
}

/*
{
  "責務": "throws_invalid: 関数が std::invalid_argument を送出するかを確かめる",
  "処理": ["関数を実行し、invalid_argumentなら true を返す"],
  "引数": { "fn": "実行する関数" },
  "戻り値": { "thrown": "invalid_argument が送出されたらtrue" },
  "副作用": "なし",
  "エラー": "invalid_argument以外の例外は再送出する"
}
*/
template <typename Fn> bool throws_invalid(Fn fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": "test_gate_selects_cnn_when_bias_is_large: ゲートが1に近いとき融合結果がCNN枝に一致することを確かめる",
  "処理": ["重み0・バイアス大でゲートを飽和させる", "融合結果がCNN特徴と一致するか確かめる"],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
}
*/
void test_gate_selects_cnn_when_bias_is_large() {
    const std::size_t dim = 2;
    const std::vector<double> weight(dim * 2 * dim, 0.0);
    const std::vector<double> bias(dim, 60.0);
    const SquareGatedFusion fusion(dim, weight, bias);
    std::vector<double> cnn(kSquareCount * dim);
    std::vector<double> graph(kSquareCount * dim);
    for (std::size_t i = 0; i < cnn.size(); ++i) {
        cnn[i] = static_cast<double>(i) * 0.1;
        graph[i] = -7.0;
    }
    const auto out = fusion.fuse(cnn, graph);
    for (std::size_t i = 0; i < cnn.size(); ++i)
        require(near(out.fused[i], cnn[i]), "large positive bias must select CNN branch");
    require(near(out.square_gate_mean[0], 1.0), "gate mean must be 1 when saturated");
}

/*
{
  "責務": "test_gate_selects_gnn_when_bias_is_negative: ゲートが0に近いとき融合結果がGNN枝に一致することを確かめる",
  "処理": ["重み0・バイアス負でゲートを飽和させる", "融合結果がGNN特徴と一致するか確かめる"],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
}
*/
void test_gate_selects_gnn_when_bias_is_negative() {
    const std::size_t dim = 3;
    const std::vector<double> weight(dim * 2 * dim, 0.0);
    const std::vector<double> bias(dim, -60.0);
    const SquareGatedFusion fusion(dim, weight, bias);
    std::vector<double> cnn(kSquareCount * dim, 5.0);
    std::vector<double> graph(kSquareCount * dim, 2.0);
    const auto out = fusion.fuse(cnn, graph);
    for (const double value : out.fused)
        require(near(value, 2.0), "negative bias must select GNN branch");
    require(near(out.square_gate_mean[80], 0.0), "gate mean must be 0 when closed");
}

/*
{
  "責務": "test_zero_gate_is_even_average: ゲートが0.5のとき両枝の平均になることと、升ごとの平均が一致することを確かめる",
  "処理": ["重みとバイアスを0にする", "融合結果が両枝の平均と一致するか確かめる", "升ごとのゲート平均が0.5か確かめる"],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
}
*/
void test_zero_gate_is_even_average() {
    const std::size_t dim = 2;
    const std::vector<double> weight(dim * 2 * dim, 0.0);
    const std::vector<double> bias(dim, 0.0);
    const SquareGatedFusion fusion(dim, weight, bias);
    std::vector<double> cnn(kSquareCount * dim, 4.0);
    std::vector<double> graph(kSquareCount * dim, 2.0);
    const auto out = fusion.fuse(cnn, graph);
    for (const double value : out.fused)
        require(near(value, 3.0), "zero gate must average the two branches");
    for (const double value : out.gate)
        require(near(value, 0.5), "zero gate weights and bias must give 0.5");
    require(out.square_gate_mean.size() == kSquareCount, "gate mean must have one value per square");
    require(near(out.square_gate_mean[40], 0.5), "square gate mean must be 0.5");
}

/*
{
  "責務": "test_weight_uses_cnn_feature_per_square: ゲートの重みが同じ升のCNN特徴だけを見ることを確かめる",
  "処理": ["次元1でCNN特徴に重み1を掛けるゲートを作る", "升ごとにゲートが升のCNN特徴で変わるか確かめる"],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
}
*/
void test_weight_uses_cnn_feature_per_square() {
    const std::size_t dim = 1;
    // 次元1のゲート: pre = 1 * c + 0 * g + 0
    const std::vector<double> weight{1.0, 0.0};
    const std::vector<double> bias{0.0};
    const SquareGatedFusion fusion(dim, weight, bias);
    std::vector<double> cnn(kSquareCount, 0.0);
    std::vector<double> graph(kSquareCount, 0.0);
    cnn[0] = -50.0;
    cnn[1] = 50.0;
    const auto out = fusion.fuse(cnn, graph);
    require(near(out.gate[0], 0.0), "square 0 gate must follow its CNN feature");
    require(near(out.gate[1], 1.0), "square 1 gate must follow its CNN feature");
    require(near(out.gate[2], 0.5), "square 2 gate must be 0.5 for zero CNN feature");
}

/*
{
  "責務": "test_rejects_invalid_shapes_and_values: 次元・大きさ・非有限値の不正入力を拒否することを確かめる",
  "処理": ["次元0、重みの大きさ違い、バイアスの大きさ違い、NaNを順に与える", "入力の大きさ違いと非有限値を与える"],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければruntime_error"
}
*/
void test_rejects_invalid_shapes_and_values() {
    const std::vector<double> ok_weight(2 * 2 * 2, 0.0);
    const std::vector<double> ok_bias(2, 0.0);
    require(throws_invalid([&] { SquareGatedFusion(0, ok_weight, ok_bias); }), "dim 0 must be rejected");
    require(throws_invalid([&] { SquareGatedFusion(2, std::vector<double>(7, 0.0), ok_bias); }),
            "wrong weight size must be rejected");
    require(throws_invalid([&] { SquareGatedFusion(2, ok_weight, std::vector<double>(3, 0.0)); }),
            "wrong bias size must be rejected");
    auto bad_weight = ok_weight;
    bad_weight[0] = std::nan("");
    require(throws_invalid([&] { SquareGatedFusion(2, bad_weight, ok_bias); }), "NaN weight must be rejected");

    const SquareGatedFusion fusion(2, ok_weight, ok_bias);
    const std::vector<double> good(kSquareCount * 2, 1.0);
    require(throws_invalid([&] { (void)fusion.fuse(std::vector<double>(5, 1.0), good); }),
            "wrong CNN input size must be rejected");
    require(throws_invalid([&] { (void)fusion.fuse(good, std::vector<double>(5, 1.0)); }),
            "wrong GNN input size must be rejected");
    auto inf_input = good;
    inf_input[3] = INFINITY;
    require(throws_invalid([&] { (void)fusion.fuse(inf_input, good); }), "infinite input must be rejected");
    require(fusion.dim() == 2, "dim must be returned");
}

/*
{
  "責務": "test_fusion_gain_uses_best_single_branch: FusionGainがCNN単独とGNN単独の良い方との差になることを確かめる",
  "処理": ["GNN単独が良い場合の差を確かめる", "CNN単独が良い場合の差を確かめる", "非有限値を拒否することを確かめる"],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
}
*/
void test_fusion_gain_uses_best_single_branch() {
    // 融合1500、CNN単独1400、GNN単独1450: 最良の単独枝は1450
    require(near(kadoka::yukina_fusion::fusion_gain(RatingSet{1500.0, 1400.0, 1450.0}), 50.0),
            "gain must be measured against the better single branch");
    // CNN単独が良い場合は融合がそれを下回れば負になる
    require(near(kadoka::yukina_fusion::fusion_gain(RatingSet{1300.0, 1400.0, 1000.0}), -100.0),
            "negative gain must be reported when fusion is below the best single branch");
    require(throws_invalid([] { (void)kadoka::yukina_fusion::fusion_gain(RatingSet{std::nan(""), 1.0, 1.0}); }),
            "non-finite rating must be rejected");
}

/*
{
  "責務": "test_disagreement_record_rules: 不一致の記録と判定不能・一致の扱いを確かめる",
  "処理": ["異なる手は記録される", "同じ手は記録されない", "候補なしは判定しない", "空の局面キーを拒否する"],
  "引数": { },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "不一致ならruntime_error"
}
*/
void test_disagreement_record_rules() {
    using kadoka::yukina_fusion::make_disagreement_record;
    const auto record = make_disagreement_record("sfen-a", "7g7f", "2g2f");
    require(record.has_value(), "different moves must be recorded");
    require(record->position_key == "sfen-a" && record->cnn_move == "7g7f" && record->gnn_move == "2g2f",
            "record must keep position and both moves");
    require(!make_disagreement_record("sfen-a", "7g7f", "7g7f").has_value(), "same moves must not be recorded");
    require(!make_disagreement_record("sfen-a", "", "7g7f").has_value(), "missing CNN candidate must not be judged");
    require(!make_disagreement_record("sfen-a", "7g7f", "").has_value(), "missing GNN candidate must not be judged");
    require(throws_invalid([] { (void)make_disagreement_record("", "7g7f", "2g2f"); }),
            "empty position key must be rejected");
}

/*
{
  "責務": "test_disagreement_dataset_deduplicates: 不一致データ集合が局面キーの重複を除き、不正入力を拒否することを検証する",
  "処理": ["新規追加はtrueになる", "同じ局面キーの再登録は無視されfalseになる", "空の局面キーや同一の手は拒否する"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "失敗時は例外を送出する",
  "エラー": { "std::runtime_error": "期待と異なる結果のとき" }
}
*/
void test_disagreement_dataset_deduplicates() {
    using kadoka::yukina_fusion::DisagreementDataset;
    using kadoka::yukina_fusion::DisagreementRecord;
    DisagreementDataset dataset;
    require(dataset.size() == 0, "new dataset must be empty");
    require(dataset.add(DisagreementRecord{"sfen-a", "7g7f", "2g2f"}), "first record must be added");
    require(!dataset.add(DisagreementRecord{"sfen-a", "1g1f", "9g9f"}), "same position key must be ignored");
    require(dataset.add(DisagreementRecord{"sfen-b", "7g7f", "2g2f"}), "other position must be added");
    require(dataset.size() == 2, "dataset must hold two distinct positions");
    require(dataset.contains("sfen-a") && !dataset.contains("sfen-c"), "contains must reflect registered keys");
    require(dataset.records()[0].cnn_move == "7g7f", "the first registered record must be kept");
    require(throws_invalid([&] { dataset.add(DisagreementRecord{"", "7g7f", "2g2f"}); }),
            "empty position key must be rejected");
    require(throws_invalid([&] { dataset.add(DisagreementRecord{"sfen-d", "", "2g2f"}); }),
            "empty CNN move must be rejected");
    require(throws_invalid([&] { dataset.add(DisagreementRecord{"sfen-d", "7g7f", "7g7f"}); }),
            "identical moves must be rejected");
    require(dataset.size() == 2, "rejected records must not change the dataset");
}

/*
{
  "責務": "参加者識別子の既知判定が#317の7件だけを受け付け、別名や空を拒否することを検証する",
  "処理": ["7件の識別子が既知であることを確かめる", "別名・大文字違い・空文字・前後の空白が未知であることを確かめる"],
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::runtime_error": "判定結果が期待と違うとき" }
}
*/
void test_known_participant_ids() {
    using namespace kadoka::yukina_fusion;
    require(is_known_yukina_participant(kPureCnnGnnFusionV1), "pure_cnn_gnn_fusion_v1 must be known");
    require(is_known_yukina_participant(kPureSquareGatedFusionV1), "pure_square_gated_fusion_v1 must be known");
    require(is_known_yukina_participant(kPureDualBranchPolicyValueV1),
            "pure_dual_branch_policy_value_v1 must be known");
    require(is_known_yukina_participant(kPureCnnGnnGuidedSearchV1), "pure_cnn_gnn_guided_search_v1 must be known");
    require(is_known_yukina_participant(kYukinaCnnOnlyV1), "yukina_cnn_only_v1 must be known");
    require(is_known_yukina_participant(kYukinaGnnOnlyV1), "yukina_gnn_only_v1 must be known");
    require(is_known_yukina_participant(kYukinaFusionV1), "yukina_fusion_v1 must be known");
    require(!is_known_yukina_participant(""), "empty id must be unknown");
    require(!is_known_yukina_participant("YUKINA_FUSION_V1"), "ids are case sensitive");
    require(!is_known_yukina_participant(" yukina_fusion_v1"), "surrounding spaces must be unknown");
    require(!is_known_yukina_participant("yukina_fusion"), "aliases must be unknown");
}

} // namespace

/*
{
  "責務": "kadoka_yukina_fusion_test の入口。全テストを実行し、失敗があれば終了コード1を返す",
  "処理": ["各テストを順に実行する", "失敗理由を標準エラーへ出す"],
  "引数": { "argc": "未使用", "argv": "未使用" },
  "戻り値": { "exit_code": "全て成功なら0、失敗なら1" },
  "副作用": "失敗時に標準エラーへ出力する",
  "エラー": "例外は捕捉して失敗として扱う"
}
*/
int main(int /*argc*/, char** /*argv*/) {
    try {
        test_gate_selects_cnn_when_bias_is_large();
        test_gate_selects_gnn_when_bias_is_negative();
        test_zero_gate_is_even_average();
        test_weight_uses_cnn_feature_per_square();
        test_rejects_invalid_shapes_and_values();
        test_fusion_gain_uses_best_single_branch();
        test_disagreement_record_rules();
        test_disagreement_dataset_deduplicates();
        test_known_participant_ids();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_yukina_fusion_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
