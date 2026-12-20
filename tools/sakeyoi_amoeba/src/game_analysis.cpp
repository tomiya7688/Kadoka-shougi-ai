#include "kadoka/amoeba/game_analysis.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/attack.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace kadoka::amoeba {

namespace {

/*
{
  "責務": { "is_capture": "指し手が手番側の相手の駒のある升への移動かを判定する" },
  "引数": {
    "position": "指し手の前の局面",
    "move": "判定する指し手",
    "side": "指す側"
  },
  "戻り値": { "capture": "捕獲なら true" },
  "副作用": { "なし": "読み取りのみ" },
  "エラー": { "なし": "例外を投げない" }
}
*/
bool is_capture(const shogi::Position& position, const shogi::Move& move, shogi::Color side) {
    const shogi::Piece& target = position.at(move.to);
    return !target.empty() && target.color != side;
}

/*
{
  "責務": { "population_delta": "記録の時点の自軍と相手の個体数の差を求める" },
  "引数": { "record": "手番の記録" },
  "戻り値": { "delta": "own_after から enemy_after を引いた値" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない" }
}
*/
int population_delta(const MoveRecord& record) {
    return record.own_after - record.enemy_after;
}

/*
{
  "責務": { "is_hoarding_turn": "持ち駒が多く、盤上へ使えていない手番かを判定する" },
  "処理": ["持ち駒が hoard_min_hand 以上で、持ち駒が個体数の過半なら true"],
  "引数": {
    "record": "手番の記録",
    "thresholds": "閾値"
  },
  "戻り値": { "hoarding": "持ち駒の偏りがあれば true" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない" }
}
*/
bool is_hoarding_turn(const MoveRecord& record, const FailureThresholds& thresholds) {
    const int total = record.own_board + record.own_hand;
    return record.own_hand >= thresholds.hoard_min_hand && record.own_hand * 2 > total;
}

/*
{
  "責務": { "is_retained": "捕獲した駒が応手の後も個体数の増加として残っているかを判定する" },
  "引数": { "record": "手番の記録" },
  "戻り値": { "retained": "捕獲で、応手の後の自軍の個体数が手番の前より多ければ true" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない" }
}
*/
bool is_retained(const MoveRecord& record) {
    return record.captured && record.own_after > record.own_before;
}

/*
{
  "責務": { "CaptureRun": "連続して捕獲した手番の範囲を保持する" },
  "フィールド": {
    "begin": "最初の手番の添字",
    "end": "最後の手番の次の添字"
  }
}
*/
struct CaptureRun {
    std::size_t begin = 0;
    std::size_t end = 0;
};

/*
{
  "責務": { "capture_runs": "記録の中で連続して捕獲した手番の範囲を求める" },
  "処理": ["captured が続く範囲を順に切り出す"],
  "引数": { "records": "手番の時系列順の記録" },
  "戻り値": { "runs": "捕獲の連続範囲（長さ1も含む）" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "空の記録は空の結果を返す" }
}
*/
std::vector<CaptureRun> capture_runs(std::span<const MoveRecord> records) {
    std::vector<CaptureRun> runs;
    std::size_t i = 0;
    while (i < records.size()) {
        if (!records[i].captured) {
            ++i;
            continue;
        }
        CaptureRun run{i, i};
        while (run.end < records.size() && records[run.end].captured) {
            ++run.end;
        }
        runs.push_back(run);
        i = run.end;
    }
    return runs;
}

} // namespace

/*
{
  "責務": { "judge_failures": "手番の記録から、該当する失敗類型を自動判定する" },
  "処理": [
    "1手で個体数が collapse_drop 以上減れば POPULATION_COLLAPSE",
    "捕獲後に自軍の個体数が捕獲前より少なければ DRUNK_CAPTURE",
    "連続捕獲（min_chain_length 以上）の後に個体数の差が連続前より悪ければ BAD_TRADE",
    "負けた局で玉が王手された手番があれば KING_NEGLECT",
    "持ち駒が多い手番が hoard_min_records 以上かつ過半なら HOARDING",
    "一時的に増えた個体数が2手以内に元へ戻れば FALSE_GROWTH",
    "個体数で勝る手番で駒価値が value_blind_points 以上負けていれば VALUE_BLINDNESS",
    "捕獲が1回も無く stagnation_min_moves 以上指していれば GROWTH_STAGNATION"
  ],
  "引数": {
    "records": "手番の時系列順の記録",
    "result": "分析対象の側から見た結果",
    "thresholds": "判定の閾値"
  },
  "戻り値": { "kinds": "該当する失敗類型（重複なし、列挙順）" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "空の記録は空の結果を返す" }
}
*/
std::vector<FailureKind> judge_failures(std::span<const MoveRecord> records, SideResult result,
                                        const FailureThresholds& thresholds) {
    std::vector<FailureKind> kinds;
    const std::size_t n = records.size();
    if (n == 0) {
        return kinds;
    }

    bool collapse = false;
    bool drunk = false;
    bool any_capture = false;
    bool king = false;
    bool value_blind = false;
    for (const MoveRecord& record : records) {
        if (record.own_before - record.own_after >= thresholds.collapse_drop) {
            collapse = true;
        }
        if (record.captured) {
            any_capture = true;
            if (record.own_after < record.own_before) {
                drunk = true;
            }
        }
        if (result == SideResult::Loss && record.king_in_danger) {
            king = true;
        }
        if (population_delta(record) > 0 && record.material_delta <= -thresholds.value_blind_points) {
            value_blind = true;
        }
    }

    bool bad_trade = false;
    for (const CaptureRun& run : capture_runs(records)) {
        if (run.end - run.begin < static_cast<std::size_t>(thresholds.min_chain_length)) {
            continue;
        }
        const MoveRecord& first = records[run.begin];
        const MoveRecord& last = records[run.end - 1];
        if (population_delta(last) < first.own_before - first.enemy_before) {
            bad_trade = true;
        }
    }

    std::size_t hoard_turns = 0;
    for (const MoveRecord& record : records) {
        if (is_hoarding_turn(record, thresholds)) {
            ++hoard_turns;
        }
    }
    const bool hoarding = static_cast<int>(hoard_turns) >= thresholds.hoard_min_records && hoard_turns * 2 >= n;

    bool false_growth = false;
    for (std::size_t i = 0; i < n; ++i) {
        if (records[i].own_after <= records[i].own_before) {
            continue;
        }
        // 増えた手から2手番以内に、増える前の個体数へ戻ったかを見る
        for (std::size_t j = i + 1; j < std::min(n, i + 3); ++j) {
            if (records[j].own_after <= records[i].own_before) {
                false_growth = true;
            }
        }
    }

    const bool stagnation = static_cast<int>(n) >= thresholds.stagnation_min_moves && !any_capture;

    if (drunk) {
        kinds.push_back(FailureKind::DrunkCapture);
    }
    if (collapse) {
        kinds.push_back(FailureKind::PopulationCollapse);
    }
    if (bad_trade) {
        kinds.push_back(FailureKind::BadTrade);
    }
    if (king) {
        kinds.push_back(FailureKind::KingNeglect);
    }
    if (hoarding) {
        kinds.push_back(FailureKind::Hoarding);
    }
    if (false_growth) {
        kinds.push_back(FailureKind::FalseGrowth);
    }
    if (value_blind) {
        kinds.push_back(FailureKind::ValueBlindness);
    }
    if (stagnation) {
        kinds.push_back(FailureKind::GrowthStagnation);
    }
    return kinds;
}

/*
{
  "責務": { "summarize_side": "手番の記録から詳細 telemetry を求める" },
  "処理": [
    "捕獲・連続捕獲・保有の割合・持ち駒の偏りを数える",
    "犠牲の後2手番以内の回復を数える",
    "最後の手番の個体数の差から、個体数リードの有無と取りこぼしを求める"
  ],
  "引数": {
    "records": "手番の時系列順の記録",
    "result": "分析対象の側から見た結果",
    "thresholds": "閾値（持ち駒の偏りの判定に使う）"
  },
  "戻り値": { "telemetry": "詳細 telemetry" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "空の記録は既定値を返す" }
}
*/
SideTelemetry summarize_side(std::span<const MoveRecord> records, SideResult result,
                             const FailureThresholds& thresholds) {
    SideTelemetry out;
    out.result = result;
    const std::size_t n = records.size();
    out.moves = static_cast<int>(n);
    if (n == 0) {
        return out;
    }

    double hand_sum = 0.0;
    int hand_count = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const MoveRecord& record = records[i];
        if (record.captured) {
            ++out.captures;
        }
        if (is_retained(record)) {
            ++out.retained_captures;
        }
        out.own_peak = std::max(out.own_peak, record.own_after);
        const int total = record.own_board + record.own_hand;
        if (total > 0) {
            hand_sum += static_cast<double>(record.own_hand) / total;
            ++hand_count;
        }
        if (is_hoarding_turn(record, thresholds)) {
            ++out.hoarding_moves;
        }
        if (record.own_after < record.own_before) {
            ++out.sacrifice_moves;
            // 犠牲の後2手番以内に、犠牲前の水準へ戻ったかを見る
            for (std::size_t j = i + 1; j < std::min(n, i + 3); ++j) {
                if (records[j].own_after >= record.own_before) {
                    ++out.sacrifice_recovered;
                    break;
                }
            }
        }
    }

    for (const CaptureRun& run : capture_runs(records)) {
        out.max_capture_chain = std::max(out.max_capture_chain, static_cast<int>(run.end - run.begin));
    }
    out.capture_retention = out.captures > 0 ? static_cast<double>(out.retained_captures) / out.captures : 0.0;
    out.sacrifice_recovery_rate =
        out.sacrifice_moves > 0 ? static_cast<double>(out.sacrifice_recovered) / out.sacrifice_moves : 0.0;
    out.hand_ratio_average = hand_count > 0 ? hand_sum / hand_count : 0.0;
    out.own_final = records.back().own_after;
    out.population_gain_per_100 =
        static_cast<double>(records.back().own_after - records.front().own_before) * 100.0 / static_cast<double>(n);
    out.ahead_at_end = population_delta(records.back()) > 0;
    out.lost_while_ahead = out.ahead_at_end && result == SideResult::Loss;
    return out;
}

/*
{
  "責務": { "replay_side": "開始局面と指し手の列を再生し、指定した側の手番ごとの記録を作る" },
  "処理": [
    "開始局面から指し手を順に適用し、各局面を保持する",
    "指定した側が手番の各局面について、捕獲の有無・個体数・応手後の状態を求める",
    "応手が無い最後の手番は自分の手の後の局面を使う"
  ],
  "引数": {
    "initial": "開始局面（変更しない）",
    "moves": "受理された指し手の列",
    "side": "記録する側"
  },
  "戻り値": { "records": "その側の手番ごとの記録（時系列順）" },
  "副作用": { "なし": "局面は複製して使う" },
  "エラー": { "なし": "指し手が不正な局面では合法性を検査しない（呼び出し側が受理済みの列を渡す）" }
}
*/
std::vector<MoveRecord> replay_side(const shogi::Position& initial, std::span<const shogi::Move> moves,
                                    shogi::Color side) {
    std::vector<shogi::Position> positions;
    positions.reserve(moves.size() + 1);
    positions.push_back(initial);
    for (const shogi::Move& move : moves) {
        positions.push_back(positions.back().after_move(move));
    }

    const alpha_beta::MaterialEvaluator material;
    std::vector<MoveRecord> records;
    for (std::size_t i = 0; i < moves.size(); ++i) {
        const shogi::Position& before = positions[i];
        if (before.side_to_move() != side) {
            continue;
        }
        // 応手の後の局面を使う。応手が無い時は自分の手の後の局面
        const std::size_t after_index = std::min(i + 2, positions.size() - 1);
        const shogi::Position& after = positions[after_index];

        const PopulationCount counted_before = count_population(before, side);
        const PopulationCount counted_after = count_population(after, side);
        MoveRecord record;
        record.own_before = counted_before.own_total;
        record.enemy_before = counted_before.enemy_total;
        record.own_after = counted_after.own_total;
        record.enemy_after = counted_after.enemy_total;
        record.own_hand = counted_after.own_hand;
        record.own_board = counted_after.own_board;
        record.captured = is_capture(before, moves[i], side);
        record.king_in_danger = shogi::is_in_check(after, side);
        // MaterialEvaluator は手番側の視点なので、自軍の視点へ直す
        const int value = material.evaluate(after);
        record.material_delta = after.side_to_move() == side ? value : -value;
        records.push_back(record);
    }
    return records;
}

} // namespace kadoka::amoeba
