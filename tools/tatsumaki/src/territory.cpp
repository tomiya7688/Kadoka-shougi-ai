#include "kadoka/tatsumaki/territory.hpp"

#include <algorithm>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::tatsumaki {

/*
{
  "責務": { "to_string": "Territory State を保存用の固定名にする" },
  "引数": { "state": "Territory State" },
  "戻り値": { "name": "固定名" }
}
*/
std::string_view to_string(TerritoryState state) {
    switch (state) {
    case TerritoryState::Core:
        return "core";
    case TerritoryState::Branch:
        return "branch";
    case TerritoryState::Counter:
        return "counter";
    case TerritoryState::Broken:
        return "broken";
    case TerritoryState::Recoverable:
        return "recoverable";
    case TerritoryState::Descendant:
        return "descendant";
    case TerritoryState::Outside:
        return "outside";
    }
    return "unknown";
}

/*
{
  "責務": { "to_string": "学習データの bucket を保存用の固定名にする" },
  "引数": { "bucket": "学習データの bucket" },
  "戻り値": { "name": "固定名" }
}
*/
std::string_view to_string(DatasetBucket bucket) {
    switch (bucket) {
    case DatasetBucket::Core:
        return "core";
    case DatasetBucket::Branch:
        return "branch";
    case DatasetBucket::Counter:
        return "counter";
    case DatasetBucket::Broken:
        return "broken";
    case DatasetBucket::Recovery:
        return "recovery";
    case DatasetBucket::Descendant:
        return "descendant";
    case DatasetBucket::OutsideControl:
        return "outside_control";
    }
    return "unknown";
}

/*
{
  "責務": { "default_kamaitachi_anchors": "かまいたち形状の既定 anchor（先後各4駒の初期位置）を返す" },
  "戻り値": { "model": "既定の親和度モデル" },
  "補足": ["#337 の暫定値。先手は銀 3i・7i・飛 2h・角 8h、後手は点対称の位置を使う"]
}
*/
AffinityModel default_kamaitachi_anchors() {
    // #337 暫定: かまいたちの形状 anchor は本文の定義が未確定のため、初期配置の代表駒を使う。
    AffinityModel model;
    model.anchors = {
        {Color::Black, PieceType::Silver, Square{3, 9}, 1}, {Color::Black, PieceType::Silver, Square{7, 9}, 1},
        {Color::Black, PieceType::Rook, Square{2, 8}, 1},   {Color::Black, PieceType::Bishop, Square{8, 8}, 1},
        {Color::White, PieceType::Silver, Square{7, 1}, 1}, {Color::White, PieceType::Silver, Square{3, 1}, 1},
        {Color::White, PieceType::Rook, Square{8, 2}, 1},   {Color::White, PieceType::Bishop, Square{2, 2}, 1},
    };
    return model;
}

/*
{
  "責務": { "default_mixture": "Issue #337 の例の混合比を返す" },
  "戻り値": { "shares": "核20・枝20・対策20・逸脱15・子孫15・領域外10。復帰は0" },
  "補足": ["#337 の例の混合比。自動調整は未実装"]
}
*/
std::vector<MixtureShare> default_mixture() {
    // #337 暫定: 混合比の例（20/20/20/15/15/10）。自動調整の対象のため、呼び出し側で差し替えられる。
    return {
        {DatasetBucket::Core, 20},           {DatasetBucket::Branch, 20},  {DatasetBucket::Counter, 20},
        {DatasetBucket::Broken, 15},         {DatasetBucket::Recovery, 0}, {DatasetBucket::Descendant, 15},
        {DatasetBucket::OutsideControl, 10},
    };
}

/*
{
  "責務": { "validate_thresholds": "親和度の区切りが 0〜1 で outside <= branch <= core を満たすかを確かめる" },
  "引数": { "thresholds": "確かめる区切り" },
  "エラー": { "std::invalid_argument": "範囲外、または大小関係が逆" }
}
*/
void validate_thresholds(const TerritoryThresholds& thresholds) {
    const bool in_range = thresholds.outside >= 0.0 && thresholds.core <= 1.0;
    const bool ordered = thresholds.outside <= thresholds.branch && thresholds.branch <= thresholds.core;
    if (!in_range || !ordered) {
        throw std::invalid_argument("tatsumaki territory thresholds must satisfy 0 <= outside <= branch <= core <= 1");
    }
}

/*
{
  "責務": { "kamaitachi_affinity": "局面の anchor のうち side 側の一致率（重み付き）を親和度 K として返す" },
  "引数": { "position": "判定する局面", "side": "親和度を求める側", "model": "anchor の集合" },
  "戻り値": { "affinity": "0 以上 1 以下の親和度" },
  "エラー": { "std::invalid_argument": "anchor の重みの合計が 0 以下、または重みが負" }
}
*/
double kamaitachi_affinity(const Position& position, Color side, const AffinityModel& model) {
    int all_weights = 0;
    for (const Anchor& anchor : model.anchors) {
        if (anchor.weight < 0) {
            throw std::invalid_argument("tatsumaki anchor weight must not be negative");
        }
        all_weights += anchor.weight;
    }
    if (all_weights <= 0) {
        throw std::invalid_argument("tatsumaki anchor weights must sum to a positive value");
    }
    // 側の anchor だけを分母にする。相手側の anchor は親和度に入れない。
    int total = 0;
    int matched = 0;
    for (const Anchor& anchor : model.anchors) {
        if (anchor.color != side) {
            continue;
        }
        total += anchor.weight;
        const Piece& piece = position.at(anchor.square);
        if (piece.type == anchor.piece && piece.color == side) {
            matched += anchor.weight;
        }
    }
    // #337 暫定: 側に anchor が無い場合は親和度 0（形状の判定の対象が無い）として扱う。
    if (total <= 0) {
        return 0.0;
    }
    return static_cast<double>(matched) / static_cast<double>(total);
}

/*
{
  "責務": { "canonical_distance": "side 側の anchor のうち一致しなかった数を返す" },
  "引数": { "position": "判定する局面", "side": "判定する側", "model": "anchor の集合" },
  "戻り値": { "distance": "一致しなかった anchor の数" }
}
*/
std::size_t canonical_distance(const Position& position, Color side, const AffinityModel& model) {
    std::size_t distance = 0;
    for (const Anchor& anchor : model.anchors) {
        if (anchor.color != side) {
            continue;
        }
        const Piece& piece = position.at(anchor.square);
        if (!(piece.type == anchor.piece && piece.color == side)) {
            ++distance;
        }
    }
    return distance;
}

/*
{
  "責務": { "classify_territory": "履歴と現在局面から、side 側の Territory State と判定の根拠を求める" },
  "引数": {
    "history": "初期局面から現在局面までの履歴。末尾が現在局面",
    "side": "判定する側",
    "model": "anchor の集合",
    "thresholds": "区切り"
  },
  "戻り値": { "trace": "状態と判定の根拠" },
  "エラー": { "std::invalid_argument": "履歴が空、または区切りが不正" }
}
*/
TerritoryTrace classify_territory(std::span<const Position> history, Color side, const AffinityModel& model,
                                  const TerritoryThresholds& thresholds) {
    if (history.empty()) {
        throw std::invalid_argument("tatsumaki territory history must not be empty");
    }
    validate_thresholds(thresholds);
    const std::size_t current = history.size() - 1;

    TerritoryTrace trace;
    trace.affinity = kamaitachi_affinity(history[current], side, model);
    trace.canonical_distance = canonical_distance(history[current], side, model);

    // 履歴の各局面の親和度を一度だけ求め、領域内に居た履歴と最初の逸脱を取り出す。
    bool was_inside = false;
    for (std::size_t index = 0; index < history.size(); ++index) {
        const double affinity = kamaitachi_affinity(history[index], side, model);
        if (affinity >= thresholds.branch) {
            was_inside = true;
        } else if (was_inside && !trace.deviation_ply) {
            trace.deviation_ply = index;
        }
    }
    trace.ever_in_territory = was_inside;

    if (trace.affinity >= thresholds.core) {
        trace.state = TerritoryState::Core;
    } else if (trace.affinity >= thresholds.branch) {
        trace.state = TerritoryState::Branch;
    } else if (!trace.ever_in_territory) {
        trace.state = TerritoryState::Outside;
    } else if (current >= thresholds.descendant_ply) {
        trace.state = TerritoryState::Descendant;
        trace.descendant = true;
    } else if (trace.affinity >= thresholds.outside) {
        trace.state = TerritoryState::Recoverable;
    } else {
        trace.state = TerritoryState::Broken;
    }
    return trace;
}

/*
{
  "責務": { "make_provenance": "判定結果から学習データの出自を作る" },
  "処理": [
    "state・親和度・距離・逸脱の手数と種類・子孫の有無を写す",
    "recovery_attempt は RECOVERABLE か BROKEN の時に true",
    "anti_kamaitachi_flag は対策の判定が無いため false のまま（#337 の対策棋譜の取り込みで設定する）"
  ],
  "引数": { "trace": "Territory の判定結果", "branch_id": "枝の ID", "opponent_family": "相手の系統" },
  "戻り値": { "provenance": "出自" }
}
*/
Provenance make_provenance(const TerritoryTrace& trace, std::string branch_id, std::string opponent_family) {
    Provenance provenance;
    provenance.territory_state = std::string(to_string(trace.state));
    provenance.canonical_distance = trace.canonical_distance;
    provenance.kamaitachi_affinity = trace.affinity;
    provenance.branch_id = std::move(branch_id);
    provenance.opponent_family = std::move(opponent_family);
    if (trace.deviation_ply) {
        provenance.deviation_ply = static_cast<long long>(*trace.deviation_ply);
        provenance.deviation_type = "opponent_break";
    }
    provenance.anti_kamaitachi_flag = false; // #337 暫定: 対策棋譜の取り込みは未実装
    provenance.recovery_attempt = trace.state == TerritoryState::Recoverable || trace.state == TerritoryState::Broken;
    provenance.descendant_flag = trace.descendant;
    return provenance;
}

/*
{
  "責務": { "bucket_of": "Territory State を学習データの bucket へ写す" },
  "引数": { "state": "Territory State" },
  "戻り値": { "bucket": "対応する bucket" }
}
*/
DatasetBucket bucket_of(TerritoryState state) {
    switch (state) {
    case TerritoryState::Core:
        return DatasetBucket::Core;
    case TerritoryState::Branch:
        return DatasetBucket::Branch;
    case TerritoryState::Counter:
        return DatasetBucket::Counter;
    case TerritoryState::Broken:
        return DatasetBucket::Broken;
    case TerritoryState::Recoverable:
        return DatasetBucket::Recovery;
    case TerritoryState::Descendant:
        return DatasetBucket::Descendant;
    case TerritoryState::Outside:
        return DatasetBucket::OutsideControl;
    }
    return DatasetBucket::OutsideControl;
}

/*
{
  "責務": { "allocate_mixture": "混合比に従って総数を bucket ごとの件数へ割り振る（最大剰余法）" },
  "処理": [
    "百分率の範囲と合計 100 を確かめる",
    "total * percent / 100 の床を取り、残りを剰余の大きい順に 1 件ずつ配る（同順は先頭）"
  ],
  "引数": { "shares": "混合比", "total": "総件数" },
  "戻り値": { "counts": "shares と同じ順の件数。合計は total" },
  "エラー": { "std::invalid_argument": "百分率が負、または合計が 100 でない" }
}
*/
std::vector<std::size_t> allocate_mixture(const std::vector<MixtureShare>& shares, std::size_t total) {
    long long percent_sum = 0;
    for (const MixtureShare& share : shares) {
        if (share.percent < 0) {
            throw std::invalid_argument("tatsumaki mixture percent must not be negative");
        }
        percent_sum += share.percent;
    }
    if (percent_sum != 100) {
        throw std::invalid_argument("tatsumaki mixture percents must sum to 100");
    }

    std::vector<std::size_t> counts(shares.size(), 0);
    std::vector<std::size_t> remainders(shares.size(), 0);
    std::size_t assigned = 0;
    for (std::size_t index = 0; index < shares.size(); ++index) {
        const std::size_t weighted = total * static_cast<std::size_t>(shares[index].percent);
        counts[index] = weighted / 100;
        remainders[index] = weighted % 100;
        assigned += counts[index];
    }
    // 余りは剰余の大きい順に配る。同じ剰余は先頭の bucket を優先する（決定的）。
    std::vector<std::size_t> order(shares.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t lhs, std::size_t rhs) { return remainders[lhs] > remainders[rhs]; });
    for (std::size_t rank = 0; assigned < total && rank < order.size(); ++rank) {
        ++counts[order[rank]];
        ++assigned;
    }
    return counts;
}

} // namespace kadoka::shogi::tatsumaki
