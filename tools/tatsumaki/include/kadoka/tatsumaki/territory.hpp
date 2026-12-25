#pragma once

// たつまき（Issue #337）のかまいたち Territory の状態・親和度・出自・学習の混合比を定義する。
// 手順の一致ではなく、局面の形状（anchor の駒の位置）と履歴から判定する。

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::tatsumaki {

// Issue #337 の Territory State。COUNTER は対策棋譜のデータが無いため、現行の分類では返さない。
enum class TerritoryState : std::uint8_t {
    Core,
    Branch,
    Counter,
    Broken,
    Recoverable,
    Descendant,
    Outside,
};

// Issue #337 の学習データの bucket（CORE 〜 OUTSIDE_CONTROL）。
enum class DatasetBucket : std::uint8_t {
    Core,
    Branch,
    Counter,
    Broken,
    Recovery,
    Descendant,
    OutsideControl,
};

/*
{
  "責務": { "to_string": "Territory State を保存用の固定名にする" },
  "引数": { "state": "Territory State" },
  "戻り値": { "name": "固定名（core・branch など）" }
}
*/
[[nodiscard]] std::string_view to_string(TerritoryState state);

/*
{
  "責務": { "to_string": "学習データの bucket を保存用の固定名にする" },
  "引数": { "bucket": "学習データの bucket" },
  "戻り値": { "name": "固定名（core・branch・counter・broken・recovery・descendant・outside_control）" }
}
*/
[[nodiscard]] std::string_view to_string(DatasetBucket bucket);

/*
{
  "責務": { "Anchor": "かまいたちの形状を表す1つの駒の位置（先後・駒種・升・重み）を保持する" },
  "フィールド": {
    "color": "anchor を持つ側",
    "piece": "期待する駒種（成駒は含めない）",
    "square": "期待する升（筋1〜9・段1〜9）",
    "weight": "一致時に加算する重み（0 以上）"
  },
  "補足": ["既定の anchor は #337 の暫定値。形状の定義が確定するまで差し替え可能にする"]
}
*/
struct Anchor {
    Color color{Color::Black};
    PieceType piece{PieceType::None};
    Square square{};
    int weight{1};
};

/*
{
  "責務": { "AffinityModel": "かまいたちの形状 anchor の集合から親和度 K(position) を求める設定を保持する" },
  "フィールド": { "anchors": "形状の anchor。重みの合計が 0 より大きいこと" },
  "補足": ["学習型の親和度モデルは #337 の完了条件（affinity model）の範囲外。現行は手で定義した anchor の一致率"]
}
*/
struct AffinityModel {
    std::vector<Anchor> anchors{};
};

/*
{
  "責務": { "TerritoryThresholds": "親和度の区切りと、子孫判定に使う手数を保持する" },
  "フィールド": {
    "core": "CORE とみなす親和度の下限（既定 1.0）",
    "branch": "BRANCH とみなす親和度の下限（既定 0.75）",
    "outside": "RECOVERABLE とみなす親和度の下限（既定 0.5）。これ未満で一度でも領域にあったら BROKEN",
    "descendant_ply": "かまいたち由来の子孫とみなす手数の下限（既定 60、#337 暫定）"
  },
  "補足": ["0 以上 1 以下で、outside <= branch <= core であること（検証は validate_thresholds が行う）"]
}
*/
struct TerritoryThresholds {
    double core{1.0};
    double branch{0.75};
    double outside{0.5};
    std::size_t descendant_ply{60};
};

/*
{
  "責務": { "TerritoryTrace": "現在局面の Territory State と、判定の根拠（親和度・逸脱の手数・子孫の有無）を保持する" },
  "フィールド": {
    "state": "判定した Territory State",
    "affinity": "現在局面の親和度 K（0 以上 1 以下）",
    "canonical_distance": "一致しなかった anchor の数（0 なら形状が完全一致）",
    "ever_in_territory": "履歴の中に BRANCH 以上の親和度の局面が一度でもあったか",
    "deviation_ply": "領域から外れた最初の履歴の添字。無ければ空",
    "descendant": "かまいたち由来の子孫として扱うか"
  }
}
*/
struct TerritoryTrace {
    TerritoryState state{TerritoryState::Outside};
    double affinity{0.0};
    std::size_t canonical_distance{0};
    bool ever_in_territory{false};
    std::optional<std::size_t> deviation_ply{};
    bool descendant{false};
};

/*
{
  "責務": { "Provenance": "学習データ1件の出自（Issue #337 の data provenance）を保持する" },
  "フィールド": {
    "opening_family": "戦法の名前（現行は kamaitachi 固定）",
    "territory_state": "Territory State の固定名",
    "canonical_distance": "形状の一致しなかった anchor の数",
    "kamaitachi_affinity": "親和度 K",
    "branch_id": "枝の ID。未割当は unassigned",
    "deviation_ply": "逸脱の手数（添字）。無ければ -1",
    "deviation_type": "none または opponent_break",
    "opponent_family": "相手の系統（未取得は unknown）",
    "anti_kamaitachi_flag": "対策の局面か",
    "recovery_attempt": "復帰を試みた局面か",
    "descendant_flag": "かまいたち由来の子孫か"
  }
}
*/
struct Provenance {
    std::string opening_family{"kamaitachi"};
    std::string territory_state{};
    std::size_t canonical_distance{0};
    double kamaitachi_affinity{0.0};
    std::string branch_id{"unassigned"};
    long long deviation_ply{-1};
    std::string deviation_type{"none"};
    std::string opponent_family{"unknown"};
    bool anti_kamaitachi_flag{false};
    bool recovery_attempt{false};
    bool descendant_flag{false};
};

/*
{
  "責務": { "MixtureShare": "学習データの bucket1 つの混合比（百分率）を保持する" },
  "フィールド": { "bucket": "bucket", "percent": "混合比（0 以上 100 以下の整数）" }
}
*/
struct MixtureShare {
    DatasetBucket bucket{DatasetBucket::Core};
    int percent{0};
};

/*
{
  "責務": { "default_kamaitachi_anchors": "かまいたち形状の既定 anchor（先後各4駒の初期位置）を返す" },
  "処理": ["先手の銀 3i・7i、飛 2h、角 8h と、後手の対応する駒を anchor にする"],
  "戻り値": { "model": "既定の親和度モデル" },
  "補足": ["#337 の暫定値。形状の定義が確定したら差し替える"]
}
*/
[[nodiscard]] AffinityModel default_kamaitachi_anchors();

/*
{
  "責務": { "default_mixture": "Issue #337 の例の混合比（核20・枝20・対策20・逸脱15・子孫15・領域外10）を返す" },
  "戻り値": { "shares": "bucket ごとの混合比。合計は 100 で、復帰 bucket は 0（#337 の例に無いため）" },
  "補足": ["自動調整は未実装（#337 の完了条件の範囲外として報告する）"]
}
*/
[[nodiscard]] std::vector<MixtureShare> default_mixture();

/*
{
  "責務": { "validate_thresholds": "親和度の区切りが 0〜1 で outside <= branch <= core を満たすかを確かめる" },
  "引数": { "thresholds": "確かめる区切り" },
  "エラー": { "std::invalid_argument": "範囲外、または大小関係が逆" }
}
*/
void validate_thresholds(const TerritoryThresholds& thresholds);

/*
{
  "責務": { "kamaitachi_affinity": "局面の anchor のうち side 側の一致率（重み付き）を親和度 K として返す" },
  "処理": [
    "side 側の anchor ごとに、升の駒が side 側の同じ駒種か比べる",
    "一致した anchor の重みを、side 側の anchor の重みの合計で割る（側に anchor が無ければ 0）"
  ],
  "引数": {
    "position": "判定する局面",
    "side": "親和度を求める側（手番とは無関係）",
    "model": "anchor の集合"
  },
  "戻り値": { "affinity": "0 以上 1 以下の親和度" },
  "副作用": { "なし": "局面は変更しない" },
  "エラー": { "std::invalid_argument": "anchor の重みの合計が 0 以下、または重みが負" }
}
*/
[[nodiscard]] double kamaitachi_affinity(const Position& position, Color side, const AffinityModel& model);

/*
{
  "責務": { "canonical_distance": "side 側の anchor のうち一致しなかった数を返す" },
  "引数": { "position": "判定する局面", "side": "判定する側", "model": "anchor の集合" },
  "戻り値": { "distance": "一致しなかった anchor の数" }
}
*/
[[nodiscard]] std::size_t canonical_distance(const Position& position, Color side, const AffinityModel& model);

/*
{
  "責務": { "classify_territory": "履歴と現在局面から、side 側の Territory State と判定の根拠を求める" },
  "処理": [
    "現在局面の親和度 K を求める。K が core 以上なら CORE、branch 以上なら BRANCH",
    "履歴に branch 以上の局面が無ければ OUTSIDE",
    "履歴の手数が descendant_ply 以上なら DESCENDANT（子孫の扱い）",
    "K が outside 以上なら RECOVERABLE、未満なら BROKEN",
    "逸脱の手数は、branch 以上から branch 未満へ初めて落ちた履歴の添字"
  ],
  "引数": {
    "history": "初期局面から現在局面までの履歴。末尾が現在局面。空なら例外",
    "side": "判定する側（通常は手番）",
    "model": "anchor の集合",
    "thresholds": "区切り"
  },
  "戻り値": { "trace": "状態と判定の根拠" },
  "副作用": { "なし": "履歴は変更しない" },
  "エラー": { "std::invalid_argument": "履歴が空、または区切りが不正" }
}
*/
[[nodiscard]] TerritoryTrace classify_territory(std::span<const Position> history, Color side,
                                                const AffinityModel& model, const TerritoryThresholds& thresholds);

/*
{
  "責務": { "make_provenance": "判定結果から学習データの出自を作る" },
  "処理": [
    "state・親和度・距離・逸脱の手数と種類・子孫の有無を写す",
    "anti_kamaitachi_flag は対策の判定結果（現行は false 固定）、recovery_attempt は RECOVERABLE か BROKEN の時に true"
  ],
  "引数": { "trace": "Territory の判定結果", "branch_id": "枝の ID（未割当なら unassigned）", "opponent_family": "相手の系統" },
  "戻り値": { "provenance": "出自" }
}
*/
[[nodiscard]] Provenance make_provenance(const TerritoryTrace& trace, std::string branch_id = "unassigned",
                                         std::string opponent_family = "unknown");

/*
{
  "責務": { "bucket_of": "Territory State を学習データの bucket へ写す" },
  "引数": { "state": "Territory State" },
  "戻り値": { "bucket": "対応する bucket（COUNTER は Counter、RECOVERABLE は Recovery）" }
}
*/
[[nodiscard]] DatasetBucket bucket_of(TerritoryState state);

/*
{
  "責務": { "allocate_mixture": "混合比に従って総数を bucket ごとの件数へ割り振る（最大剰余法）" },
  "処理": [
    "百分率の合計が 100 か確かめる",
    "total * percent / 100 の床を取り、残りを剰余の大きい順に 1 件ずつ配る（同順は先頭）"
  ],
  "引数": { "shares": "混合比", "total": "総件数" },
  "戻り値": { "counts": "shares と同じ順の件数。合計は total" },
  "エラー": { "std::invalid_argument": "百分率が負、または合計が 100 でない" }
}
*/
[[nodiscard]] std::vector<std::size_t> allocate_mixture(const std::vector<MixtureShare>& shares, std::size_t total);

} // namespace kadoka::shogi::tatsumaki
