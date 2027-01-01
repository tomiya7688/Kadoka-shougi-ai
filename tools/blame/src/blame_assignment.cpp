#include "kadoka/blame/blame_assignment.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::blame {
namespace {

/*
{
  "責務": { "validate_config": "遡る範囲と減衰の設定が有効か確認する" },
  "処理": [
    "horizon が1以上か検査する",
    "discount が0より大きく1以下の有限値か検査する"
  ],
  "引数": { "config": "検査する設定" },
  "戻り値": [],
  "エラー": {
    "std::invalid_argument": "範囲外の場合"
  }
}
*/
void validate_config(const BlameConfig& config) {
    if (config.horizon == 0)
        throw std::invalid_argument("horizon must be at least 1");
    if (!std::isfinite(config.discount) || config.discount <= 0.0 || config.discount > 1.0)
        throw std::invalid_argument("discount must be finite and within (0, 1]");
}

/*
{
  "責務": { "validate_moves": "着手一覧の手数が増加し、識別子が空でないか確認する" },
  "処理": [
    "各手の識別子を検査する",
    "直前の手より手数が大きいか検査する"
  ],
  "引数": { "moves": "検査する着手一覧" },
  "戻り値": [],
  "エラー": {
    "std::invalid_argument": "識別子が空、または手数が増加しない場合"
  }
}
*/
void validate_moves(const std::span<const MoveRecord> moves) {
    for (std::size_t i = 0; i < moves.size(); ++i) {
        if (moves[i].move_id.empty())
            throw std::invalid_argument("move_id must not be empty");
        if (i > 0 && moves[i].ply <= moves[i - 1].ply)
            throw std::invalid_argument("move plies must strictly increase");
    }
}

/*
{
  "責務": { "validate_events": "崩壊の深刻度が有限かつ0以上1以下か確認する" },
  "処理": [
    "各崩壊の深刻度を検査する"
  ],
  "引数": { "events": "検査する崩壊の一覧" },
  "戻り値": [],
  "エラー": {
    "std::invalid_argument": "深刻度が非有限または範囲外の場合"
  }
}
*/
void validate_events(const std::span<const CollapseEvent> events) {
    for (const auto& event : events) {
        if (!std::isfinite(event.severity) || event.severity < 0.0 || event.severity > 1.0)
            throw std::invalid_argument("severity must be finite and within [0, 1]");
    }
}

} /* namespace */

/*
{
  "責務": { "assign_blame": "崩壊の直前の手へ、horizon 手までの範囲で責任を配る" },
  "処理": [
    "設定と入力の値域を検査する",
    "各崩壊について、崩壊より前で horizon 手以内の手を集める",
    "手からの距離に応じた重みを掛け、崩壊の深刻度に合わせて正規化して配る",
    "手ごとに合算し手数順に並べる"
  ],
  "引数": {
    "moves": "手数の昇順に並んだ着手一覧",
    "events": "崩壊の一覧",
    "config": "遡る範囲と減衰の設定"
  },
  "戻り値": { "result": "責任配分と未配分の件数" },
  "副作用": [],
  "エラー": {
    "std::invalid_argument": "設定・入力の値域外、手数が増加しない、着手識別子が空の場合"
  }
}
*/
BlameResult assign_blame(const std::span<const MoveRecord> moves, const std::span<const CollapseEvent> events,
                         const BlameConfig& config) {
    validate_config(config);
    validate_moves(moves);
    validate_events(events);

    std::vector<double> blame(moves.size(), 0.0);
    BlameResult result;

    for (const auto& event : events) {
        /* 1: 崩壊より前で horizon 手以内の手を集め、崩壊に最も近い候補を基準（重み1）にする */
        std::vector<std::size_t> window;
        std::size_t nearest = 0;
        for (std::size_t i = 0; i < moves.size(); ++i) {
            if (moves[i].ply >= event.ply)
                continue;
            const std::size_t distance = event.ply - moves[i].ply;
            if (distance > config.horizon)
                continue;
            if (window.empty() || distance < nearest)
                nearest = distance;
            window.push_back(i);
        }

        if (window.empty()) {
            result.unattributed_events += 1;
            continue;
        }

        /*
         * 2: 基準からの距離に応じて重みを付け、重みの割合で深刻度を配る（合計は深刻度と一致する）。
         * 基準の重みは1なので合計は1以上になり、遠い候補の重みが0に潰れても除算は安全。
         */
        std::vector<double> weights;
        double total = 0.0;
        for (const std::size_t i : window) {
            const std::size_t steps_back = event.ply - moves[i].ply - nearest;
            const double weight = std::pow(config.discount, static_cast<double>(steps_back));
            weights.push_back(weight);
            total += weight;
        }
        for (std::size_t k = 0; k < window.size(); ++k)
            blame[window[k]] += event.severity * weights[k] / total;
    }

    /* 3: 責任が正の手だけを手数の順に返す */
    for (std::size_t i = 0; i < moves.size(); ++i) {
        if (blame[i] > 0.0)
            result.shares.push_back(BlameShare{moves[i].ply, moves[i].move_id, blame[i]});
    }
    return result;
}

} /* namespace kadoka::blame */
