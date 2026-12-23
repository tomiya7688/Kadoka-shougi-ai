#pragma once

/*
{
  "責務": {
    "meta_selector": "ゲームに依らない上位の判断部品（DecisionContext・BudgetContract・StrategyRouter）を提供する"
  },
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "ゲーム固有の型（Move・Board など）を持たない。ゲーム側が文脈と予算を作って渡す",
    "Strategy は名前で表す。名前から実体への対応はゲーム側の adapter が持つ（未実装（依存: 各ゲームの Strategy 実体と adapter））"
  ]
}
*/

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::meta_selector {

/*
{
  "責務": {
    "MillisecondClock": "単調増加するミリ秒の時計。テストでは決定的な関数に差し替える"
  },
  "戻り値": {
    "clock": "呼ぶたびに現在のミリ秒を返す関数"
  }
}
*/
using MillisecondClock = std::function<std::chrono::milliseconds()>;

/*
{
  "責務": {
    "DecisionContext": "1回の判断に使う局面・状態・確信度を、ゲームに依らない形で保持する"
  },
  "フィールド": {
    "game": "ゲーム名（例: shogi、chess。空不可）",
    "situation": "局面の区分（例: opening、endgame。任意で、空なら区分なし）",
    "legal_move_count": "合法手の数（局面の複雑さの簡易指標）",
    "confidence": "確信度（0以上1以下の有限値。得られなければnullopt）"
  },
  "補足": [
    "不確実性は 1 - confidence で求められる",
    "残り計算量は DecisionContext に入れず、BudgetMeter で別に渡す"
  ]
}
*/
struct DecisionContext {
    std::string game{};
    std::string situation{};
    std::uint64_t legal_move_count{0};
    std::optional<double> confidence{};
};

/*
{
  "責務": {
    "validate_decision_context": "判断の文脈が仕様に合うかを検査し、不正なら例外を投げる"
  },
  "処理": [
    "1: gameが空でないかを確かめる",
    "2: confidenceが有ればNaN・無限大・範囲外を拒否する"
  ],
  "引数": {
    "context": "検査する文脈"
  },
  "副作用": {
    "なし": "文脈は変更しない"
  },
  "エラー": {
    "std::invalid_argument": "gameが空、またはconfidenceが不正"
  }
}
*/
void validate_decision_context(const DecisionContext& context);

/*
{
  "責務": {
    "BudgetContract": "判断に許す計算資源の上限（時間・計算量単位・取消し）を保持する"
  },
  "フィールド": {
    "time_limit": "開始からの時間上限（ms、0以上。無ければ時間の制限なし）",
    "unit_limit": "計算量の単位数の上限（1以上。無ければ制限なし）。推論回数や探索ノード数などをゲームが決める",
    "cancel": "取消しの合図（trueになると取消し。空なら取消しなし）"
  },
  "補足": [
    "上限に達した時点で、以後の判断は予算切れとして扱う",
    "取消しの合図は呼び出し側が共有して書き換える"
  ]
}
*/
struct BudgetContract {
    std::optional<std::chrono::milliseconds> time_limit{};
    std::optional<std::uint64_t> unit_limit{};
    std::shared_ptr<const std::atomic<bool>> cancel{};
};

/*
{
  "責務": {
    "validate_budget_contract": "予算の設定が仕様に合うかを検査し、不正なら例外を投げる"
  },
  "処理": [
    "1: 時間上限が負でないかを確かめる",
    "2: 計算量の上限が1以上かを確かめる"
  ],
  "引数": {
    "contract": "検査する予算の設定"
  },
  "副作用": {
    "なし": "設定は変更しない"
  },
  "エラー": {
    "std::invalid_argument": "時間上限が負、または計算量の上限が0"
  }
}
*/
void validate_budget_contract(const BudgetContract& contract);

/*
{
  "責務": {
    "BudgetStatus": "判断時点の予算の状態を表す。取消しが時間切れより優先する"
  },
  "補足": [
    "to_stringの文字列は安定させる",
    "コードの追加は末尾に限る"
  ]
}
*/
enum class BudgetStatus : std::uint8_t {
    Available,
    Cancelled,
    TimeExhausted,
    UnitsExhausted,
};

/*
{
  "責務": {
    "to_string": "予算の状態を安定した英字の文字列へ変換する"
  },
  "引数": {
    "status": "変換する予算の状態"
  },
  "戻り値": {
    "text": "英字の名前（未知の値はunknown）"
  }
}
*/
[[nodiscard]] std::string_view to_string(BudgetStatus status) noexcept;

/*
{
  "責務": {
    "BudgetMeter": "予算の使用量を記録し、生成時の時計の値を開始時刻として予算の状態を判定する"
  },
  "フィールド": {
    "contract": "予算の設定",
    "clock": "注入された時計",
    "start": "生成時の時計の値",
    "used_units": "これまでに使った計算量の単位数（飽和加算）"
  },
  "処理": [
    "1: 生成時に設定を検査し、時計を1回読んで開始時刻にする",
    "2: chargeで計算量の単位数を加える",
    "3: statusで取消し、時間、計算量の順に上限を確かめる"
  ],
  "補足": [
    "時計が開始より戻った場合、経過は0とみなす"
  ]
}
*/
class BudgetMeter {
  public:
    /*
    {
      "責務": {
        "BudgetMeter()": "予算の設定と時計を受け取り、時計を1回読んで開始時刻を記録する"
      },
      "引数": {
        "contract": "予算の設定",
        "clock": "注入された時計"
      },
      "副作用": {
        "clock": "生成時に1回呼ぶ"
      },
      "エラー": {
        "std::invalid_argument": "時計が空、または設定が不正"
      }
    }
    */
    BudgetMeter(BudgetContract contract, MillisecondClock clock);

    /*
    {
      "責務": {
        "charge": "計算量の単位数を使用量に加える（上限を超えても飽和し、桁あふれしない）"
      },
      "引数": {
        "units": "今回使った単位数"
      },
      "副作用": {
        "used_units": "加算する"
      }
    }
    */
    void charge(std::uint64_t units) noexcept;

    /*
    {
      "責務": {
        "status": "現在の予算の状態を判定する"
      },
      "処理": [
        "1: 取消しの合図が立っていればCancelledを返す",
        "2: 時計を1回読み、経過が時間上限以上ならTimeExhaustedを返す",
        "3: 使用量が計算量の上限以上ならUnitsExhaustedを返す",
        "4: いずれでもなければAvailableを返す"
      ],
      "戻り値": {
        "status": "予算の状態"
      },
      "副作用": {
        "clock": "1回呼ぶ（時間上限が無い場合は呼ばない）"
      }
    }
    */
    [[nodiscard]] BudgetStatus status() const;

    /*
    {
      "責務": {
        "used_units": "これまでに使った計算量の単位数を返す"
      },
      "戻り値": {
        "units": "使用量"
      }
    }
    */
    [[nodiscard]] std::uint64_t used_units() const noexcept {
        return used_units_;
    }

  private:
    BudgetContract contract_;
    MillisecondClock clock_;
    std::chrono::milliseconds start_{0};
    std::uint64_t used_units_{0};
};

/*
{
  "責務": {
    "RouteReason": "Strategyが選ばれた理由を表す。予算切れ・取消しとルール不一致は fallback になる"
  },
  "補足": [
    "to_stringの文字列は安定させる",
    "コードの追加は末尾に限る"
  ]
}
*/
enum class RouteReason : std::uint8_t {
    RuleMatched,
    NoRuleMatched,
    Cancelled,
    TimeExhausted,
    UnitsExhausted,
};

/*
{
  "責務": {
    "to_string": "選択理由を安定した英字の文字列へ変換する"
  },
  "引数": {
    "reason": "変換する選択理由"
  },
  "戻り値": {
    "text": "英字の名前（未知の値はunknown）"
  }
}
*/
[[nodiscard]] std::string_view to_string(RouteReason reason) noexcept;

/*
{
  "責務": {
    "RouteRule": "Strategyを選ぶ条件を1つ表す。指定された条件をすべて満たすときに一致する"
  },
  "フィールド": {
    "strategy": "一致したときに選ぶStrategyの名前（空不可）",
    "game": "対象ゲーム名（空なら全ゲーム）",
    "situation": "対象の局面の区分（空なら全区分）",
    "min_confidence": "確信度の下限（指定時は確信度が無い文脈は一致しない）",
    "max_confidence": "確信度の上限（指定時は確信度が無い文脈は一致しない）",
    "min_legal_move_count": "合法手数の下限",
    "max_legal_move_count": "合法手数の上限"
  },
  "補足": [
    "確信度の範囲は0以上1以下、下限は上限以下であること"
  ]
}
*/
struct RouteRule {
    std::string strategy{};
    std::string game{};
    std::string situation{};
    std::optional<double> min_confidence{};
    std::optional<double> max_confidence{};
    std::optional<std::uint64_t> min_legal_move_count{};
    std::optional<std::uint64_t> max_legal_move_count{};
};

/*
{
  "責務": {
    "RouteDecision": "1回の選択結果として、選ばれたStrategyの名前と理由を表す"
  },
  "フィールド": {
    "strategy": "選ばれたStrategyの名前",
    "reason": "選ばれた理由",
    "rule_index": "一致したルールの位置（0始まり。一致していなければnullopt）"
  }
}
*/
struct RouteDecision {
    std::string strategy{};
    RouteReason reason{RouteReason::NoRuleMatched};
    std::optional<std::size_t> rule_index{};

    /*
    {
      "責務": {
        "is_fallback": "代わりのStrategyで指したかを返す"
      },
      "戻り値": {
        "fallback": "ルールに一致しなかった、または予算切れ・取消しなら true"
      }
    }
    */
    [[nodiscard]] bool is_fallback() const noexcept {
        return reason != RouteReason::RuleMatched;
    }
};

/*
{
  "責務": {
    "StrategyRouter": "順序つきのルールで、文脈と予算に応じてStrategyの名前を切り替える。予算切れ・取消しと不一致は代わりのStrategyを選ぶ"
  },
  "フィールド": {
    "rules": "順序つきのルール（先頭から見て最初に一致したものを使う）",
    "fallback": "代わりのStrategyの名前（予算切れ・取消し・不一致で使う）"
  },
  "処理": [
    "1: 予算の状態を1回判定する",
    "2: 予算切れ・取消しなら代わりのStrategyを選ぶ",
    "3: ルールを先頭から見て最初に一致したStrategyを選ぶ",
    "4: 一致が無ければ代わりのStrategyを選ぶ"
  ],
  "補足": [
    "同じ文脈・同じ予算の状態なら、同じStrategyを選ぶ",
    "Strategyの実体は持たない。名前から実体への対応はゲーム側が行う"
  ]
}
*/
class StrategyRouter {
  public:
    /*
    {
      "責務": {
        "StrategyRouter()": "ルールと代わりのStrategyの名前を受け取り、検査して作る"
      },
      "引数": {
        "rules": "順序つきのルール",
        "fallback": "代わりのStrategyの名前（空不可）"
      },
      "エラー": {
        "std::invalid_argument": "代わりの名前が空、ルールのStrategy名が空、確信度や合法手数の範囲が不正"
      }
    }
    */
    StrategyRouter(std::vector<RouteRule> rules, std::string fallback);

    /*
    {
      "責務": {
        "route": "文脈と予算の状態に応じて、使うStrategyの名前を選ぶ"
      },
      "処理": [
        "1: 文脈を検査する",
        "2: 予算の状態を判定し、取消し・時間切れ・計算量切れなら代わりを選ぶ",
        "3: ルールを先頭から見て最初に一致したものを選ぶ",
        "4: 一致が無ければ代わりを選ぶ"
      ],
      "引数": {
        "context": "判断の文脈",
        "meter": "予算の使用量と状態"
      },
      "戻り値": {
        "decision": "選ばれたStrategyの名前と理由"
      },
      "副作用": {
        "meter": "時計を1回読む（状態は変えない）"
      },
      "エラー": {
        "std::invalid_argument": "文脈が不正"
      }
    }
    */
    [[nodiscard]] RouteDecision route(const DecisionContext& context, const BudgetMeter& meter) const;

    /*
    {
      "責務": {
        "rules": "順序つきのルールを返す"
      },
      "戻り値": {
        "rules": "ルールの列"
      }
    }
    */
    [[nodiscard]] const std::vector<RouteRule>& rules() const noexcept {
        return rules_;
    }

    /*
    {
      "責務": {
        "fallback": "代わりのStrategyの名前を返す"
      },
      "戻り値": {
        "fallback": "名前"
      }
    }
    */
    [[nodiscard]] const std::string& fallback() const noexcept {
        return fallback_;
    }

  private:
    std::vector<RouteRule> rules_;
    std::string fallback_;
};

} /* namespace kadoka::meta_selector */
