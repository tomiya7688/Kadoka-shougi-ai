#include "kadoka/amber_forest/amber_forest.hpp"

#include <cmath>
#include <cstddef>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::amber_forest {
namespace {

namespace gb = kadoka::gradient_boosting;

constexpr const char* kFormatHeader = "amber_forest v1";
constexpr std::size_t kOutcomeCount = 3;

/*
{
  "責務": { "require": "条件が偽なら std::invalid_argument を投げる" },
  "引数": { "condition": "満たすべき条件", "message": "例外の説明" }
}
*/
void require(bool condition, const char* message) {
    if (!condition) {
        throw std::invalid_argument(message);
    }
}

/*
{
  "責務": { "check_rows": "特徴行列と目標の行数が一致し、行が空でないことを確かめる" },
  "引数": {
    "x": "特徴行列",
    "row_count": "目標の件数",
    "allow_empty": "空を許すなら true（検証データ用）"
  },
  "エラー": { "std::invalid_argument": "行数の不一致、または空の可否に反する" }
}
*/
void check_rows(const gb::Matrix& x, std::size_t row_count, bool allow_empty) {
    require(allow_empty || !x.empty(), "学習データの特徴行列が空です");
    require(x.size() == row_count, "特徴行列と目標の行数が一致しません");
}

/*
{
  "責務": { "one_hot_target": "結果の添字を、指定した結果だけ 1 になる目標へ変換する" },
  "引数": { "outcome": "結果の列（0 から 2）", "target": "1 にする結果の添字" },
  "戻り値": { "target": "one-hot の目標列" },
  "エラー": { "std::invalid_argument": "結果が 0 から 2 の外" }
}
*/
std::vector<double> one_hot_target(const std::vector<int>& outcome, std::size_t target) {
    std::vector<double> y;
    y.reserve(outcome.size());
    for (const int value : outcome) {
        require(value >= 0 && static_cast<std::size_t>(value) < kOutcomeCount,
                "結果は 0 から 2 の値である必要があります");
        y.push_back(static_cast<std::size_t>(value) == target ? 1.0 : 0.0);
    }
    return y;
}

/*
{
  "責務": { "read_section": "「section 節名 バイト数」の行と本文を読み、本文を返す" },
  "処理": [
    "行を読み、タグ・節名・バイト数の順になっていることを確かめる",
    "バイト数の本文を切り出し、読み位置を本文の後ろへ進める"
  ],
  "引数": { "text": "全体のテキスト", "pos": "読み位置。成功時は本文の直後へ進む", "expected_name": "期待する節名" },
  "戻り値": { "body": "節の本文" },
  "エラー": { "std::invalid_argument": "行の形式、節名、バイト数が本文と合わない" }
}
*/
std::string read_section(const std::string& text, std::size_t& pos, const std::string& expected_name) {
    const std::size_t eol = text.find('\n', pos);
    require(eol != std::string::npos, "節の行が途中で切れています");
    std::istringstream line(text.substr(pos, eol - pos));
    std::string tag;
    std::string name;
    std::size_t bytes = 0;
    line >> tag >> name >> bytes;
    require(!line.fail() && tag == "section", "節の行の形式が不正です");
    std::string extra;
    require(!(line >> extra), "節の行に余分な語があります");
    require(name == expected_name, "節の順序または名前が不正です");
    const std::size_t begin = eol + 1;
    require(bytes <= text.size() - begin, "節のバイト数が本文を超えています");
    pos = begin + bytes;
    return text.substr(begin, bytes);
}

/*
{
  "責務": { "append_section": "節の行と本文を出力へ追加する" },
  "引数": { "out": "出力先", "name": "節名", "body": "節の本文" }
}
*/
void append_section(std::string& out, const std::string& name, const std::string& body) {
    out += "section " + name + " " + std::to_string(body.size()) + "\n";
    out += body;
}

/*
{
  "責務": { "require_not_cancelled": "取消フラグが真なら学習を止めるための例外を投げる" },
  "引数": { "cancel": "取消フラグ。nullptr なら何もしない" },
  "エラー": { "std::runtime_error": "取消フラグが真" }
}
*/
void require_not_cancelled(const std::atomic<bool>* cancel) {
    if (cancel != nullptr && cancel->load()) {
        throw std::runtime_error("琥珀の森の学習が取り消されました");
    }
}

} // namespace

AmberForestModel::AmberForestModel(gb::GradientBoostingModel wdl_win, gb::GradientBoostingModel wdl_draw,
                                   gb::GradientBoostingModel wdl_loss, gb::GradientBoostingModel rank)
    : wdl_win_(std::move(wdl_win)), wdl_draw_(std::move(wdl_draw)), wdl_loss_(std::move(wdl_loss)),
      rank_(std::move(rank)) {
    require(wdl_win_.feature_count() == wdl_draw_.feature_count() &&
                wdl_win_.feature_count() == wdl_loss_.feature_count(),
            "WDL の 3 本の特徴次元が一致しません");
}

WdlOutput AmberForestModel::predict_wdl(const std::vector<double>& x) const {
    const double raw[kOutcomeCount] = {wdl_win_.predict(x), wdl_draw_.predict(x), wdl_loss_.predict(x)};
    double clamped[kOutcomeCount];
    double sum = 0.0;
    for (std::size_t i = 0; i < kOutcomeCount; ++i) {
        clamped[i] = raw[i] < 0.0 ? 0.0 : raw[i];
        sum += clamped[i];
    }
    if (sum <= 0.0) {
        return WdlOutput{};
    }
    WdlOutput output;
    output.win = clamped[0] / sum;
    output.draw = clamped[1] / sum;
    output.loss = clamped[2] / sum;
    return output;
}

double AmberForestModel::predict_rank(const std::vector<double>& x) const {
    return rank_.predict(x);
}

std::size_t AmberForestModel::select_move(const gb::Matrix& candidates) const {
    require(!candidates.empty(), "候補が空です（合法手が無い局面は呼び出し側で扱います）");
    std::size_t best = 0;
    double best_score = rank_.predict(candidates[0]);
    for (std::size_t i = 1; i < candidates.size(); ++i) {
        const double score = rank_.predict(candidates[i]);
        if (score > best_score) {
            best = i;
            best_score = score;
        }
    }
    return best;
}

std::optional<std::size_t> AmberForestModel::select_legal_move(const gb::Matrix& candidates,
                                                               const std::vector<bool>& legal) const {
    require(legal.size() == candidates.size(), "合法フラグと候補の件数が一致しません");
    std::optional<std::size_t> best;
    double best_score = 0.0;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (!legal[i]) {
            continue;
        }
        const double score = rank_.predict(candidates[i]);
        if (!best.has_value() || score > best_score) {
            best = i;
            best_score = score;
        }
    }
    return best;
}

std::string AmberForestModel::serialize() const {
    std::string out = std::string(kFormatHeader) + "\n";
    append_section(out, "wdl_win", wdl_win_.serialize());
    append_section(out, "wdl_draw", wdl_draw_.serialize());
    append_section(out, "wdl_loss", wdl_loss_.serialize());
    append_section(out, "rank", rank_.serialize());
    return out;
}

AmberForestModel AmberForestModel::deserialize(const std::string& text) {
    const std::string header = std::string(kFormatHeader) + "\n";
    require(text.compare(0, header.size(), header) == 0, "形式名または版が不正です");
    std::size_t pos = header.size();
    const std::string win = read_section(text, pos, "wdl_win");
    const std::string draw = read_section(text, pos, "wdl_draw");
    const std::string loss = read_section(text, pos, "wdl_loss");
    const std::string rank = read_section(text, pos, "rank");
    require(pos == text.size(), "節の後に余分なテキストがあります");
    return AmberForestModel(gb::GradientBoostingModel::deserialize(win), gb::GradientBoostingModel::deserialize(draw),
                            gb::GradientBoostingModel::deserialize(loss), gb::GradientBoostingModel::deserialize(rank));
}

const gb::GradientBoostingModel& AmberForestModel::wdl_win() const {
    return wdl_win_;
}

const gb::GradientBoostingModel& AmberForestModel::wdl_draw() const {
    return wdl_draw_;
}

const gb::GradientBoostingModel& AmberForestModel::wdl_loss() const {
    return wdl_loss_;
}

const gb::GradientBoostingModel& AmberForestModel::rank() const {
    return rank_;
}

AmberForestFit train_amber_forest(const AmberForestSamples& samples, const gb::GradientBoostingConfig& config,
                                  const std::atomic<bool>* cancel) {
    check_rows(samples.wdl_x, samples.wdl_outcome.size(), false);
    check_rows(samples.rank_x, samples.rank_target.size(), false);
    check_rows(samples.wdl_heldout_x, samples.wdl_heldout_outcome.size(), true);
    check_rows(samples.rank_heldout_x, samples.rank_heldout_target.size(), true);

    // 回帰 1 本ごとに取消フラグを確かめる。木の途中では止めない
    const auto check_cancel = [cancel]() { require_not_cancelled(cancel); };

    std::vector<gb::GradientBoostingFit> wdl_fits;
    wdl_fits.reserve(kOutcomeCount);
    for (std::size_t k = 0; k < kOutcomeCount; ++k) {
        check_cancel();
        wdl_fits.push_back(gb::fit_gradient_boosting(samples.wdl_x, one_hot_target(samples.wdl_outcome, k),
                                                     samples.wdl_heldout_x,
                                                     one_hot_target(samples.wdl_heldout_outcome, k), config));
    }
    check_cancel();
    gb::GradientBoostingFit rank_fit = gb::fit_gradient_boosting(
        samples.rank_x, samples.rank_target, samples.rank_heldout_x, samples.rank_heldout_target, config);

    AmberForestModel model(wdl_fits[0].model, wdl_fits[1].model, wdl_fits[2].model, rank_fit.model);
    return AmberForestFit{std::move(model), std::move(wdl_fits), std::move(rank_fit)};
}

WdlOutput apply_calibration(const WdlOutput& raw, const WdlCalibration& calibration) {
    require(std::isfinite(calibration.temperature) && calibration.temperature > 0.0,
            "温度は 0 より大きい有限値である必要があります");
    const double exponent = 1.0 / calibration.temperature;
    const double p[kOutcomeCount] = {raw.win, raw.draw, raw.loss};
    double powered[kOutcomeCount];
    double sum = 0.0;
    for (std::size_t i = 0; i < kOutcomeCount; ++i) {
        powered[i] = std::pow(p[i], exponent);
        sum += powered[i];
    }
    if (!(sum > 0.0)) {
        return WdlOutput{};
    }
    WdlOutput output;
    output.win = powered[0] / sum;
    output.draw = powered[1] / sum;
    output.loss = powered[2] / sum;
    return output;
}

WdlCalibration fit_wdl_temperature(const AmberForestModel& model, const gb::Matrix& heldout_x,
                                   const std::vector<int>& heldout_outcome) {
    check_rows(heldout_x, heldout_outcome.size(), false);
    for (const int value : heldout_outcome) {
        require(value >= 0 && static_cast<std::size_t>(value) < kOutcomeCount,
                "結果は 0 から 2 の値である必要があります");
    }
    // 温度の候補は 0.50 から 2.00 まで 0.05 刻み（整数から作り、丸め誤差を溜めない）
    constexpr int kGridMin = 10;
    constexpr int kGridMax = 40;
    constexpr double kGridScale = 20.0;
    // 対数の発散を防ぐ確率の下限（仮の値（#559））
    constexpr double kProbabilityFloor = 1e-12;

    std::vector<WdlOutput> raw_outputs;
    raw_outputs.reserve(heldout_x.size());
    for (const auto& x : heldout_x) {
        raw_outputs.push_back(model.predict_wdl(x));
    }

    WdlCalibration best;
    double best_loss = 0.0;
    bool has_best = false;
    for (int step = kGridMin; step <= kGridMax; ++step) {
        const WdlCalibration candidate{static_cast<double>(step) / kGridScale};
        double loss = 0.0;
        for (std::size_t row = 0; row < raw_outputs.size(); ++row) {
            const WdlOutput calibrated = apply_calibration(raw_outputs[row], candidate);
            const std::size_t outcome = static_cast<std::size_t>(heldout_outcome[row]);
            const double p = outcome == 0 ? calibrated.win : (outcome == 1 ? calibrated.draw : calibrated.loss);
            loss -= std::log(p > kProbabilityFloor ? p : kProbabilityFloor);
        }
        if (!has_best || loss < best_loss) {
            best = candidate;
            best_loss = loss;
            has_best = true;
        }
    }
    return best;
}

} // namespace kadoka::amber_forest
