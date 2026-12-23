#pragma once

/* {
  "責務": {"option_policy": "時間的に延びた内部行動（option）を、primitive手の方策の上で切り替える階層化の土台を提供する"},
  "補足": [
    "ゲーム固有の option 名は持たない。表示名（label）は呼び出し側が与える",
    "学習は経験からの処理のみ。option ごとの割引収益の平均更新と UCB1 による選択だけを行い、潜在表現の学習は含まない",
    "未実装（依存: latent skill の表現学習、ゲーム別 adapter、階層型 RL の学習ループ）"
  ]
} */

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::option_policy {

using OptionIndex = std::size_t;

/* {
  "責務": {"OptionSpec": "option の表示名と、一度に続けられる primitive 手数の上限を保持する"},
  "フィールド": {
    "label": "表示名（ログと probe の表示に使う。ゲーム固有名を固定しない）",
    "max_steps": "option が自動で終わるまでの primitive 手数（1以上）"
  }
} */
struct OptionSpec {
    std::string label;
    std::size_t max_steps = 1;
};

/* {
  "責務": {"OptionStats": "option 1つの使用回数と、割引収益の平均を保持する"},
  "フィールド": {
    "count": "option が終了した回数",
    "mean_return": "終了した区間の割引収益の平均（未使用なら0）"
  }
} */
struct OptionStats {
    std::size_t count = 0;
    double mean_return = 0.0;
};

/* {
  "責務": {"OptionProbeRow": "解釈用の probe の1行。option の表示名と統計を組にする"},
  "フィールド": {
    "label": "option の表示名",
    "count": "終了した回数",
    "mean_return": "割引収益の平均"
  }
} */
struct OptionProbeRow {
    std::string label;
    std::size_t count = 0;
    double mean_return = 0.0;
};

/* {
  "責務": {"OptionRunner": "option を1つずつ実行し、区間の収益から option の選び方を更新する"},
  "処理": [
    "ensure_active で、実行中の option が無い（終了した）時だけ UCB1 で新しい option を選ぶ",
    "observe で報酬を割引して区間の収益に足し、上限手数に達したら option を終了して統計を更新する",
    "interrupt で呼び出し側の判断により途中で option を終了し、途中までの収益で統計を更新する"
  ],
  "フィールド": {
    "options_": "option の定義の列（添字が OptionIndex）",
    "discount_": "1手ごとの割引率（0以上1以下）",
    "exploration_": "UCB1 の探索係数（0以上）",
    "stats_": "option ごとの統計の列",
    "active_": "実行中の option の添字（無ければ空）",
    "steps_": "実行中の option で既に進めた手数",
    "return_": "実行中の option の割引収益",
    "power_": "次の手に掛ける割引係数（gamma の累乗）",
    "total_count_": "全 option の終了回数の合計（UCB1 の式に使う）"
  }
} */
class OptionRunner {
  public:
    /* {
      "責務": {"OptionRunner": "option の定義と学習の係数を受け取り、実行器を作る"},
      "処理": ["1: option が空でないことを確かめる", "2: 各 option の上限手数が1以上であることを確かめる", "3: 割引率と探索係数が範囲内かを確かめる", "4: 統計を初期化する"],
      "引数": {
        "options": "option の定義の列（空でないこと）",
        "discount": "1手ごとの割引率（0以上1以下の有限値）",
        "exploration": "UCB1 の探索係数（0以上の有限値）"
      },
      "戻り値": {"runner": "作った実行器"},
      "エラー": {"std::invalid_argument": "option が空、上限手数が0、係数が範囲外または非有限のとき"}
    } */
    OptionRunner(std::vector<OptionSpec> options, double discount, double exploration);

    /* {
      "責務": {"ensure_active": "実行中の option を返す。無ければ UCB1 で1つ選んで開始する"},
      "処理": ["1: 実行中の option があればその添字を返す", "2: 無ければ未使用の option を添字順に選ぶ", "3: 全て使用済みなら平均収益と探索項の和が最大の option を選ぶ（同点は添字の小さい方）", "4: 選んだ option を開始し、収益と手数を0にする"],
      "戻り値": {"option": "実行中の option の添字"},
      "副作用": {"active_": "未実行なら新しい option を開始する"}
    } */
    [[nodiscard]] OptionIndex ensure_active();

    /* {
      "責務": {"observe": "実行中の option で得た報酬を割引して区間の収益に足し、上限に達したら終了する"},
      "処理": ["1: 実行中の option が無ければ例外を送る", "2: 報酬に現在の割引係数を掛けて収益に足す", "3: 割引係数を1手進め、手数を増やす", "4: 手数が上限に達したら終了して統計を更新する"],
      "引数": {"reward": "この手で得た有限の報酬"},
      "戻り値": {},
      "副作用": {"stats_": "終了時に該当 option の統計を更新する", "active_": "上限に達したら実行を終える"},
      "エラー": {"std::logic_error": "実行中の option が無いとき", "std::invalid_argument": "報酬が非有限のとき"}
    } */
    void observe(double reward);

    /* {
      "責務": {"interrupt": "呼び出し側の判断で実行中の option を途中終了し、途中までの収益で統計を更新する"},
      "処理": ["1: 実行中の option が無ければ何もしない", "2: 手数が1以上なら途中までの収益で統計を更新する", "3: 実行を終える"],
      "引数": {},
      "戻り値": {},
      "副作用": {"stats_": "途中終了した option の統計を更新する", "active_": "実行を終える"}
    } */
    void interrupt();

    /* {
      "責務": {"active": "実行中の option の添字を返す"},
      "戻り値": {"option": "実行中の option の添字。実行中でなければ空"}
    } */
    [[nodiscard]] std::optional<OptionIndex> active() const;

    /* {
      "責務": {"stats": "option ごとの統計を添字順に返す"},
      "戻り値": {"stats": "option ごとの統計の列"}
    } */
    [[nodiscard]] const std::vector<OptionStats>& stats() const;

    /* {
      "責務": {"probe": "解釈用に、表示名・使用回数・平均収益の一覧を添字順に返す"},
      "戻り値": {"rows": "option ごとの probe の行"}
    } */
    [[nodiscard]] std::vector<OptionProbeRow> probe() const;

  private:
    /* {
      "責務": {"close_active": "実行中の option を終了し、区間の収益で統計を更新する"},
      "処理": ["1: 手数が1以上の区間だけ統計に入れる", "2: 平均を増分で更新する", "3: 実行状態をクリアする"],
      "副作用": {"stats_": "該当 option の統計を更新する", "active_": "空にする"}
    } */
    void close_active();

    std::vector<OptionSpec> options_;
    double discount_;
    double exploration_;
    std::vector<OptionStats> stats_;
    std::optional<OptionIndex> active_;
    std::size_t steps_ = 0;
    double return_ = 0.0;
    double power_ = 1.0;
    std::size_t total_count_ = 0;
};

} /* namespace kadoka::option_policy */
