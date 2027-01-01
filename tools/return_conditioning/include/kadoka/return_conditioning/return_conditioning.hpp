#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::return_conditioning {

/*
{
  "責務": {
    "DataSourceKind": "学習データの出所を表す。公式リーグ対局、軽量関数とランダマイザーの対局、外部棋譜を区別する"
  },
  "補足": [
    "外部棋譜は知識の供給源であり、正解としては扱わない。データ源ごとに重みの上限を置く（#246 の方針）"
  ]
}
*/
enum class DataSourceKind : std::uint8_t { league, randomizer, external };

/*
{
  "責務": {
    "Step": "対局の1手分の記録。局面の鍵、指した手、合法手、この手の報酬を保持する"
  },
  "フィールド": {
    "state_key": "着手前の局面を表す文字列（SFEN など。空不可）",
    "move_usi": "実際に指した手のUSI表記（legal_moves に含まれること）",
    "legal_moves": "着手前の局面の合法手のUSI表記（空不可。重複不可）",
    "reward": "この手の報酬（有限な値。0 可）"
  }
}
*/
struct Step {
    std::string state_key{};
    std::string move_usi{};
    std::vector<std::string> legal_moves{};
    double reward{0.0};
};

/*
{
  "責務": {
    "Trajectory": "1人の手番側が指した一連の手の記録。出所と終局の結果を保持する"
  },
  "フィールド": {
    "trajectory_id": "記録の識別子（空不可。同じ入力内で重複不可）",
    "source": "データ源の種類",
    "steps": "手の列（空可）",
    "outcome": "終局の結果（有限な値。手番側から見た値。最後の手の報酬に加える）"
  }
}
*/
struct Trajectory {
    std::string trajectory_id{};
    DataSourceKind source{DataSourceKind::league};
    std::vector<Step> steps{};
    double outcome{0.0};
};

/*
{
  "責務": {
    "SourcePolicy": "1つのデータ源に対する重みの上限と、採用する件数の上限を保持する"
  },
  "フィールド": {
    "weight": "このデータ源の各sampleの重み（有限で0以上。0 のsampleは作らない）",
    "max_samples": "このデータ源から作るsampleの件数の上限（0 は無制限）"
  },
  "補足": [
    "既定値は、公式リーグ 1.0、軽量関数とランダマイザー 0.5、外部棋譜 0.2 とする。外部棋譜を完全な正解にしないための上限である（D-46）"
  ]
}
*/
struct SourcePolicy {
    double weight{1.0};
    std::size_t max_samples{0};
};

/*
{
  "責務": {
    "SamplingPolicy": "return-to-go の割引率と、データ源ごとの重み・件数の上限をまとめて保持する"
  },
  "フィールド": {
    "gamma": "割引率（0より大きく1以下）。1 なら割引しない",
    "league": "公式リーグ対局の方針",
    "randomizer": "軽量関数とランダマイザーの対局の方針",
    "external": "外部棋譜の方針"
  }
}
*/
struct SamplingPolicy {
    double gamma{1.0};
    SourcePolicy league{1.0, 0};
    SourcePolicy randomizer{0.5, 0};
    SourcePolicy external{0.2, 0};
};

/*
{
  "責務": {
    "ReturnConditionedSample": "return-to-go を条件にした1局面分の学習sample（局面・合法手・選んだ手・条件・重み）を保持する"
  },
  "フィールド": {
    "trajectory_id": "元の記録の識別子",
    "step_index": "元の記録の中の手の位置（0始まり）",
    "source": "データ源の種類",
    "state_key": "着手前の局面の鍵",
    "legal_moves": "合法手の一覧（action を含むこと）",
    "action": "実際に指した手",
    "return_to_go": "この手以降の割引済み報酬の和（条件）",
    "weight": "学習時の重み（データ源の上限）"
  }
}
*/
struct ReturnConditionedSample {
    std::string trajectory_id{};
    std::size_t step_index{0};
    DataSourceKind source{DataSourceKind::league};
    std::string state_key{};
    std::vector<std::string> legal_moves{};
    std::string action{};
    double return_to_go{0.0};
    double weight{0.0};
};

/*
{
  "責務": {
    "compute_return_to_go": "各手以降の割引済み報酬の和（return-to-go）を後ろから計算する"
  },
  "処理": [
    "gamma が 0 より大きく 1 以下か、報酬が有限かを検査する",
    "最後の手から逆向きに G[t] = r[t] + gamma * G[t+1] を計算する"
  ],
  "引数": {
    "rewards": "手ごとの報酬（時間順）",
    "gamma": "割引率"
  },
  "戻り値": {
    "returns": "手ごとの return-to-go（rewards と同じ長さ。空なら空）"
  },
  "エラー": {
    "std::invalid_argument": "gamma が範囲外、または報酬が有限でない場合"
  }
}
*/
[[nodiscard]] std::vector<double> compute_return_to_go(std::span<const double> rewards, double gamma);

/*
{
  "責務": {
    "build_samples": "記録からreturn-to-go条件つきのsampleを作り、データ源ごとに重みと件数の上限をかける"
  },
  "処理": [
    "方針と各記録を検査する（識別子の重複、合法手の重複、選んだ手が合法手に含まれること）",
    "終局の結果を最後の手の報酬に加え、return-to-go を計算する",
    "入力順に手を走査し、重みが 0 のsampleと件数の上限を超えるsampleを除く"
  ],
  "引数": {
    "trajectories": "学習に使う記録の列",
    "policy": "割引率とデータ源ごとの上限"
  },
  "戻り値": {
    "samples": "入力順のsample。件数の上限は入力の先頭から数える"
  },
  "エラー": {
    "std::invalid_argument": "記録または方針が不正な場合"
  },
  "補足": [
    "件数の上限は先頭から数えるため、順序に偏りが出る。乱数で抽選する方式は未実装（依存: #211 学習ファミリの共通Trainer）"
  ]
}
*/
[[nodiscard]] std::vector<ReturnConditionedSample> build_samples(std::span<const Trajectory> trajectories,
                                                                 const SamplingPolicy& policy = {});

/*
{
  "責務": {
    "ReturnConditionedTable": "局面と return-to-go の区間ごとに、選ばれた手の重みを数える表。return を条件にした行動の基準"
  },
  "処理": [
    "add: sample の重みを（局面, return 区間, 手）の欄へ加える",
    "choose: 目標 return の区間の欄から、合法手のうち重みが最大の手を選ぶ"
  ],
  "フィールド": {
    "return_bin_width": "return の区間幅（0より大きい有限値）",
    "sample_count": "取り込んだsampleの件数",
    "weights_": "（局面, 区間）ごとの手の重みの和"
  },
  "補足": [
    "同じ重みの手が並ぶ時は、USI表記の辞書順で小さい手を選ぶ。結果は入力順に依らない"
  ]
}
*/
class ReturnConditionedTable {
  public:
    /*
    {
      "責務": {
        "ReturnConditionedTable": "区間幅を設定して空の表を作る"
      },
      "引数": {
        "return_bin_width": "return の区間幅（0より大きい有限値）"
      },
      "エラー": {
        "std::invalid_argument": "区間幅が0以下、または有限でない場合"
      }
    }
    */
    explicit ReturnConditionedTable(double return_bin_width);

    /*
    {
      "責務": {
        "add": "1件のsampleを表へ取り込む"
      },
      "処理": [
        "重みと return が有限で、重みが 0 以上か、行動が空でないかを検査する",
        "return の区間へ変換し、（局面, 区間, 行動）の欄へ重みを加える"
      ],
      "引数": {
        "sample": "取り込むsample"
      },
      "戻り値": {},
      "エラー": {
        "std::invalid_argument": "重み・return・行動・局面の鍵が不正な場合"
      },
      "副作用": "表の内容と sample_count を変更する"
    }
    */
    void add(const ReturnConditionedSample& sample);

    /*
    {
      "責務": {
        "choose": "局面と目標 return から、合法手のうち表で最も重みの大きい手を選ぶ"
      },
      "処理": [
        "引数を検査する",
        "目標 return を区間へ変換し、同じ（局面, 区間）の欄を探す",
        "合法手のうち重みが正で最大の手を、同点なら辞書順で小さい手を選ぶ"
      ],
      "引数": {
        "state_key": "着手前の局面の鍵",
        "target_return": "目標とする return（有限な値）",
        "legal_moves": "現在の合法手（空不可）"
      },
      "戻り値": {
        "move": "選んだ手。該当する欄が無い、または合法手の欄が空なら std::nullopt（呼び出し側が別の方法で決める）"
      },
      "エラー": {
        "std::invalid_argument": "局面の鍵が空、目標 return が有限でない、合法手が空の場合"
      }
    }
    */
    [[nodiscard]] std::optional<std::string> choose(const std::string& state_key, double target_return,
                                                    std::span<const std::string> legal_moves) const;

    /*
    {
      "責務": {
        "sample_count": "取り込んだsampleの件数を返す"
      },
      "戻り値": {
        "count": "add を成功させた回数"
      }
    }
    */
    [[nodiscard]] std::size_t sample_count() const noexcept;

  private:
    double return_bin_width_{1.0};
    std::size_t sample_count_{0};
    std::map<std::pair<std::string, std::int64_t>, std::map<std::string, double>> weights_{};
};

/*
{
  "責務": {
    "TargetAdjuster": "実際に得られた結果から、目標 return への指示値を補正する。経験からの調整を行う"
  },
  "処理": [
    "observe: 目標と実績の差を学習率で offset へ足し、上下限で切る",
    "command: 目標へ offset を足し、指示値の上下限で切って返す"
  ],
  "フィールド": {
    "learning_rate_": "1回の観測で offset を動かす割合（0より大きく1以下）",
    "max_offset_": "offset の絶対値の上限（0以上）",
    "min_target_": "指示値の下限",
    "max_target_": "指示値の上限",
    "offset_": "目標へ足す補正値"
  },
  "補足": [
    "実績が目標を下回れば指示値を上げ、上回れば下げる。目標と実績は同じ単位の return で揃える"
  ]
}
*/
class TargetAdjuster {
  public:
    /*
    {
      "責務": {
        "TargetAdjuster": "補正の設定を検査して補正値0で作る"
      },
      "引数": {
        "learning_rate": "1回の観測で offset を動かす割合（0より大きく1以下）",
        "max_offset": "offset の絶対値の上限（0以上の有限値）",
        "min_target": "指示値の下限（有限）",
        "max_target": "指示値の上限（min_target 以上の有限値）"
      },
      "エラー": {
        "std::invalid_argument": "いずれかの設定が範囲外の場合"
      }
    }
    */
    TargetAdjuster(double learning_rate, double max_offset, double min_target, double max_target);

    /*
    {
      "責務": {
        "observe": "目標と実際の結果の差から offset を更新する"
      },
      "処理": [
        "両方の値が有限か検査する",
        "offset += learning_rate * (desired - achieved) を計算し、上下限で切る"
      ],
      "引数": {
        "desired_return": "指示した目標 return",
        "achieved_return": "実際に得られた return"
      },
      "戻り値": {},
      "エラー": {
        "std::invalid_argument": "いずれかの値が有限でない場合"
      },
      "副作用": "offset を変更する"
    }
    */
    void observe(double desired_return, double achieved_return);

    /*
    {
      "責務": {
        "command": "目標 return に補正値を足し、指示値の範囲へ切って返す"
      },
      "引数": {
        "desired_return": "利用者が望む目標 return（有限）"
      },
      "戻り値": {
        "command_return": "モデルへ渡す指示値"
      },
      "エラー": {
        "std::invalid_argument": "目標が有限でない場合"
      }
    }
    */
    [[nodiscard]] double command(double desired_return) const;

    /*
    {
      "責務": {
        "offset": "現在の補正値を返す"
      },
      "戻り値": {
        "offset": "目標へ足す補正値"
      }
    }
    */
    [[nodiscard]] double offset() const noexcept;

  private:
    double learning_rate_{0.0};
    double max_offset_{0.0};
    double min_target_{0.0};
    double max_target_{0.0};
    double offset_{0.0};
};

/*
{
  "責務": {
    "AdoptionEvidence": "採用判定に使う根拠。模倣の一致率と、基準手法とのリーグ対局の成績を保持する"
  },
  "フィールド": {
    "imitation_accuracy": "教師の手との一致率（0以上1以下）。採用の根拠にはしない",
    "wins": "リーグ対局で勝った数",
    "draws": "引き分けの数",
    "losses": "負けた数"
  },
  "補足": [
    "採用は強さ（得点率）だけで決める。模倣の一致率が高くても、強さが基準を上回らなければ採用しない（#246 の方針）"
  ]
}
*/
struct AdoptionEvidence {
    double imitation_accuracy{0.0};
    std::uint32_t wins{0};
    std::uint32_t draws{0};
    std::uint32_t losses{0};
};

/*
{
  "責務": {
    "AdoptionDecision": "採用判定の結果。採否と理由と得点率を保持する"
  },
  "フィールド": {
    "adopt": "採用するか",
    "reason": "判定理由（日本語）",
    "score_rate": "リーグ対局の得点率（勝ち1、引き分け0.5、負け0 の平均。対局が無い時は0）"
  }
}
*/
struct AdoptionDecision {
    bool adopt{false};
    std::string reason{};
    double score_rate{0.0};
};

/*
{
  "責務": {
    "judge_adoption": "模倣の一致率を採用の根拠にせず、基準手法とのリーグ対局の得点率が0.5を超え、対局数が下限以上の時だけ採用する"
  },
  "処理": [
    "imitation_accuracy が 0 以上 1 以下の有限な値か検査する",
    "対局数（勝ち+引き分け+負け）が 0 なら採用しない",
    "対局数が min_league_games 未満なら採用しない",
    "得点率 (wins + 0.5 * draws) / 対局数 を計算し、0.5 を超えた時だけ採用する"
  ],
  "引数": {
    "evidence": "採用判定の根拠",
    "min_league_games": "採用に必要な最小のリーグ対局数（1以上。値は呼び出し側が指定する）"
  },
  "戻り値": {
    "decision": "採否・理由・得点率"
  },
  "エラー": {
    "std::invalid_argument": "min_league_games が 0、または imitation_accuracy が範囲外の場合"
  },
  "補足": [
    "基準手法は1つに限る。複数の基準（search と RL）の集約方法は仕様不足のため未実装（#246）"
  ]
}
*/
[[nodiscard]] AdoptionDecision judge_adoption(const AdoptionEvidence& evidence, std::uint32_t min_league_games);

} /* namespace kadoka::return_conditioning */
