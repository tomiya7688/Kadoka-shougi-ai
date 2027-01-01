#include "kadoka/sennichite_split_metrics.hpp"

namespace kadoka::shogi {
namespace {

// 分子を分母で割る率を返す。分母が 0 のときは 0 とする。
/*
{
  "責務": { "ratio": "分子と分母から率を求める" },
  "引数": { "numerator": "分子", "denominator": "分母（局数）" },
  "戻り値": { "rate": "分子 / 分母。分母が 0 のとき 0" }
}
*/
double ratio(std::size_t numerator, std::size_t denominator) {
    if (denominator == 0) {
        return 0.0;
    }
    return static_cast<double>(numerator) / static_cast<double>(denominator);
}

} // namespace

// 指定した手番の局だけを集計する。
SideMetrics summarize_side(std::span<const GameRecord> records, Color side) {
    SideMetrics metrics;
    for (const GameRecord& record : records) {
        if (record.side != side) {
            continue;
        }
        ++metrics.games;
        switch (record.result) {
        case GameResult::Win:
            ++metrics.wins;
            break;
        case GameResult::Loss:
            ++metrics.losses;
            break;
        case GameResult::RepetitionDraw:
            ++metrics.repetition_draws;
            break;
        case GameResult::OtherDraw:
            ++metrics.other_draws;
            break;
        }
    }
    metrics.win_rate = ratio(metrics.wins, metrics.games);
    metrics.loss_rate = ratio(metrics.losses, metrics.games);
    metrics.repetition_draw_rate = ratio(metrics.repetition_draws, metrics.games);
    return metrics;
}

// 先手と後手を分けて集計する。
SplitMetrics split_metrics(std::span<const GameRecord> records) {
    SplitMetrics metrics;
    metrics.sente = summarize_side(records, Color::Black);
    metrics.gote = summarize_side(records, Color::White);
    return metrics;
}

} // namespace kadoka::shogi
