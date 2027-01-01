#pragma once

#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <string>

namespace kadoka::shogi::mine_fox {

/*
{
  "責務": { "FoxRng": "seed から決まる乱数列を返す。処理系依存の分布を使わず再現性を保つ" },
  "フィールド": { "engine_": "std::mt19937_64 の状態" }
}
*/
class FoxRng {
  public:
    /*
    {
      "責務": { "FoxRng": "seed で乱数列を初期化する" },
      "引数": { "seed": "乱数の種" }
    }
    */
    explicit FoxRng(std::uint64_t seed);

    /*
    {
      "責務": { "next_unit": "[0,1) の一様乱数を返す" },
      "戻り値": { "value": "上位 53 bit から作った実数" },
      "副作用": { "状態": "乱数列を 1 つ進める" }
    }
    */
    [[nodiscard]] double next_unit();

    /*
    {
      "責務": { "next_index": "[0,count) の添字を返す" },
      "引数": { "count": "個数。0 は不可" },
      "戻り値": { "index": "添字" },
      "副作用": { "状態": "乱数列を 1 つ進める" },
      "エラー": { "std::invalid_argument": "count が 0" }
    }
    */
    [[nodiscard]] std::size_t next_index(std::size_t count);

  private:
    std::mt19937_64 engine_;
};

/*
{
  "責務": { "ExplorationKind": "探索戦略の種類を表す" },
  "フィールド": {
    "Greedy": "Q 最大を選ぶ（exploit のみ）",
    "EpsilonGreedy": "確率 epsilon で一様に選ぶ",
    "Ucb": "Q に UCB の bonus を足した最大を選ぶ",
    "UncertaintyBonus": "Q に uncertainty×係数 を足した最大を選ぶ",
    "Softmax": "Q/temperature の softmax で抽選する",
    "Mixed": "局面の確信度が低いほど epsilon を上げ、未確定の候補を意図的に選ぶ"
  }
}
*/
enum class ExplorationKind : std::uint8_t { Greedy, EpsilonGreedy, Ucb, UncertaintyBonus, Softmax, Mixed };

/*
{
  "責務": { "ExplorationConfig": "探索戦略とそのパラメータを設定として保持する" },
  "フィールド": {
    "kind": "戦略（暫定 preset、#504）",
    "epsilon": "EpsilonGreedy と Mixed の探索率（暫定 preset、#504）",
    "ucb_c": "UCB の係数（暫定 preset、#504）",
    "bonus_c": "uncertainty bonus の係数（暫定 preset、#504）",
    "temperature": "Softmax の温度。0 より大きい（暫定 preset、#504）"
  }
}
*/
struct ExplorationConfig {
    ExplorationKind kind{ExplorationKind::Mixed};
    double epsilon{0.2};
    double ucb_c{0.5};
    double bonus_c{0.3};
    double temperature{0.1};
};

/*
{
  "責務": { "SelectionReason": "選択の理由を表す" },
  "フィールド": { "Exploit": "現在の見積りで最良の手", "Explore": "情報を得るために選んだ手" }
}
*/
enum class SelectionReason : std::uint8_t { Exploit, Explore };

/*
{
  "責務": { "CandidateScore": "1つの候補手の見積りと探索 bonus を保持する" },
  "フィールド": {
    "move_usi": "USI 着手",
    "q": "Q(s,a)。未試行は 0.5",
    "visits": "有効試行回数 N(s,a)",
    "confidence": "確信度",
    "uncertainty": "1 - confidence",
    "bonus": "探索 bonus。decide が書き込む"
  }
}
*/
struct CandidateScore {
    std::string move_usi;
    double q{0.5};
    double visits{0.0};
    double confidence{0.0};
    double uncertainty{1.0};
    double bonus{0.0};
};

/*
{
  "責務": { "ExplorationDecision": "選んだ候補の添字と理由を保持する" },
  "フィールド": { "index": "candidates の添字", "reason": "選択の理由" }
}
*/
struct ExplorationDecision {
    std::size_t index{0};
    SelectionReason reason{SelectionReason::Exploit};
};

/*
{
  "責務": { "ExplorationPolicy": "候補の見積りから、exploit と explore を混ぜて1手を選ぶ" },
  "処理": ["戦略に応じて各候補の bonus を計算する", "exploit と explore のどちらで選んだかを理由として返す"],
  "フィールド": { "config_": "戦略の設定" }
}
*/
class ExplorationPolicy {
  public:
    /*
    {
      "責務": { "ExplorationPolicy": "設定を検証して作る" },
      "引数": { "config": "戦略の設定。epsilon は [0,1]、temperature は正、係数は 0 以上" },
      "エラー": { "std::invalid_argument": "設定が範囲外" }
    }
    */
    explicit ExplorationPolicy(ExplorationConfig config = {});

    /*
    {
      "責務": { "decide": "候補から1手を選び、各候補へ bonus を書き込む" },
      "処理": [
        "total = 候補の有効試行回数の和、state_confidence = 局面の確信度",
        "Ucb: bonus = ucb_c×sqrt(ln(total+2)/(visits+1))、UncertaintyBonus: bonus = bonus_c×uncertainty",
        "Mixed: epsilon×(1-state_confidence) の確率で uncertainty 最大の候補を選び、外れたら bonus 付きで最大を選ぶ",
        "最大が同点なら先頭を選ぶ。Q のみの最大と異なる手、または確率で選んだ手は Explore"
      ],
      "引数": { "candidates": "合法手の候補。1件以上", "state_confidence": "局面の確信度 [0,1]", "rng": "乱数列" },
      "戻り値": { "decision": "選んだ添字と理由" },
      "副作用": { "candidates": "bonus が更新される", "rng": "進む" },
      "エラー": { "std::invalid_argument": "candidates が空" }
    }
    */
    [[nodiscard]] ExplorationDecision decide(std::span<CandidateScore> candidates, double state_confidence,
                                             FoxRng& rng) const;

    /*
    {
      "責務": { "config": "設定を返す" },
      "戻り値": { "config": "探索戦略の設定" }
    }
    */
    [[nodiscard]] const ExplorationConfig& config() const noexcept;

  private:
    ExplorationConfig config_;
};

} // namespace kadoka::shogi::mine_fox
