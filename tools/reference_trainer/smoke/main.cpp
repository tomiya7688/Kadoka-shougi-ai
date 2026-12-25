#include "kadoka/training/checkpoint_store.hpp"
#include "kadoka/training/reference_trainer.hpp"

#include <cmath>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// 既定の epoch 数。第3引数を省いた時に使う。
// 仮の値（Issue #100）: 根拠と自動調整の方法は未決。
constexpr int kEpochs = 3;
// 第3引数で指定できる epoch 数の上限と下限。
// 仮の値（Issue #100）: 上限と下限の根拠は未決。
constexpr int kMinEpochs = 2;
constexpr int kMaxEpochs = 1000;
// 固定 seed。再現性のために使う。
// 仮の値（Issue #100）: 値の根拠は未決。
constexpr std::uint64_t kSeed = 2026;

// {
//   責務: [require: 条件が偽なら検査失敗として例外を投げる],
//   引数: [condition: 検査する条件], [message: 失敗時の説明]
//   戻り値: []
// }
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [parse_number: CSVの1セルを数値へ変換し、読めない場合は行番号と列名を示して失敗させる],
//   引数: [cell: CSVの1セルの文字列], [row: 行番号（ヘッダを1行目として数える）], [column: 列名]
//   戻り値: [value: 変換できた数値]
//   エラー: [空、数値として読めない、末尾に余りがある場合は invalid_argument]
// }
double parse_number(const std::string& cell, std::size_t row, const std::string& column) {
    const std::string message =
        "training smoke dataset row " + std::to_string(row) + " column " + column + " is not a number: " + cell;
    // 空のセルは数値ではないので不正とする。
    if (cell.empty()) {
        throw std::invalid_argument(message);
    }
    double value = 0.0;
    std::size_t pos = 0;
    try {
        value = std::stod(cell, &pos);
    } catch (const std::invalid_argument&) {
        throw std::invalid_argument(message);
    } catch (const std::out_of_range&) {
        throw std::invalid_argument(message);
    }
    // 数値の後ろに余りがあれば（例: "1.0abc"）不正とする。
    if (pos != cell.size()) {
        throw std::invalid_argument(message);
    }
    return value;
}

// {
//   責務: [load_dataset: 固定のCSV（x1,x2,target）を学習データへ読み込む],
//   引数: [path: CSVファイル]
//   戻り値: [data: 学習データ（ヘッダ行を除く）],
//   処理: [各行（ヘッダを含む）の末尾の CR（CRLF の '\r'）だけを取り除く],
//   エラー: [ファイルが開けない、形式が不正な場合はruntime_error。数値に変換できないセルは invalid_argument で行番号と列名を示す]
// }
std::vector<kadoka::training::TrainingExample> load_dataset(const std::filesystem::path& path) {
    std::ifstream input(path);
    require(input.is_open(), "training smoke dataset cannot be opened: " + path.string());

    std::vector<kadoka::training::TrainingExample> data;
    std::string line;
    std::getline(input, line); // ヘッダ行は読み飛ばす。
    // 行末の CR（CRLF の '\r'）を取り除く。途中の文字は触らない。
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    // 行番号は、ヘッダを1行目として数える。
    std::size_t row = 1;
    while (std::getline(input, line)) {
        // 行末の CR（CRLF の '\r'）を取り除く。途中の文字は触らない。
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        ++row;
        std::istringstream fields(line);
        std::string x1;
        std::string x2;
        std::string target;
        require(std::getline(fields, x1, ',') && std::getline(fields, x2, ',') && std::getline(fields, target),
                "training smoke dataset row is malformed");
        kadoka::training::TrainingExample example;
        // 各セルを数値へ変換し、読めなければ行番号と列名を含む例外にする。
        example.features = {parse_number(x1, row, "x1"), parse_number(x2, row, "x2")};
        example.target = parse_number(target, row, "target");
        data.push_back(example);
    }
    require(!data.empty(), "training smoke dataset has no rows");
    return data;
}

// {
//   責務: [parse_epochs: 第3引数の文字列を epoch 数（2以上1000以下の整数）として読む],
//   引数: [text: 第3引数の文字列]
//   戻り値: [epochs: 読めた epoch 数]
//   エラー: [整数として読めない、または範囲外の場合は invalid_argument]
// }
int parse_epochs(const std::string& text) {
    char* end = nullptr;
    const long value = std::strtol(text.c_str(), &end, 10);
    if (text.empty() || end == nullptr || *end != '\0') {
        throw std::invalid_argument("epochs is not an integer: " + text);
    }
    if (value < kMinEpochs || value > kMaxEpochs) {
        throw std::invalid_argument("epochs must be from " + std::to_string(kMinEpochs) + " to " +
                                    std::to_string(kMaxEpochs) + ": " + text);
    }
    return static_cast<int>(value);
}

// {
//   責務: [run_smoke: 小さな学習を指定の epoch 数だけ完走させ、checkpointの保存・再読込・推論を確かめる],
//   引数: [fixture_dir: 同梱の固定データの場所], [work_dir: 出力先（checkpointを書く）], [epochs: 学習する epoch 数]
//   戻り値: []
// }
void run_smoke(const std::filesystem::path& fixture_dir, const std::filesystem::path& work_dir, int epochs) {
    const std::vector<kadoka::training::TrainingExample> data = load_dataset(fixture_dir / "tiny_linear.csv");

    kadoka::training::ReferenceTrainerConfig config;
    config.feature_count = 2;
    // 仮の値（Issue #100）: 学習率の根拠と自動調整は未決。
    config.learning_rate = 0.05;
    config.seed = kSeed;
    // 仮の文字列（Issue #100）: 設定と dataset の識別子は、本番の値を決めるまでの固定文字列。
    config.config_hash = "training-smoke-v1";
    config.dataset_version = "tiny-linear-v1";

    // 1. 指定の epoch 数だけ学習し、損失が有限で下がることを確かめる。
    kadoka::training::LinearSgdTrainer trainer(config);
    const double first_loss = trainer.train_epoch(data);
    double last_loss = first_loss;
    for (int epoch = 1; epoch < epochs; ++epoch) {
        last_loss = trainer.train_epoch(data);
        require(std::isfinite(last_loss), "training loss is not finite");
    }
    require(std::isfinite(first_loss) && last_loss < first_loss, "training loss did not decrease");
    require(trainer.epoch() == epochs && trainer.step() == static_cast<std::size_t>(epochs) * data.size(),
            "training counters are wrong");

    // 2. checkpointを保存し、設定の識別子を付けて読み直す。
    const std::filesystem::path checkpoint = work_dir / "tiny_linear.ckpt";
    std::filesystem::remove(checkpoint);
    kadoka::training::save_checkpoint(checkpoint, trainer.save_state({{"loss", last_loss}}));
    const auto loaded = kadoka::training::load_checkpoint(
        checkpoint, kadoka::training::CheckpointCompatibility{config.config_hash, config.dataset_version});

    // 3. 新しい学習器へ復元し、推論が有限値を返すことを確かめる。
    kadoka::training::LinearSgdTrainer restored(config);
    restored.restore_state(loaded);
    require(restored.epoch() == epochs, "restored epoch is wrong");
    const double prediction = restored.predict({0.5, -0.5});
    require(std::isfinite(prediction), "inference returned a non-finite value");
    // 仮の値（Issue #100）: 許容誤差は 0（完全一致）としている。許容誤差の根拠は未決。
    require(prediction == trainer.predict({0.5, -0.5}), "restored inference differs from the trained model");

    std::cout << "training smoke: epochs=" << epochs << " first_loss=" << first_loss << " last_loss=" << last_loss
              << " checkpoint=" << checkpoint.string() << '\n';
}

} // namespace

// {
//   責務: [main: 引数の固定データと出力先、任意の epoch 数で学習の煙試験を行い、結果を終了コードで返す],
//   引数: [argv: 固定データのディレクトリ、出力先ディレクトリ、任意の epoch 数（2以上1000以下、省略時は3）],
//   戻り値: [exit_code: 成功0、失敗1、引数誤り2]
// }
int main(int argc, char** argv) {
    if (argc != 3 && argc != 4) {
        std::cerr << "usage: kadoka_training_smoke <fixture-dir> <work-dir> [epochs]\n";
        return 2;
    }
    int epochs = kEpochs;
    if (argc == 4) {
        try {
            epochs = parse_epochs(argv[3]);
        } catch (const std::invalid_argument& error) {
            std::cerr << "Kadoka training smoke: invalid arguments: " << error.what() << '\n';
            return 2;
        }
    }
    try {
        const std::filesystem::path work_dir{argv[2]};
        std::filesystem::create_directories(work_dir);
        run_smoke(argv[1], work_dir, epochs);
        std::cout << "Kadoka training smoke: OK\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Kadoka training smoke: FAILED: " << error.what() << '\n';
        return 1;
    }
}
