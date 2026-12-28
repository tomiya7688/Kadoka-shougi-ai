#include "kadoka/lyrical_slime/board_mobilenet.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <random>
#include <string>
#include <vector>

using namespace kadoka::lyrical_slime;

namespace {

// 測定前に捨てる順伝播の回数（キャッシュと分岐予測を温めるため。Issue #400）
constexpr int kWarmupRuns = 20;
// 遅延を測る順伝播の回数（p95 を安定して求めるため。Issue #400）
constexpr int kMeasuredRuns = 300;
// 入力特徴面を作る乱数の種（同じ条件で再測定できるように固定。Issue #400）
constexpr std::uint64_t kInputSeed = 400;
// 測る入力特徴面の枚数。既定の設定と同じ 32 枚（仮の値。Issue #400）
constexpr int kBenchInputChannels = 32;

/*
{
  "責務": {
    "Row": "1つの設定（規模と活性化・SE の組）の測定結果を保持する"
  },
  "フィールド": {
    "name": "表示用の名前（規模と版）",
    "parameters": "パラメータの総数",
    "median_ms": "1回の順伝播の遅延の中央値（ミリ秒）",
    "p95_ms": "1回の順伝播の遅延の95パーセンタイル（ミリ秒）",
    "checksum": "出力値の和。最適化で計算が消えないことの確認に使う"
  }
}
*/
struct Row {
    std::string name;
    std::size_t parameters = 0;
    double median_ms = 0.0;
    double p95_ms = 0.0;
    double checksum = 0.0;
};

/*
{
  "責務": {
    "scale_name": "規模の列挙値を表示用の文字列へ変換する"
  },
  "引数": {
    "scale": "変換する規模"
  },
  "戻り値": "規模の名前（XS / S / M / L）"
}
*/
const char* scale_name(LyricalScale scale) {
    switch (scale) {
    case LyricalScale::XS:
        return "XS";
    case LyricalScale::S:
        return "S";
    case LyricalScale::M:
        return "M";
    case LyricalScale::L:
        return "L";
    }
    return "?";
}

/*
{
  "責務": {
    "percentile": "昇順に並んだ標本から、指定した割合の位置の値を最近傍順位で取り出す"
  },
  "引数": {
    "sorted": "昇順に並んだ遅延の標本（空でないこと）",
    "fraction": "0 より大きく 1 以下の割合"
  },
  "戻り値": "割合に対応する標本の値",
  "エラー": "標本が空の時は 0 を返す",
  "副作用": "なし"
}
*/
double percentile(const std::vector<double>& sorted, double fraction) {
    if (sorted.empty()) {
        return 0.0;
    }
    auto rank = static_cast<std::size_t>(fraction * static_cast<double>(sorted.size()));
    if (rank >= sorted.size()) {
        rank = sorted.size() - 1;
    }
    return sorted[rank];
}

/*
{
  "責務": {
    "measure_forward": "設定から Board-MobileNet を作り、順伝播の遅延を繰り返し測る"
  },
  "引数": {
    "name": "表示用の名前",
    "config": "測るモデルの設定"
  },
  "戻り値": "パラメータ数、中央値・p95 の遅延（ミリ秒）と出力の和を入れた Row",
  "処理": [
    "seed は kInputSeed から決め、入力特徴面を一様乱数で作る",
    "kWarmupRuns 回を捨ててから kMeasuredRuns 回の遅延を steady_clock で測る",
    "遅延を昇順に並べ、中央値と p95 を取り出す"
  ],
  "副作用": "標準出力には何も書かない"
}
*/
Row measure_forward(const std::string& name, const BoardMobileNetConfig& config) {
    const BoardMobileNet model(config, kInputSeed);

    std::mt19937_64 rng(kInputSeed);
    std::uniform_real_distribution<float> dist(0.0f, 1.0f);
    std::vector<float> planes(static_cast<std::size_t>(config.input_channels) * kBoardArea);
    for (float& value : planes) {
        value = dist(rng);
    }

    Row row;
    row.name = name;
    row.parameters = model.parameter_count();

    for (int i = 0; i < kWarmupRuns; ++i) {
        row.checksum += model.forward(planes).value;
    }

    std::vector<double> samples;
    samples.reserve(kMeasuredRuns);
    for (int i = 0; i < kMeasuredRuns; ++i) {
        const auto start = std::chrono::steady_clock::now();
        const PolicyValueOutput output = model.forward(planes);
        const auto stop = std::chrono::steady_clock::now();
        row.checksum += output.value;
        samples.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
    }

    std::sort(samples.begin(), samples.end());
    row.median_ms = percentile(samples, 0.5);
    row.p95_ms = percentile(samples, 0.95);
    return row;
}

/*
{
  "責務": {
    "print_rows": "測定結果を表の形で標準出力へ書く"
  },
  "引数": {
    "rows": "表示する測定結果の列"
  },
  "戻り値": "なし",
  "副作用": "標準出力へ表を書く"
}
*/
void print_rows(const std::vector<Row>& rows) {
    std::cout << std::left << std::setw(12) << "model" << std::right << std::setw(12) << "params" << std::setw(14)
              << "median_ms" << std::setw(12) << "p95_ms" << std::setw(14) << "evals_per_s" << std::setw(16)
              << "checksum" << "\n";
    for (const Row& row : rows) {
        const double evals_per_second = row.median_ms > 0.0 ? 1000.0 / row.median_ms : 0.0;
        std::cout << std::left << std::setw(12) << row.name << std::right << std::setw(12) << row.parameters
                  << std::setw(14) << std::fixed << std::setprecision(4) << row.median_ms << std::setw(12) << row.p95_ms
                  << std::setw(14) << std::setprecision(1) << evals_per_second << std::setw(16) << std::setprecision(6)
                  << row.checksum << "\n";
    }
}

} // namespace

/*
{
  "責務": {
    "main": "規模 XS/S/M/L ごとに V2 相当（ReLU6・SE なし）と V3 風（h-swish・SE あり）の順伝播を測り、表を出す"
  },
  "引数": {
    "argc": "未使用",
    "argv": "未使用"
  },
  "戻り値": "常に 0（測定の成否は表の値で判断する）",
  "副作用": "標準出力へ表を書く。CTest には登録しない（CPU の速度は環境で変わるため）",
  "補足": [
    "実行は taskset -c 0 のように1コアへ固定して行うと、測定の揺れが小さくなる（Issue #400）"
  ]
}
*/
int main(int /*argc*/, char** /*argv*/) {
    const LyricalScale scales[] = {LyricalScale::XS, LyricalScale::S, LyricalScale::M, LyricalScale::L};
    std::vector<Row> rows;
    for (const LyricalScale scale : scales) {
        BoardMobileNetConfig v2 = preset_config(scale, kBenchInputChannels);
        v2.activation = BlockActivation::ReLU6;
        v2.use_se = false;
        rows.push_back(measure_forward(std::string("V2-") + scale_name(scale), v2));

        BoardMobileNetConfig v3 = preset_config(scale, kBenchInputChannels);
        v3.activation = BlockActivation::HSwish;
        v3.use_se = true;
        rows.push_back(measure_forward(std::string("V3-") + scale_name(scale), v3));
    }
    print_rows(rows);
    return 0;
}
