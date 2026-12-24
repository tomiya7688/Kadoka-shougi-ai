#pragma once

/* {
  "責務": "Anytime Policy + Value（#256）の中核を提供する。段階（fast policy、value検証、候補展開、深い探索、再評価など）を期限つきで順に実行し、期限時点の best-known move を返す。段階ごとの実測時間と順位反転を履歴に残し、次の判断の予測に使う",
  "依存": [
    "標準ライブラリのみ"
  ]
} */

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::anytime_policy {

/* {
  "責務": {
    "CandidateScore": "候補手の添字と、段階が付けた評価値（大きいほど良い）を表す"
  },
  "フィールド": {
    "move": "候補手の添字（呼び出し側の合法手の列における位置）",
    "score": "有限な評価値。同点は列の先頭が勝つ"
  }
} */
struct CandidateScore {
    std::size_t move;
    double score;
};

/* {
  "責務": {
    "StageContext": "段階が期限を確認するための情報を渡す"
  },
  "フィールド": {
    "expired": "期限を過ぎていれば true を返す関数。長い段階は繰り返しの中で呼ぶ"
  }
} */
struct StageContext {
    std::function<bool()> expired;
};

/* {
  "責務": {
    "StageOutput": "1段階の出力を表す"
  },
  "フィールド": {
    "completed": "段階が最後まで終わったら true。期限で途中で止めたら false",
    "scores": "候補手ごとの評価。空なら best-known を更新しない"
  },
  "補足": [
    "completed が false の scores は途中結果であり、完了した段階の結果より優先されない"
  ]
} */
struct StageOutput {
    bool completed;
    std::vector<CandidateScore> scores;
};

/* {
  "責務": {
    "AnytimeStage": "名前と実行関数で1段階を表す。段階の並びは実行順である"
  },
  "フィールド": {
    "name": "履歴と結果表示で使う段階名。同じ名前の段階は履歴を共有する",
    "run": "期限内に評価を行い StageOutput を返す関数"
  }
} */
struct AnytimeStage {
    std::string name;
    std::function<StageOutput(const StageContext&)> run;
};

/* {
  "責務": {
    "ClockFn": "現在時刻を返す関数。テストでは固定の時計を注入する"
  },
  "補足": [
    "空の関数なら std::chrono::steady_clock::now を使う"
  ]
} */
using ClockFn = std::function<std::chrono::steady_clock::time_point()>;

/* {
  "責務": {
    "AnytimeOptions": "1回の実行の期限と時計を指定する"
  },
  "フィールド": {
    "budget": "時間の上限。0以上",
    "now": "現在時刻の関数（空なら steady_clock）"
  }
} */
struct AnytimeOptions {
    std::chrono::microseconds budget{};
    ClockFn now{};
};

/* {
  "責務": {
    "StageStatus": "段階が完了・中断・省略のどれになったかを表す"
  },
  "補足": [
    "to_string の文字列は安定させる",
    "SkippedExpired は開始前に期限を過ぎていた場合",
    "SkippedPredicted は履歴の平均時間が残り時間を超えると予測された場合"
  ]
} */
enum class StageStatus : std::uint8_t {
    Completed,
    Interrupted,
    SkippedExpired,
    SkippedPredicted,
};

/* {
  "責務": {
    "BestSource": "返した best-known move の由来を表す"
  },
  "補足": [
    "Completed は完了した段階の最良、Partial は完了した段階が無く途中の段階の最良、Fallback は段階の評価が無く呼び出し側の既定手"
  ]
} */
enum class BestSource : std::uint8_t {
    Completed,
    Partial,
    Fallback,
};

/* {
  "責務": {
    "StageRecord": "1回の実行で段階ごとに何が起きたかを記録する"
  },
  "フィールド": {
    "name": "段階名",
    "status": "完了・中断・省略の別",
    "elapsed": "段階の実測時間（省略なら0）",
    "changed_best": "完了した段階の最良が、前の完了済みの最良と違えば true（順位反転）"
  }
} */
struct StageRecord {
    std::string name;
    StageStatus status;
    std::chrono::microseconds elapsed;
    bool changed_best;
};

/* {
  "責務": {
    "AnytimeResult": "期限時点の best-known move と、実行の記録を表す"
  },
  "フィールド": {
    "move": "返す候補手の添字。候補が1つも無く既定手も無ければ nullopt",
    "source": "move の由来",
    "stages": "段階ごとの記録（実行順）",
    "reversals": "この実行で起きた順位反転の回数",
    "elapsed": "実行全体の時間",
    "overran": "期限を過ぎてから戻ったら true（期限超過）"
  }
} */
struct AnytimeResult {
    std::optional<std::size_t> move;
    BestSource source;
    std::vector<StageRecord> stages;
    std::size_t reversals;
    std::chrono::microseconds elapsed;
    bool overran;
};

/* {
  "責務": {
    "StageHistory": "同じ名前の段階の過去の実測から、次の判断に使う値を保持する"
  },
  "フィールド": {
    "runs": "完了または中断した回数",
    "interruptions": "期限で中断した回数",
    "reversals": "完了時に最良が変わった回数",
    "ema_micros": "実測時間の指数移動平均（マイクロ秒）。予測に使う"
  },
  "補足": [
    "平滑化係数が大きいほど直近の実測を重く見る"
  ]
} */
struct StageHistory {
    std::size_t runs;
    std::size_t interruptions;
    std::size_t reversals;
    double ema_micros;
};

/* {
  "責務": {
    "AnytimeOrchestrator": "段階を期限つきで順に実行し、期限時点の best-known move を返す。履歴を保持して次の予測に使う"
  },
  "処理": [
    "段階を順に実行し、完了した段階の最良を best-known として更新する",
    "中断された段階の途中結果は、完了した段階が無いときだけ使う",
    "履歴の平均時間が残り時間を超える段階は実行せず省略する",
    "実行ごとに期限超過と順位反転を集計する"
  ],
  "フィールド": {
    "smoothing": "指数移動平均の平滑化係数（0より大きく1以下）",
    "histories": "段階名ごとの履歴",
    "calls": "実行回数",
    "overrun_calls": "期限超過した実行回数"
  },
  "補足": [
    "既定の平滑化係数 0.2 は直近約5回の実測を主に見るための値。学習品質の保証値ではない"
  ]
} */
class AnytimeOrchestrator {
  public:
    /* {
      "責務": "平滑化係数を指定して空の履歴で作る",
      "引数": {"smoothing": "0より大きく1以下の係数"},
      "エラー": ["係数が範囲外または非有限なら invalid_argument"]
    } */
    explicit AnytimeOrchestrator(double smoothing = 0.2);

    /* {
      "責務": "段階を期限内に実行し、期限時点の best-known move を返す",
      "処理": [
        "各段階の開始前に期限と履歴の予測を確認し、実行するか省略するかを決める",
        "完了した段階の最良を best-known とし、順位反転を数える",
        "中断された段階で止め、途中結果を Partial として保持する",
        "best-known が無ければ fallback を返す"
      ],
      "引数": {
        "stages": "実行順の段階の列",
        "options": "期限と時計",
        "fallback": "段階の評価が無いときの既定手（合法手の先頭など）"
      },
      "戻り値": "期限時点の best-known move と記録",
      "副作用": ["履歴と実行回数を更新する"],
      "エラー": [
        "budget が負、段階の run が空、評価値が非有限なら invalid_argument"
      ]
    } */
    AnytimeResult run(const std::vector<AnytimeStage>& stages, const AnytimeOptions& options,
                      std::optional<std::size_t> fallback);

    /* {
      "責務": "段階名の履歴を返す",
      "引数": {"name": "段階名"},
      "戻り値": "履歴。まだ実行されていなければ nullopt",
      "副作用": "なし"
    } */
    [[nodiscard]] std::optional<StageHistory> history(const std::string& name) const;

    /* {
      "責務": "期限超過率を返す",
      "処理": "期限超過した実行回数を実行回数で割る",
      "戻り値": "0から1の率。実行が無ければ 0",
      "副作用": "なし"
    } */
    [[nodiscard]] double overrun_rate() const;

    /* {
      "責務": "実行回数を返す",
      "戻り値": "run を呼んだ回数",
      "副作用": "なし"
    } */
    [[nodiscard]] std::size_t calls() const noexcept;

  private:
    double smoothing_;
    std::map<std::string, StageHistory> histories_;
    std::size_t calls_{0};
    std::size_t overrun_calls_{0};
};

/* {
  "責務": {
    "to_string": "段階の状態を安定した英字の文字列へ変換する"
  },
  "引数": {
    "status": "変換する状態"
  },
  "戻り値": {
    "text": "英字の名前（未知の値は unknown）"
  }
} */
[[nodiscard]] std::string_view to_string(StageStatus status) noexcept;

/* {
  "責務": {
    "to_string": "best-known move の由来を安定した英字の文字列へ変換する"
  },
  "引数": {
    "source": "変換する由来"
  },
  "戻り値": {
    "text": "英字の名前（未知の値は unknown）"
  }
} */
[[nodiscard]] std::string_view to_string(BestSource source) noexcept;

/* {
  "責務": {
    "StageKind": "段階の種類を表す。構成例の順（fast policy → value検証 → 候補展開 → 深い探索 → 再評価）に並ぶ。ensemble は再評価の一形態として扱い、別の種類にしない"
  },
  "補足": [
    "種類そのものは段階の実行関数を持たない。実行関数は学習済みモデルへの依存があるため、呼び出し側が AnytimeStage として与える"
  ]
} */
enum class StageKind : std::uint8_t {
    FastPolicy,
    CheapValueVerification,
    CandidateExpansion,
    DeeperSearch,
    ReEvaluation,
};

/* {
  "責務": {
    "to_string": "段階の種類を安定した英字の文字列へ変換する"
  },
  "引数": {
    "kind": "変換する段階の種類"
  },
  "戻り値": {
    "text": "英字の名前（未知の値は unknown）"
  }
} */
[[nodiscard]] std::string_view to_string(StageKind kind) noexcept;

/* {
  "責務": {
    "follows_reference_order": "段階の種類の列が、構成例の順に重複なく並んでいるかを判定する。段階を組む前の検査に使う"
  },
  "処理": [
    "各種類の順位（FastPolicy が最も小さい）が厳密に増えるかを確認する",
    "空の列と部分集合（一部の種類のみ）は順序に従うとみなす"
  ],
  "引数": {
    "kinds": "判定する段階の種類の列（実行順）"
  },
  "戻り値": {
    "ordered": "構成例の順に重複なく並んでいれば true"
  },
  "副作用": "なし"
} */
[[nodiscard]] bool follows_reference_order(const std::vector<StageKind>& kinds) noexcept;

/* {
  "責務": {
    "BandObservation": "1回の実行の予算と結果を組にし、予算帯ごとの集計の入力にする"
  },
  "フィールド": {
    "budget": "この実行に与えた時間予算",
    "result": "AnytimeOrchestrator::run の戻り値"
  }
} */
struct BandObservation {
    std::chrono::microseconds budget;
    AnytimeResult result;
};

/* {
  "責務": {
    "BandSummary": "1つの予算帯について、実行の期限超過・由来・順位反転を集計した結果を表す"
  },
  "フィールド": {
    "budget": "集計した予算帯の時間予算",
    "runs": "この予算帯の実行回数",
    "overrun_runs": "期限を過ぎてから戻った実行回数",
    "overrun_rate": "期限超過率（overrun_runs / runs。runs が0なら 0）",
    "completed_runs": "best-known が完了段階の最良だった実行回数",
    "partial_runs": "best-known が途中結果だった実行回数",
    "fallback_runs": "best-known が既定手だった実行回数",
    "reversals": "この予算帯の実行で起きた順位反転の総数"
  },
  "補足": [
    "棋力は対局結果が必要なため、この集計には含めない（対局ベンチマークの依存）"
  ]
} */
struct BandSummary {
    std::chrono::microseconds budget;
    std::size_t runs;
    std::size_t overrun_runs;
    double overrun_rate;
    std::size_t completed_runs;
    std::size_t partial_runs;
    std::size_t fallback_runs;
    std::size_t reversals;
};

/* {
  "責務": {
    "default_budget_bands": "Anytime の既定の予算帯（1ms、10ms、100ms、1s）を返す。Issue #256 の記載の値"
  },
  "戻り値": {
    "budgets": "昇順の予算の列"
  },
  "副作用": "なし"
} */
[[nodiscard]] std::vector<std::chrono::microseconds> default_budget_bands();

/* {
  "責務": {
    "summarize_by_band": "予算帯ごとに実行結果を集計する。期限超過率と、各実行の由来（完了・途中・既定）と順位反転を数える"
  },
  "処理": [
    "budgets の各予算について、予算が一致する観測だけを集計する",
    "観測が無い予算帯は runs が0の集計として返す",
    "期限超過率は overrun_runs を runs で割り、runs が0なら0とする"
  ],
  "引数": {
    "observations": "実行ごとの予算と結果の列",
    "budgets": "集計する予算帯の列（この順で結果を返す）"
  },
  "戻り値": {
    "summaries": "予算帯ごとの集計（budgets と同じ順）"
  },
  "副作用": "なし",
  "エラー": [
    "budgets または observations の予算が負なら invalid_argument"
  ]
} */
[[nodiscard]] std::vector<BandSummary> summarize_by_band(const std::vector<BandObservation>& observations,
                                                         const std::vector<std::chrono::microseconds>& budgets);

} /* namespace kadoka::anytime_policy */
