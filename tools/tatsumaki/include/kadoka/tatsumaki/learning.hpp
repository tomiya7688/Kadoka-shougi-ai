#pragma once

// たつまき（Issue #337）の学習データの生成・混合比の選択・親和度モデルの学習を定義する。
// 対局の履歴から Territory の判定つきの局面を作り、bucket ごとの混合比で選ぶ。
// 学習データは生成棋譜を絶対正解とせず、出自（Provenance）を必ず残す。

#include "kadoka/position.hpp"
#include "kadoka/tatsumaki/branch_policy.hpp"
#include "kadoka/tatsumaki/territory.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi::tatsumaki {

/*
{
  "責務": { "GameRecord": "学習に使う対局1局の履歴と出自の情報（枝の ID・相手の系統）を保持する" },
  "フィールド": {
    "branch_id": "枝の ID。未割当は unassigned",
    "opponent_family": "相手の系統。未取得は unknown",
    "history": "初期局面から終局の局面までの列（先頭が初期局面。途中で開始局面が変わる場合は別の対局とする）"
  }
}
*/
struct GameRecord {
    std::string branch_id{"unassigned"};
    std::string opponent_family{"unknown"};
    std::vector<Position> history{};
};

/*
{
  "責務": { "TrainingSample": "学習データ1件（局面・手数・Territory State・bucket・出自）を保持する" },
  "フィールド": {
    "position": "局面",
    "side": "判定した側",
    "ply": "対局履歴の添字（0 が初期局面）",
    "state": "Territory State",
    "bucket": "学習データの bucket（DESCENDANT は Descendant、RECOVERABLE は Recovery）",
    "provenance": "出自"
  }
}
*/
struct TrainingSample {
    Position position{};
    Color side{Color::Black};
    std::size_t ply{0};
    TerritoryState state{TerritoryState::Outside};
    DatasetBucket bucket{DatasetBucket::OutsideControl};
    Provenance provenance{};
};

/*
{
  "責務": { "AffinityFitOptions": "親和度モデルの学習で anchor を選ぶ条件を保持する" },
  "フィールド": {
    "min_gap": "CORE での出現率と OUTSIDE・BROKEN での出現率の差の下限（0 以上 1 以下、既定 0.5）",
    "min_positive_rate": "CORE での出現率の下限（0 以上 1 以下、既定 0.5）",
    "max_anchors": "採用する anchor の上限（1 以上、既定 8）"
  },
  "補足": ["既定値は #337 の暫定値。学習データの量で調整する"]
}
*/
struct AffinityFitOptions {
    double min_gap{0.5};           // #337 暫定
    double min_positive_rate{0.5}; // #337 暫定
    std::size_t max_anchors{8};    // #337 暫定
};

/*
{
  "責務": { "MixtureSelection": "混合比で選んだ学習データと、bucket ごとの要求数・不足数を保持する" },
  "フィールド": {
    "samples": "選んだ学習データ（bucket の順に並ぶ）",
    "requested": "混合比から求めた bucket ごとの要求件数（混合比と同じ順）",
    "shortfall": "データ不足で満たせなかった件数（混合比と同じ順。0 なら満たした）"
  },
  "補足": ["不足は埋め合わせず報告する。対策棋譜が無い時の COUNTER の不足などを隠さないため"]
}
*/
struct MixtureSelection {
    std::vector<TrainingSample> samples{};
    std::vector<std::size_t> requested{};
    std::vector<std::size_t> shortfall{};
};

/*
{
  "責務": { "AffinityCalibration": "CORE の局面と OUTSIDE・BROKEN の局面の親和度の平均を保持する（校正の確認用）" },
  "フィールド": {
    "positive_mean": "CORE の局面の親和度の平均（0 件なら 0）",
    "negative_mean": "OUTSIDE・BROKEN の局面の親和度の平均（0 件なら 0）",
    "positives": "CORE の件数",
    "negatives": "OUTSIDE・BROKEN の件数"
  }
}
*/
struct AffinityCalibration {
    double positive_mean{0.0};
    double negative_mean{0.0};
    std::size_t positives{0};
    std::size_t negatives{0};
};

/*
{
  "責務": { "label_game": "1 局の各局面に Territory の判定と出自を付けて学習データにする（逸脱・崩れ形・子孫を含む）" },
  "処理": [
    "履歴の各添字について、初期局面から その局面までの履歴で classify_territory を呼ぶ",
    "判定の出自（逸脱の手数・復帰・子孫の有無）を make_provenance で作る",
    "bucket は bucket_of（状態から写す）で決める"
  ],
  "引数": {
    "game": "対局の履歴と出自",
    "side": "判定する側",
    "model": "anchor の集合",
    "thresholds": "Territory の区切り"
  },
  "戻り値": { "samples": "履歴の添字の順の学習データ" },
  "副作用": { "なし": "対局は変更しない" },
  "エラー": { "std::invalid_argument": "履歴が空、または区切りが不正" }
}
*/
[[nodiscard]] std::vector<TrainingSample> label_game(const GameRecord& game, Color side, const AffinityModel& model,
                                                     const TerritoryThresholds& thresholds);

/*
{
  "責務": { "build_dataset": "複数の対局を label_game で学習データにして連結する" },
  "引数": { "games": "対局の列", "side": "判定する側", "model": "anchor の集合", "thresholds": "区切り" },
  "戻り値": { "samples": "対局の順に連結した学習データ" },
  "エラー": { "std::invalid_argument": "label_game と同じ" }
}
*/
[[nodiscard]] std::vector<TrainingSample> build_dataset(const std::vector<GameRecord>& games, Color side,
                                                        const AffinityModel& model,
                                                        const TerritoryThresholds& thresholds);

/*
{
  "責務": { "count_by_bucket": "学習データを bucket ごとに数える（DatasetBucket の列挙順）" },
  "引数": { "samples": "学習データ" },
  "戻り値": { "counts": "Core・Branch・Counter・Broken・Recovery・Descendant・OutsideControl の件数" }
}
*/
[[nodiscard]] std::array<std::size_t, 7> count_by_bucket(const std::vector<TrainingSample>& samples);

/*
{
  "責務": { "select_mixture": "混合比に従って bucket ごとに学習データを選ぶ（入力の先頭から順に取る）" },
  "処理": [
    "allocate_mixture で bucket ごとの要求件数を求める",
    "bucket が同じ混合比が2つあれば拒否する",
    "各 bucket について入力の順に要求件数まで取り、取れなかった分を shortfall に入れる"
  ],
  "引数": {
    "samples": "学習データ",
    "shares": "混合比（bucket と百分率）",
    "total": "総件数"
  },
  "戻り値": { "selection": "選んだ学習データと要求・不足の件数" },
  "副作用": { "なし": "入力は変更しない" },
  "エラー": { "std::invalid_argument": "混合比が不正（allocate_mixture と同じ）、または bucket が重複" }
}
*/
[[nodiscard]] MixtureSelection select_mixture(const std::vector<TrainingSample>& samples,
                                              const std::vector<MixtureShare>& shares, std::size_t total);

/*
{
  "責務": { "fit_affinity_model": "CORE の局面と OUTSIDE・BROKEN の局面の出現率の差から、側の形状 anchor を学習する" },
  "処理": [
    "CORE の局面を正例、OUTSIDE と BROKEN の局面を負例にする",
    "側の成らない駒（歩〜飛）の（駒種・升）ごとに、正例と負例の出現率を数える",
    "正例の出現率が min_positive_rate 以上で、差が min_gap 以上のものを選ぶ",
    "差の大きい順（同順は駒種と升の順）に max_anchors 件まで、重み 1 の anchor にする"
  ],
  "引数": {
    "samples": "学習データ",
    "side": "anchor を学習する側",
    "options": "学習の条件"
  },
  "戻り値": { "model": "学習した親和度モデル" },
  "副作用": { "なし": "入力は変更しない" },
  "エラー": { "std::invalid_argument": "正例か負例が無い、条件が範囲外、または条件を満たす anchor が無い" },
  "補足": ["学習データは生成棋譜を含むため、結果は採用前に検証データで確かめる（#337）"]
}
*/
[[nodiscard]] AffinityModel fit_affinity_model(const std::vector<TrainingSample>& samples, Color side,
                                               const AffinityFitOptions& options = {});

/*
{
  "責務": { "calibrate_affinity": "CORE と OUTSIDE・BROKEN の局面の親和度の平均を求める（校正の確認用）" },
  "引数": { "samples": "学習データ", "side": "判定する側", "model": "親和度モデル" },
  "戻り値": { "calibration": "平均と件数" },
  "エラー": { "std::invalid_argument": "anchor が側に無い（kamaitachi_affinity と同じ）" }
}
*/
[[nodiscard]] AffinityCalibration calibrate_affinity(const std::vector<TrainingSample>& samples, Color side,
                                                     const AffinityModel& model);

/*
{
  "責務": { "DecidedGame": "分岐方策の学習に使う対局と勝者を保持する" },
  "フィールド": { "record": "対局の履歴と出自", "winner": "勝者。引分・未決着なら空（学習に使わない）" }
}
*/
struct DecidedGame {
    GameRecord record{};
    std::optional<Color> winner{};
};

/*
{
  "責務": { "fit_branch_policy": "逸脱・崩れ形・復帰・子孫の局面の指し手を、勝敗つきで方策へ学習する" },
  "処理": [
    "勝者の無い対局は飛ばす",
    "label_game で判定し、逸脱の後（deviation_ply が 0 以上）で side の手番の局面を取る",
    "次の局面になる合法手を求め、局面の識別子と指し手へ勝敗を足す"
  ],
  "引数": {
    "games": "対局の列",
    "side": "学習する側",
    "model": "anchor の集合",
    "thresholds": "区切り",
    "policy": "学習を足し込む方策（旧世代から続けて学習できる）"
  },
  "戻り値": { "added": "足した指し手の数" },
  "副作用": { "policy": "勝敗の数が増える" },
  "エラー": { "std::invalid_argument": "履歴が空・区切りが不正・連続する局面が合法手で繋がらない" }
}
*/
std::size_t fit_branch_policy(const std::vector<DecidedGame>& games, Color side, const AffinityModel& model,
                              const TerritoryThresholds& thresholds, BranchPolicy& policy);

} // namespace kadoka::shogi::tatsumaki
