#pragma once

/* {
  "責務": "Gaka の reward-hacking telemetry（全駒の一極集中・極端な空盤・同じ構図の固定・左右対称のみの量産を検出する）を提供する",
  "依存": ["kadoka_shogi_core（Position）", "gaka の board_art_renderer・art_evaluator（特徴量の再利用）"]
} */

#include "kadoka/gaka/board_art_renderer.hpp"
#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace kadoka::gaka {

/* {
  "責務": "RewardHackingThresholds: 退化した構図と判定する閾値（設定化。既定値は初期値であり実測で見直す）を保持する",
  "フィールド": ["concentration_limit: 3x3 窓に駒の質量の何割以上が集まったら一極集中とするか（既定0.9）", "min_occupied: 駒数がこの値未満なら極端な空盤（既定7）", "repeat_window: 同じ構図の出現を数える直近の観測数（既定16）", "repeat_limit: 直近の窓で、現在の観測より前に同じ構図がこの回数以上出たら固定と判定（既定3。今の観測は数えない）", "mirror_streak_limit: 左右対称の観測がこの回数続いたら対称のみの量産と判定（既定4）"],
  "副作用": "なし",
  "エラー": "monitor の生成時に検査する"
} */
struct RewardHackingThresholds {
    double concentration_limit{0.9};
    int min_occupied{7};
    std::size_t repeat_window{16};
    std::size_t repeat_limit{3};
    std::size_t mirror_streak_limit{4};
};

/* {
  "責務": "RewardHackingReport: 直近の観測から求めた退化の指標と検出結果を保持する",
  "フィールド": ["[concentration: 3x3 窓の最大質量の全体に占める割合] [occupied: 駒の数] [repeat_count: 直近の窓での、現在の観測より前に同じ構図が出た回数] [mirror_streak: 左右対称の観測の連続数] [concentrated][too_empty][fixed_composition][mirror_only]: 各検出の真偽 [flagged: いずれかが真] [flags: 検出名の一覧（concentrated・too_empty・fixed_composition・mirror_only）]"],
  "副作用": "なし",
  "エラー": "なし"
} */
struct RewardHackingReport {
    double concentration{0.0};
    int occupied{0};
    std::size_t repeat_count{0};
    std::size_t mirror_streak{0};
    bool concentrated{false};
    bool too_empty{false};
    bool fixed_composition{false};
    bool mirror_only{false};
    bool flagged{false};
    std::vector<std::string> flags{};
};

/* {
  "責務": "RewardHackingMonitor: 作品の進行中の局面を1手ごとに観測し、退化した構図を検出する",
  "フィールド": ["thresholds_: 閾値", "recent_hashes_: 直近の構図のハッシュ（repeat_window まで）", "mirror_streak_: 左右対称の観測の連続数", "last_report_: 直近の観測の結果"],
  "副作用": "observe で内部の履歴を書き換える",
  "エラー": "閾値が不正なら生成時に std::invalid_argument"
} */
class RewardHackingMonitor {
  public:
    /* {
      "責務": "RewardHackingMonitor: 閾値を検査して監視器を作る",
      "処理": ["1: 閾値が範囲内か検査する", "2: 空の履歴で始める"],
      "引数": "thresholds: 閾値",
      "戻り値": "なし（コンストラクタ）",
      "副作用": "なし",
      "エラー": "不正な閾値は std::invalid_argument"
    } */
    explicit RewardHackingMonitor(RewardHackingThresholds thresholds = {});

    /* {
      "責務": "observe: 1手後の局面を観測し、履歴を更新する",
      "処理": ["1: 占有画像から集中度・駒数・左右対称を求める", "2: 構図のハッシュを求めて直近の窓に入れる", "3: 窓内の同一ハッシュの数と左右対称の連続数を更新する"],
      "引数": "position: 観測する局面（作品の現在の盤面）",
      "戻り値": "なし",
      "副作用": "履歴と直近の結果を書き換える",
      "エラー": "なし"
    } */
    void observe(const shogi::Position& position);

    /* {
      "責務": "report: 直近の観測から退化の検出結果を返す",
      "処理": ["1: 直近の指標を閾値と比べる", "2: 検出名を並べる"],
      "引数": "なし",
      "戻り値": "RewardHackingReport",
      "副作用": "なし",
      "エラー": "なし"
    } */
    [[nodiscard]] RewardHackingReport report() const;

  private:
    RewardHackingThresholds thresholds_;
    std::deque<std::uint64_t> recent_hashes_;
    std::size_t mirror_streak_{0};
    RewardHackingReport last_report_{};
};

/* {
  "責務": "composition_hash: 局面の構図を決定的なハッシュ（FNV-1a）にする",
  "処理": ["1: LiteralShogiBoard の画像を 0.1 刻みに量子化する", "2: 各マスの量子化値を FNV-1a で混ぜる"],
  "引数": "position: 局面",
  "戻り値": "64bit のハッシュ（同じ局面なら同じ値。処理系に依らない）",
  "副作用": "なし",
  "エラー": "なし"
} */
[[nodiscard]] std::uint64_t composition_hash(const shogi::Position& position);

} // namespace kadoka::gaka
