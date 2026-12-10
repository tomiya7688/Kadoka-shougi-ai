#include "kadoka/blame/blame_assignment.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::blame {
namespace {

// {
//   責務: [validate_config: 遡る範囲と減衰の設定が有効か確認する],
//   処理: [1: horizon が1以上か検査する] [2: discount が0より大きく1以下の有限値か検査する],
//   引数: [config: 検査する設定],
//   戻り値: [],
//   エラー: [範囲外ならinvalid_argument]
// }
void validate_config(const BlameConfig& config) {
    if (config.horizon == 0)
        throw std::invalid_argument("horizon must be at least 1");
    if (!std::isfinite(config.discount) || config.discount <= 0.0 || config.discount > 1.0)
        throw std::invalid_argument("discount must be finite and within (0, 1]");
}

// {
//   責務: [validate_moves: 着手一覧の手数が増加し、識別子が空でないか確認する],
//   処理: [1: 各手の識別子を検査する] [2: 直前の手より手数が大きいか検査する],
//   引数: [moves: 検査する着手一覧],
//   戻り値: [],
//   エラー: [識別子が空、または手数が増加しない場合はinvalid_argument]
// }
void validate_moves(const std::span<const MoveRecord> moves) {
    for (std::size_t i = 0; i < moves.size(); ++i) {
        if (moves[i].move_id.empty())
            throw std::invalid_argument("move_id must not be empty");
        if (i > 0 && moves[i].ply <= moves[i - 1].ply)
            throw std::invalid_argument("move plies must strictly increase");
    }
}

// {
//   責務: [validate_events: 崩壊の深刻度が有限かつ0以上1以下か確認する],
//   処理: [1: 各崩壊の深刻度を検査する],
//   引数: [events: 検査する崩壊の一覧],
//   戻り値: [],
//   エラー: [深刻度が非有限または範囲外ならinvalid_argument]
// }
void validate_events(const std::span<const CollapseEvent> events) {
    for (const auto& event : events) {
        if (!std::isfinite(event.severity) || event.severity < 0.0 || event.severity > 1.0)
            throw std::invalid_argument("severity must be finite and within [0, 1]");
    }
}

} // namespace

BlameResult assign_blame(const std::span<const MoveRecord> moves, const std::span<const CollapseEvent> events,
                         const BlameConfig& config) {
    validate_config(config);
    validate_moves(moves);
    validate_events(events);

    std::vector<double> blame(moves.size(), 0.0);
    BlameResult result;

    for (const auto& event : events) {
        // 1: 崩壊より前で horizon 手以内の手を集め、距離 d（1 から horizon）に応じた重みを付ける
        std::vector<std::size_t> window;
        std::vector<double> weights;
        double total = 0.0;
        for (std::size_t i = 0; i < moves.size(); ++i) {
            if (moves[i].ply >= event.ply)
                continue;
            const std::size_t distance = event.ply - moves[i].ply;
            if (distance > config.horizon)
                continue;
            // 崩壊の直前の手（d = 1）を重み1とし、遡るごとに discount を掛ける
            const double weight = std::pow(config.discount, static_cast<double>(distance - 1));
            window.push_back(i);
            weights.push_back(weight);
            total += weight;
        }

        if (window.empty()) {
            result.unattributed_events += 1;
            continue;
        }

        // 2: 崩壊の深刻度を重みの割合で配り、配った合計が深刻度と一致するようにする
        for (std::size_t k = 0; k < window.size(); ++k)
            blame[window[k]] += event.severity * weights[k] / total;
    }

    // 3: 責任が正の手だけを手数の順に返す
    for (std::size_t i = 0; i < moves.size(); ++i) {
        if (blame[i] > 0.0)
            result.shares.push_back(BlameShare{moves[i].ply, moves[i].move_id, blame[i]});
    }
    return result;
}

} // namespace kadoka::blame
