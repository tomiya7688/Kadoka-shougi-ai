#ifndef KADOKA_QUALITY_DIVERSITY_ELITE_ARCHIVE_HPP
#define KADOKA_QUALITY_DIVERSITY_ELITE_ARCHIVE_HPP

#include "kadoka/quality_diversity/behavior_grid.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::qd {

/*
{
  "責務": {
    "ArchiveOptions": "elite保存庫の集計条件を保持する"
  },
  "フィールド": {
    "fitness_floor": "QDスコアで各eliteの強さから引く基準値。有限であること"
  },
  "補足": [
    "既定値0は、強さをそのまま足し合わせる設定を表す"
  ]
}
*/
struct ArchiveOptions {
    double fitness_floor = 0.0;
};

/*
{
  "責務": {
    "Elite": "1つのセルに保持されている最良個体の記録を保持する"
  },
  "フィールド": {
    "individual_id": "個体ID。空であってはならない",
    "fitness": "強さ（例: rating）。有限な値",
    "cell": "所属するセル番号",
    "descriptor": "個体の戦い方の記述子。軸と同じ次元数"
  }
}
*/
struct Elite {
    std::string individual_id;
    double fitness = 0.0;
    std::uint64_t cell = 0;
    std::vector<double> descriptor;
};

/*
{
  "責務": {
    "InsertOutcome": "個体を投入した結果を表す"
  },
  "値": {
    "added": "空だったセルに個体が入った",
    "replaced": "既存の elite より強い個体で置き換えた",
    "kept_incumbent": "既存の elite が残った（同じ強さは先に入っていた個体を優先する）"
  }
}
*/
enum class InsertOutcome {
    added,
    replaced,
    kept_incumbent,
};

/*
{
  "責務": {
    "EliteArchive": "戦い方のセルごとに最良個体（elite）を1つずつ保存する"
  },
  "処理": [
    "投入ごとに個体の記述子からセルを求める",
    "空のセルなら個体を保存する",
    "既存の elite より強い場合だけ置き換え、同じ強さなら既存を残す",
    "セル番号の昇順で elite の一覧、被覆率、QDスコア、記述子の多様性を返す"
  ],
  "フィールド": {
    "axes": "格子の軸定義",
    "options": "集計条件",
    "cells_": "セル番号から elite への対応。昇順に並ぶ",
    "ids_": "保存中の個体IDからセル番号への対応。同じIDの重複保存を防ぐ"
  },
  "補足": [
    "本クラスは乱数や外部状態に依存せず、同じ投入順なら同じ結果になる",
    "強さ・記述子の値そのものは保存せず、評価側の責務とする"
  ]
}
*/
class EliteArchive {
  public:
    /*
    {
      "責務": {
        "EliteArchive": "軸定義と集計条件から空の保存庫を作る"
      },
      "処理": [
        "軸定義を検証する",
        "集計条件の fitness_floor が有限であることを確かめる"
      ],
      "引数": {
        "axes": "格子の軸定義",
        "options": "集計条件"
      },
      "副作用": {
        "なし": "外部状態を使わない"
      },
      "エラー": {
        "invalid_argument": "軸定義が不正、fitness_floor が有限でない"
      }
    }
    */
    explicit EliteArchive(std::vector<BehaviorAxis> axes, ArchiveOptions options = {});

    /*
    {
      "責務": {
        "insert": "個体を戦い方のセルへ投入し、結果を返す"
      },
      "処理": [
        "個体IDが空でなく、強さが有限であることを確かめる",
        "記述子からセル番号を求める（記述子の検証は behavior_cell_of に従う）",
        "同じIDが別のセルに保存中なら拒否する",
        "セルが空なら added、強さが既存より大きければ replaced、それ以外は kept_incumbent とする",
        "replaced の場合は置き換え前の個体IDを索引から外す"
      ],
      "引数": {
        "individual_id": "投入する個体ID",
        "fitness": "強さ（例: rating）",
        "descriptor": "個体の戦い方の記述子"
      },
      "戻り値": {
        "outcome": "投入の結果"
      },
      "副作用": {
        "保存庫": "added または replaced のとき elite を更新する"
      },
      "エラー": {
        "invalid_argument": "IDが空、IDが別セルに保存中、強さが有限でない、記述子が不正"
      }
    }
    */
    InsertOutcome insert(std::string individual_id, double fitness, std::span<const double> descriptor);

    /*
    {
      "責務": {
        "elites": "保存中の elite を一覧にする"
      },
      "処理": [
        "セル番号の昇順に並べて返す"
      ],
      "戻り値": {
        "elites": "セル番号の昇順の elite の一覧"
      },
      "副作用": {
        "なし": "保存庫を変更しない"
      }
    }
    */
    [[nodiscard]] std::vector<Elite> elites() const;

    /*
    {
      "責務": {
        "elite_at": "指定したセルの elite を取り出す"
      },
      "引数": {
        "cell": "セル番号"
      },
      "戻り値": {
        "elite": "空のセルなら空の optional、保存中なら elite の写し"
      },
      "副作用": {
        "なし": "保存庫を変更しない"
      },
      "エラー": {
        "invalid_argument": "セル番号が全セル数以上"
      }
    }
    */
    [[nodiscard]] std::optional<Elite> elite_at(std::uint64_t cell) const;

    /*
    {
      "責務": {
        "occupied_cells": "elite が保存されているセル数を返す"
      },
      "戻り値": {
        "count": "保存中の elite の件数"
      },
      "副作用": {
        "なし": "保存庫を変更しない"
      }
    }
    */
    [[nodiscard]] std::size_t occupied_cells() const;

    /*
    {
      "責務": {
        "coverage": "全セルのうち elite が埋まっているセルの割合を返す"
      },
      "処理": [
        "occupied_cells を全セル数で割る"
      ],
      "戻り値": {
        "ratio": "0以上1以下の被覆率"
      },
      "副作用": {
        "なし": "保存庫を変更しない"
      }
    }
    */
    [[nodiscard]] double coverage() const;

    /*
    {
      "責務": {
        "qd_score": "各 elite の強さから fitness_floor を引いた値の総和を返す"
      },
      "処理": [
        "保存中の各 elite について fitness - fitness_floor を求める",
        "総和を返す。elite が無ければ0"
      ],
      "戻り値": {
        "score": "QDスコア"
      },
      "副作用": {
        "なし": "保存庫を変更しない"
      }
    }
    */
    [[nodiscard]] double qd_score() const;

    /*
    {
      "責務": {
        "descriptor_diversity": "elite どうしの戦い方の記述子の平均距離を返す"
      },
      "処理": [
        "各軸を (max - min) で割って0から1の尺度に正規化する",
        "elite の全組み合わせについて正規化したユークリッド距離を求める",
        "距離の平均を返す。elite が2未満なら0"
      ],
      "戻り値": {
        "distance": "平均の正規化距離。0以上"
      },
      "副作用": {
        "なし": "保存庫を変更しない"
      }
    }
    */
    [[nodiscard]] double descriptor_diversity() const;

    /*
    {
      "責務": {
        "axes": "格子の軸定義を返す"
      },
      "戻り値": {
        "axes": "軸定義の写し"
      },
      "副作用": {
        "なし": "保存庫を変更しない"
      }
    }
    */
    [[nodiscard]] const std::vector<BehaviorAxis>& axes() const;

  private:
    // 格子の軸定義。生成時に検証済み
    std::vector<BehaviorAxis> axes_;
    // 集計条件
    ArchiveOptions options_;
    // セル番号から elite への対応。昇順に並ぶ
    std::map<std::uint64_t, Elite> cells_;
    // 保存中の個体IDから、そのIDが居るセル番号への対応
    std::map<std::string, std::uint64_t> ids_;
    // セル数。生成時に計算して保持する
    std::uint64_t cell_count_ = 0;
};

} // namespace kadoka::qd

#endif // KADOKA_QUALITY_DIVERSITY_ELITE_ARCHIVE_HPP
