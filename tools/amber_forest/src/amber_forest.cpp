#include "kadoka/amber_forest/amber_forest.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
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

AmberForestFit train_amber_forest(const AmberForestSamples& samples, const gb::GradientBoostingConfig& config) {
    check_rows(samples.wdl_x, samples.wdl_outcome.size(), false);
    check_rows(samples.rank_x, samples.rank_target.size(), false);
    check_rows(samples.wdl_heldout_x, samples.wdl_heldout_outcome.size(), true);
    check_rows(samples.rank_heldout_x, samples.rank_heldout_target.size(), true);

    std::vector<gb::GradientBoostingFit> wdl_fits;
    wdl_fits.reserve(kOutcomeCount);
    for (std::size_t k = 0; k < kOutcomeCount; ++k) {
        wdl_fits.push_back(gb::fit_gradient_boosting(samples.wdl_x, one_hot_target(samples.wdl_outcome, k),
                                                     samples.wdl_heldout_x,
                                                     one_hot_target(samples.wdl_heldout_outcome, k), config));
    }
    gb::GradientBoostingFit rank_fit = gb::fit_gradient_boosting(
        samples.rank_x, samples.rank_target, samples.rank_heldout_x, samples.rank_heldout_target, config);

    AmberForestModel model(wdl_fits[0].model, wdl_fits[1].model, wdl_fits[2].model, rank_fit.model);
    return AmberForestFit{std::move(model), std::move(wdl_fits), std::move(rank_fit)};
}

namespace {

// 温度の探索範囲と点数は Issue #559 の欠落項目 3 の v1 の決めた値（対数等間隔、1 を含む）
constexpr double kTemperatureMin = 0.25;
constexpr double kTemperatureMax = 4.0;
constexpr std::size_t kTemperatureSteps = 61;
// 対数の発散を避けるための確率の下限（Issue #559 の数値下限）
constexpr double kProbabilityFloor = 1e-12;

/*
{
  "責務": { "temperature_at": "温度の候補の添字から、対数等間隔の温度を返す" },
  "引数": { "index": "0 以上 kTemperatureSteps 未満の添字" },
  "戻り値": { "temperature": "候補の温度" }
}
*/
double temperature_at(std::size_t index) {
    const double log_min = std::log(kTemperatureMin);
    const double log_max = std::log(kTemperatureMax);
    const double ratio = static_cast<double>(index) / static_cast<double>(kTemperatureSteps - 1);
    return std::exp(log_min + (log_max - log_min) * ratio);
}

/*
{
  "責務": { "probability_of": "WDL の確率から結果の添字に対応する確率を返す" },
  "引数": {
    "output": "WDL の確率",
    "outcome": "0 は勝ち、1 は引き分け、2 は負け"
  },
  "戻り値": { "probability": "その結果の確率" }
}
*/
double probability_of(const WdlOutput& output, int outcome) {
    if (outcome == 0) {
        return output.win;
    }
    if (outcome == 1) {
        return output.draw;
    }
    return output.loss;
}

} // namespace

double fit_wdl_temperature(const std::vector<WdlOutput>& heldout, const std::vector<int>& outcome) {
    require(!heldout.empty(), "校正の検証データが空です");
    require(heldout.size() == outcome.size(), "校正の予測と結果の件数が一致しません");
    for (const int value : outcome) {
        require(value >= 0 && value < static_cast<int>(kOutcomeCount),
                "校正の結果は 0 から 2 の値である必要があります");
    }

    double best_temperature = 1.0;
    double best_nll = 0.0;
    bool has_best = false;
    for (std::size_t i = 0; i < kTemperatureSteps; ++i) {
        const double temperature = temperature_at(i);
        double total = 0.0;
        for (std::size_t row = 0; row < heldout.size(); ++row) {
            const WdlOutput calibrated = apply_wdl_temperature(heldout[row], temperature);
            const double probability = probability_of(calibrated, outcome[row]);
            total += -std::log(std::max(probability, kProbabilityFloor));
        }
        const double nll = total / static_cast<double>(heldout.size());
        // 同点は先に見た（温度の小さい）候補を残す
        if (!has_best || nll < best_nll) {
            best_nll = nll;
            best_temperature = temperature;
            has_best = true;
        }
    }
    return best_temperature;
}

WdlOutput apply_wdl_temperature(const WdlOutput& raw, double temperature) {
    require(std::isfinite(temperature) && temperature > 0.0, "温度は 0 より大きく有限である必要があります");
    for (const double value : {raw.win, raw.draw, raw.loss}) {
        require(std::isfinite(value) && value >= 0.0, "WDL の確率は 0 以上の有限値である必要があります");
    }
    const double inverse = 1.0 / temperature;
    const double win = std::pow(raw.win, inverse);
    const double draw = std::pow(raw.draw, inverse);
    const double loss = std::pow(raw.loss, inverse);
    const double sum = win + draw + loss;
    if (!(sum > 0.0)) {
        // 全部が 0 の入力は一様分布に戻す
        return WdlOutput{};
    }
    return WdlOutput{win / sum, draw / sum, loss / sum};
}

/*
{
  "責務": { "fit_isotonic": "スコアと目標値の組から、スコアの非減少な階段関数を最小二乗で当てはめる（Issue #559）" },
  "処理": [
    "入力を検査し、スコアの昇順に並べる（同じ値は 1 つにまとめて件数と和を持つ）",
    "PAVA: 直前の区間の平均が次の区間の平均より大きければ、件数で重み付けして併合する",
    "各区間の開始スコアと平均値を節点として返す"
  ],
  "引数": {
    "score": "予測スコアの列",
    "target": "目標値の列"
  },
  "戻り値": { "fit": "当てはめた階段関数の節点" },
  "エラー": { "std::invalid_argument": "入力が空、長さの不一致、または有限でない値を含む" }
}
*/
IsotonicFit fit_isotonic(const std::vector<double>& score, const std::vector<double>& target) {
    require(!score.empty(), "等張回帰の入力が空です");
    require(score.size() == target.size(), "等張回帰のスコアと目標の件数が一致しません");
    for (std::size_t row = 0; row < score.size(); ++row) {
        require(std::isfinite(score[row]) && std::isfinite(target[row]), "等張回帰の入力は有限値である必要があります");
    }

    std::vector<std::size_t> order(score.size());
    for (std::size_t row = 0; row < order.size(); ++row) {
        order[row] = row;
    }
    std::stable_sort(order.begin(), order.end(),
                     [&score](std::size_t left, std::size_t right) { return score[left] < score[right]; });

    // 同じスコアの行を 1 つの点にまとめる。block は (開始スコア, 目標の和, 件数)
    struct Block {
        double start;
        double sum;
        double count;
    };
    std::vector<Block> blocks;
    for (std::size_t position = 0; position < order.size(); ++position) {
        const std::size_t row = order[position];
        // 直前の行と同じスコアなら、同じ点として件数と和に足す
        if (position > 0 && score[order[position - 1]] == score[row]) {
            blocks.back().sum += target[row];
            blocks.back().count += 1.0;
            continue;
        }
        blocks.push_back(Block{score[row], target[row], 1.0});
        // 直前の区間の平均が大きければ併合する（PAVA）
        while (blocks.size() >= 2) {
            const Block& last = blocks[blocks.size() - 1];
            const Block& previous = blocks[blocks.size() - 2];
            if (previous.sum / previous.count <= last.sum / last.count) {
                break;
            }
            Block merged{previous.start, previous.sum + last.sum, previous.count + last.count};
            blocks.pop_back();
            blocks.back() = merged;
        }
    }

    IsotonicFit fit;
    fit.knot_score.reserve(blocks.size());
    fit.knot_value.reserve(blocks.size());
    for (const Block& block : blocks) {
        fit.knot_score.push_back(block.start);
        fit.knot_value.push_back(block.sum / block.count);
    }
    return fit;
}

/*
{
  "責務": { "apply_isotonic": "等張回帰の階段関数をスコアに適用する（Issue #559）" },
  "処理": [
    "節点が空、長さの不一致、またはスコアが非有限なら例外にする",
    "開始スコアがスコア以下の最後の節点を探し、その値を返す。最初の節点より小さければ最初の値"
  ],
  "引数": {
    "fit": "fit_isotonic の結果",
    "score": "適用するスコア"
  },
  "戻り値": { "value": "階段関数の値" },
  "エラー": { "std::invalid_argument": "fit が不正、またはスコアが有限でない" }
}
*/
double apply_isotonic(const IsotonicFit& fit, double score) {
    require(!fit.knot_score.empty() && fit.knot_score.size() == fit.knot_value.size(), "等張回帰の節点が不正です");
    require(std::isfinite(score), "等張回帰のスコアは有限値である必要があります");
    const auto found = std::upper_bound(fit.knot_score.begin(), fit.knot_score.end(), score);
    if (found == fit.knot_score.begin()) {
        return fit.knot_value.front();
    }
    const auto index = static_cast<std::size_t>(found - fit.knot_score.begin()) - 1;
    return fit.knot_value[index];
}

/*
{
  "責務": { "fit_wdl_isotonic": "検証データの WDL 予測から、勝ち・引き分け・負けそれぞれの等張回帰を当てはめる（Issue #559）" },
  "処理": [
    "入力を検査する（空、件数の不一致、結果の範囲）",
    "結果の種類ごとに、その確率を予測スコア、結果の有無（1 か 0）を目標として fit_isotonic に渡す"
  ],
  "引数": {
    "heldout": "検証の局面の WDL 予測",
    "outcome": "検証の結果"
  },
  "戻り値": { "fit": "勝ち・引き分け・負けの等張回帰" },
  "エラー": { "std::invalid_argument": "入力が不正、または等張回帰の検査に失敗" }
}
*/
WdlIsotonicFit fit_wdl_isotonic(const std::vector<WdlOutput>& heldout, const std::vector<int>& outcome) {
    require(!heldout.empty(), "等張回帰の検証データが空です");
    require(heldout.size() == outcome.size(), "等張回帰の予測と結果の件数が一致しません");
    for (const int value : outcome) {
        require(value >= 0 && value < static_cast<int>(kOutcomeCount),
                "等張回帰の結果は 0 から 2 の値である必要があります");
    }

    // 結果の種類ごとに、その確率を予測スコア、結果の有無を目標にする（one-vs-rest）
    const auto fit_class = [&heldout, &outcome](int target_outcome) {
        std::vector<double> score;
        std::vector<double> target;
        score.reserve(heldout.size());
        target.reserve(heldout.size());
        for (std::size_t row = 0; row < heldout.size(); ++row) {
            score.push_back(probability_of(heldout[row], target_outcome));
            target.push_back(outcome[row] == target_outcome ? 1.0 : 0.0);
        }
        return fit_isotonic(score, target);
    };

    WdlIsotonicFit fit;
    fit.win = fit_class(0);
    fit.draw = fit_class(1);
    fit.loss = fit_class(2);
    return fit;
}

/*
{
  "責務": { "apply_wdl_isotonic": "WDL の確率に 3 本の等張回帰を適用し、和が 1 の確率に戻す（Issue #559）" },
  "処理": [
    "入力の有限性と非負性を検査する",
    "各確率に対応する等張回帰を適用し、負になれば 0 に切り上げる",
    "和で割る。和が 0 のときは 1/3 ずつの一様分布にする"
  ],
  "引数": {
    "fit": "fit_wdl_isotonic の結果",
    "raw": "校正前の WDL 確率"
  },
  "戻り値": { "output": "校正後の WDL 確率" },
  "エラー": { "std::invalid_argument": "raw が有限でない、または負の値を含む" }
}
*/
WdlOutput apply_wdl_isotonic(const WdlIsotonicFit& fit, const WdlOutput& raw) {
    for (const double value : {raw.win, raw.draw, raw.loss}) {
        require(std::isfinite(value) && value >= 0.0, "WDL の確率は 0 以上の有限値である必要があります");
    }
    const double win = std::max(0.0, apply_isotonic(fit.win, raw.win));
    const double draw = std::max(0.0, apply_isotonic(fit.draw, raw.draw));
    const double loss = std::max(0.0, apply_isotonic(fit.loss, raw.loss));
    const double sum = win + draw + loss;
    if (!(sum > 0.0)) {
        // 全部が 0 になる校正は一様分布に戻す
        return WdlOutput{};
    }
    return WdlOutput{win / sum, draw / sum, loss / sum};
}

/*
{
  "責務": { "select_legal_move": "合法な候補のうち順位スコアが最大の添字を返す（Issue #559）" },
  "処理": [
    "入力の長さ・空・有限性を検査し、合法な候補が無ければ例外にする",
    "合法な候補を先頭から走査し、厳密に大きいスコアの候補だけで更新する。同点は先に見た（添字が小さい）候補を残す"
  ],
  "引数": {
    "score": "候補ごとの順位スコア",
    "legal": "候補ごとの合法フラグ"
  },
  "戻り値": { "index": "選んだ候補の添字" },
  "エラー": { "std::invalid_argument": "入力が不正、または合法な候補が無い" }
}
*/
std::size_t select_legal_move(const std::vector<double>& score, const std::vector<bool>& legal) {
    require(!score.empty(), "候補が空です（合法手が無い局面は呼び出し側で扱います）");
    require(score.size() == legal.size(), "スコアと合法フラグの長さが一致しません");
    for (const double value : score) {
        require(std::isfinite(value), "候補のスコアは有限値である必要があります");
    }
    bool found = false;
    std::size_t best = 0;
    for (std::size_t i = 0; i < score.size(); ++i) {
        if (!legal[i]) {
            continue;
        }
        if (!found || score[i] > score[best]) {
            best = i;
            found = true;
        }
    }
    require(found, "合法な候補がありません");
    return best;
}

namespace {

/*
{
  "責務": { "quantize_model": "GradientBoosting モデルの葉の値を 2^-fraction_bits の格子に丸める（Issue #559）" },
  "処理": [
    "木を複製し、葉の値だけを 2^fraction_bits 倍して最も近い整数に丸め、戻す",
    "丸めの結果が格子の範囲を超える場合は拒否する"
  ],
  "引数": {
    "model": "量子化するモデル",
    "fraction_bits": "小数部のビット数。1 以上 30 以下"
  },
  "戻り値": { "model": "葉を量子化したモデル" },
  "エラー": { "std::invalid_argument": "fraction_bits が範囲外、葉が有限でない、または |値| × 2^fraction_bits が 2^52 を超える" }
}
*/
gb::GradientBoostingModel quantize_model(const gb::GradientBoostingModel& model, int fraction_bits) {
    require(fraction_bits >= 1 && fraction_bits <= 30, "量子化のビット数は 1 以上 30 以下である必要があります");
    // 2 の冪の倍率は浮動小数の乗除で誤差を生まないため、格子の値は厳密に表せる
    const double scale = std::ldexp(1.0, fraction_bits);
    const double limit = std::ldexp(1.0, 52);
    std::vector<gb::RegressionTree> trees = model.trees();
    for (gb::RegressionTree& tree : trees) {
        for (gb::RegressionTree::Node& node : tree.nodes) {
            if (!node.leaf) {
                continue;
            }
            require(std::isfinite(node.value), "葉の値は有限である必要があります");
            const double scaled = node.value * scale;
            require(std::fabs(scaled) <= limit, "葉の値が量子化の格子の範囲を超えています");
            node.value = std::round(scaled) / scale;
        }
    }
    return gb::GradientBoostingModel(model.base(), model.learning_rate(), model.feature_count(), std::move(trees));
}

/*
{
  "責務": { "splitmix64": "64 ビットの整数を混合し、グループ番号から一様に見える値を作る（Issue #559）" },
  "引数": { "value": "混合する整数" },
  "戻り値": { "mixed": "混合後の 64 ビット整数" },
  "副作用": { "なし": "状態を持たない純粋な関数" }
}
*/
std::uint64_t splitmix64(std::uint64_t value) {
    std::uint64_t z = value + 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

} // namespace

AmberForestModel quantize_amber_forest(const AmberForestModel& model, int fraction_bits) {
    return AmberForestModel(
        quantize_model(model.wdl_win(), fraction_bits), quantize_model(model.wdl_draw(), fraction_bits),
        quantize_model(model.wdl_loss(), fraction_bits), quantize_model(model.rank(), fraction_bits));
}

std::vector<bool> split_heldout_by_group(const std::vector<std::uint64_t>& group_ids, int heldout_percent) {
    require(!group_ids.empty(), "グループ番号が空です");
    require(heldout_percent >= 1 && heldout_percent <= 99, "検証の割合は 1 以上 99 以下の百分率である必要があります");
    std::vector<bool> heldout;
    heldout.reserve(group_ids.size());
    for (const std::uint64_t group : group_ids) {
        const auto bucket = static_cast<int>(splitmix64(group) % 100U);
        heldout.push_back(bucket < heldout_percent);
    }
    return heldout;
}

} // namespace kadoka::amber_forest
