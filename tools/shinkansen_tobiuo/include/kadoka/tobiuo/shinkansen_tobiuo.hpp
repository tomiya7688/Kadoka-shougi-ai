#pragma once

// {
//   責務: [新幹線トビウオ: 自分の次回以降の意思決定コストを下げる根手選択・ComputeBank・先読みキャッシュ・Registry個体を提供する（Issue #327）],
//   依存: [kadoka_shogi_core（合法手・局面遷移・終局判定）] [kadoka_shogi_alpha_beta（評価関数）] [kadoka_shogi_best_manifest（競技個体）]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::tobiuo {

// 公式AIのRegistry ID（Issue #327）
inline constexpr std::string_view kShinkansenTobiuoId = "shinkansen_tobiuo";

// 名前なし Pure / Reference の Registry ID（Issue #317 の候補）
inline constexpr std::string_view kPureSelfComplexityMinimizerId = "pure_self_complexity_minimizer_v1";
inline constexpr std::string_view kPureDecisionCompressionSelectorId = "pure_decision_compression_selector_v1";
inline constexpr std::string_view kPureComputeConservingSearchId = "pure_compute_conserving_search_v1";

/*
{
  "責務": { "TobiuoVariant": "公式 AI と Pure / Reference の版の違いを表す。公式以外は時間・先読み・キャッシュの機構を使わない" },
  "補足": [
    "Official は ComputeBank、臨界局面の深読み、先読みキャッシュ、複雑さの予測を使う",
    "Pure 系は、安全帯の中で単純な SelfComplexity の proxy を最小化するだけの基準個体"
  ]
}
*/
enum class TobiuoVariant : std::uint8_t {
    Official,
    PureSelfComplexityMinimizer,
    PureDecisionCompressionSelector,
    PureComputeConservingSearch,
};

/*
{
  "責務": { "TobiuoConfig": "新幹線トビウオの設定値を保持する。すべて暫定値で、Issue #327 の実測後に変える" },
  "フィールド": {
    "seed": "同点の候補を選ぶ時の回転開始位置に使う乱数 seed（#327 仮）",
    "strength_tolerance_cp": "安全帯の幅。最良値からこの値以内の根手だけを候補にする（#327 仮）",
    "width_tolerance_cp": "候補幅を数える時の、次の自分の手番での最良値からの許容幅（#327 仮）",
    "fast_gap_cp": "Fast Exit に必要な最良手と次善手の評価差（#327 仮）",
    "shock_cp": "相手の応手で最良の自分の評価が下がる幅。戦術警報の判定に使う（#327 仮）",
    "normal_node_budget": "通常探索の葉評価の上限。ComputeBank の基準消費量にもなる（#327 仮）",
    "critical_extra_budget": "臨界局面で ComputeBank から引き出せる深読みの葉評価の上限（#327 仮）",
    "bank_reserve_floor": "ComputeBank の時間予備の下限。この量は引き出さない（#327 仮）",
    "refine_top_k": "臨界局面で深読みする上位根手の数（#327 仮）",
    "shock_width_threshold": "相手の逸脱後の自分の候補幅がこの値以上なら複雑さの衝撃とみなす（#327 仮）",
    "cache_capacity": "先読みキャッシュの最大件数（#327 仮）",
    "future_discount": "数手先の費用の割引率。次の手番の合法手数の項と、k 手番先の費用の両方に使う（#327 仮）",
    "future_horizon": "費用を予測する自分の手番の数。1 なら次の手番だけ（#327 仮）",
    "weight_width": "予測式の候補幅の重み（#327 仮。学習前の固定値）",
    "weight_branch": "予測式の次の手番の合法手数の重み（#327 仮。学習前の固定値）",
    "weight_gap": "予測式の候補の差の重み（#327 仮。学習前の固定値）",
    "bias": "予測式の定数項（#327 仮）"
  }
}
*/
struct TobiuoConfig {
    std::uint64_t seed = 0;                       // #327 仮
    int strength_tolerance_cp = 100;              // #327 仮
    int width_tolerance_cp = 100;                 // #327 仮
    int fast_gap_cp = 300;                        // #327 仮
    int shock_cp = 300;                           // #327 仮
    std::uint64_t normal_node_budget = 60000;     // #327 仮
    std::uint64_t critical_extra_budget = 150000; // #327 仮
    std::uint64_t bank_reserve_floor = 2000;      // #327 仮
    std::size_t refine_top_k = 2;                 // #327 仮
    std::size_t shock_width_threshold = 6;        // #327 仮
    std::size_t cache_capacity = 256;             // #327 仮
    double future_discount = 0.5;                 // #327 仮
    std::size_t future_horizon = 2;               // #327 仮
    double weight_width = 1.0;                    // #327 仮
    double weight_branch = 0.05;                  // #327 仮
    double weight_gap = 0.5;                      // #327 仮
    double bias = 0.0;                            // #327 仮
};

/*
{
  "責務": { "SelfComplexityFeatures": "根手ごとに、次の自分の手番の候補集合の形を数値にして保持する" },
  "フィールド": {
    "value": "根手の評価（手番側の視点。相手の応手を最悪とした3手先の値）",
    "expected_width": "相手の応手ごとに、次の自分の手番で最良から許容幅以内にある候補数の平均",
    "expected_branch": "相手の応手ごとの、次の自分の手番の合法手数の平均",
    "expected_gap": "相手の応手ごとの、次の自分の最良手と次善手の評価差の平均（上限で丸める）",
    "replies": "相手の合法手数"
  },
  "補足": ["replies が 0 の時、他の値は 0 とする"]
}
*/
struct SelfComplexityFeatures {
    int value = 0;
    double expected_width = 0.0;
    double expected_branch = 0.0;
    double expected_gap = 0.0;
    std::size_t replies = 0;
};

/*
{
  "責務": { "SafeCandidate": "安全帯の選択に渡す、根手ごとの値と予測複雑さの組" },
  "フィールド": {
    "index": "根の合法手の一覧での位置",
    "value": "根手の評価（手番側の視点）",
    "complexity": "予測した自分の将来の意思決定コスト（小さいほど単純）"
  }
}
*/
struct SafeCandidate {
    std::size_t index = 0;
    int value = 0;
    double complexity = 0.0;
};

/*
{
  "責務": { "predict_self_complexity": "候補の特徴量から、自分の将来の意思決定コストを予測する（小さいほど単純）" },
  "処理": [
    "公式は候補幅・次の手番の合法手数の割引・候補差の重み付き和にバイアスを足す",
    "Pure 系は版ごとに定めた単純な proxy だけを使う"
  ],
  "引数": {
    "features": "根手の候補集合の特徴量",
    "config": "重みと割引率の設定",
    "variant": "公式または Pure 系の版"
  },
  "戻り値": { "complexity": "予測した将来の自分の意思決定コスト" },
  "副作用": {},
  "エラー": {},
  "補足": ["既定の重みは固定値。教師標本からの学習は shinkansen_tobiuo_learning.hpp を使う"]
}
*/
double predict_self_complexity(const SelfComplexityFeatures& features, const TobiuoConfig& config,
                               TobiuoVariant variant);

/*
{
  "責務": { "discounted_future_cost": "自分の手番ごとの費用を割引して合計し、将来の計算費用（Future Compute Cost）を返す" },
  "処理": ["k 番目（0 始まり）の費用に discount の k 乗を掛けて足す"],
  "引数": {
    "costs": "近い手番から順に並べた費用",
    "discount": "割引率（0 以上 1 以下）"
  },
  "戻り値": { "cost": "割引した合計。空なら 0" },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] double discounted_future_cost(const std::vector<double>& costs, double discount);

/*
{
  "責務": { "select_simplest_safe": "値が最良から許容幅以内の候補の中で、予測複雑さが最小のものの位置を返す" },
  "処理": [
    "最良値を求め、最良値 - 許容幅以上の候補を安全帯とする",
    "安全帯の中で複雑さが最小の候補を選ぶ。同点は seed で決まる順で先のものを選ぶ"
  ],
  "引数": {
    "candidates": "根手の値と複雑さの一覧",
    "tolerance_cp": "安全帯の幅",
    "seed": "同点の順序を回す seed"
  },
  "戻り値": { "position": "選んだ候補の candidates 内の位置。候補が無ければ空" },
  "副作用": {},
  "エラー": {},
  "補足": ["強さの制約を破る手は、複雑さが小さくても選ばない"]
}
*/
std::optional<std::size_t> select_simplest_safe(const std::vector<SafeCandidate>& candidates, int tolerance_cp,
                                                std::uint64_t seed);

/*
{
  "責務": { "is_critical_position": "局面が臨界（深読みが必要）かを判定する" },
  "処理": [
    "王手を受けている、最良と次善の差が強さの許容幅未満、または戦術警報がある時は臨界とする"
  ],
  "引数": {
    "gap_cp": "最良と次善の評価差",
    "tactical_alarms": "相手の応手で評価が shock_cp 以上下がる数",
    "in_check": "手番側が王手を受けているか",
    "config": "許容幅の設定"
  },
  "戻り値": { "critical": "臨界なら true" },
  "副作用": {},
  "エラー": {}
}
*/
bool is_critical_position(int gap_cp, std::size_t tactical_alarms, bool in_check, const TobiuoConfig& config);

/*
{
  "責務": { "is_fast_confident": "軽い確認で即指しの信頼が十分かを判定する（Fast Confidence）" },
  "処理": [
    "臨界ならば false",
    "最良と次善の差が fast_gap_cp 以上ならば true"
  ],
  "引数": {
    "gap_cp": "最良と次善の評価差",
    "tactical_alarms": "戦術警報の数",
    "in_check": "王手を受けているか",
    "config": "設定"
  },
  "戻り値": { "fast": "即指しの信頼が十分なら true" },
  "副作用": {},
  "エラー": {}
}
*/
bool is_fast_confident(int gap_cp, std::size_t tactical_alarms, bool in_check, const TobiuoConfig& config);

/*
{
  "責務": { "ComputeBank": "基準の探索費用より節約した葉評価の数を時間予備として貯め、臨界局面へ引き出す" },
  "フィールド": {
    "balance_": "貯めている葉評価の総数",
    "reserve_floor_": "引き出さずに残す下限"
  },
  "補足": ["引き出せる量は balance - reserve_floor で、下限を下回らない"]
}
*/
class ComputeBank {
  public:
    // {
    //   "責務": { "ComputeBank": "予備の下限を設定して空の銀行を作る" },
    //   "引数": { "reserve_floor": "引き出さずに残す下限" },
    //   "副作用": {},
    //   "エラー": {}
    // }
    explicit ComputeBank(std::uint64_t reserve_floor);

    // {
    //   "責務": { "deposit": "節約した葉評価の数を貯める" },
    //   "引数": { "amount": "貯める数" },
    //   "副作用": { "balance_": "増える" },
    //   "エラー": {}
    // }
    void deposit(std::uint64_t amount);

    // {
    //   "責務": { "withdraw": "下限を残せる範囲で、要求された数まで引き出す" },
    //   "引数": { "request": "引き出したい数" },
    //   "戻り値": { "amount": "実際に引き出した数（0 以上 request 以下）" },
    //   "副作用": { "balance_": "引き出した分だけ減る" },
    //   "エラー": {}
    // }
    std::uint64_t withdraw(std::uint64_t request);

    // {
    //   "責務": { "available": "今引き出せる数（balance - reserve_floor）を返す" },
    //   "戻り値": { "amount": "引き出せる数。0 以上" },
    //   "副作用": {},
    //   "エラー": {}
    // }
    [[nodiscard]] std::uint64_t available() const;

    // {
    //   "責務": { "balance": "貯めている総数を返す" },
    //   "戻り値": { "balance": "貯めている数" },
    //   "副作用": {},
    //   "エラー": {}
    // }
    [[nodiscard]] std::uint64_t balance() const;

  private:
    std::uint64_t balance_{0};
    std::uint64_t reserve_floor_{0};
};

/*
{
  "責務": { "PreparedLineCache": "予想した相手の応手の後の局面と、そこで指す手を保持する先読みキャッシュ" },
  "フィールド": {
    "capacity_": "保持する最大件数",
    "entries_": "局面の SFEN から、指す手と予測した候補幅への対応"
  },
  "補足": ["件数が上限を超えたら、最も古い（SFEN の順で先頭の）件を捨てる"]
}
*/
class PreparedLineCache {
  public:
    struct Entry {
        shogi::Move move{};
        std::size_t predicted_width = 0;
    };

    // {
    //   "責務": { "PreparedLineCache": "件数の上限を設定して空のキャッシュを作る" },
    //   "引数": { "capacity": "保持する最大件数（0 なら保持しない）" },
    //   "副作用": {},
    //   "エラー": {}
    // }
    explicit PreparedLineCache(std::size_t capacity);

    // {
    //   "責務": { "store": "局面の SFEN に、指す手と予測した候補幅を登録する" },
    //   "引数": { "key": "局面の SFEN", "entry": "登録する値" },
    //   "副作用": { "entries_": "件数が増え、上限を超えれば先頭を捨てる" },
    //   "エラー": {}
    // }
    void store(const std::string& key, const Entry& entry);

    // {
    //   "責務": { "lookup": "局面の SFEN に対応する先読みを返す" },
    //   "引数": { "key": "局面の SFEN" },
    //   "戻り値": { "entry": "登録があれば値、無ければ空" },
    //   "副作用": {},
    //   "エラー": {}
    // }
    [[nodiscard]] std::optional<Entry> lookup(const std::string& key) const;

    // {
    //   "責務": { "clear": "保持している先読みをすべて捨てる" },
    //   "副作用": { "entries_": "空になる" },
    //   "エラー": {}
    // }
    void clear();

    // {
    //   "責務": { "size": "保持している件数を返す" },
    //   "戻り値": { "size": "件数" },
    //   "副作用": {},
    //   "エラー": {}
    // }
    [[nodiscard]] std::size_t size() const;

  private:
    std::size_t capacity_{0};
    std::map<std::string, Entry> entries_{};
};

/*
{
  "責務": { "TobiuoFailure": "新幹線トビウオの失敗類型（検証で付ける名前の一覧）" },
  "補足": ["対局記録からの自動分類は shinkansen_tobiuo_telemetry.hpp の classify_tobiuo_failures が行う"]
}
*/
enum class TobiuoFailure : std::uint8_t {
    FastLoss,
    FalseSimple,
    FutureComplexityBomb,
    OverSimplification,
    ClockHoarding,
    BankUnused,
    BadInvestment,
    MazeCaptured,
    CacheTrap,
    DrawSimplification,
    EngineSpecificOverfit,
};

// {
//   責務: [tobiuo_failure_name: 失敗類型の固定名を返す],
//   引数: [failure: 失敗類型],
//   戻り値: [name: 固定名（FAST_LOSS など）],
//   処理: [1: 類型ごとの名前を返す]
// }
[[nodiscard]] std::string_view tobiuo_failure_name(TobiuoFailure failure);

/*
{
  "責務": { "OfficialManifest": "公式AI manifest の最小要素を保持する" },
  "フィールド": {
    "name": "表示名（新幹線トビウオ）",
    "id": "Registry ID",
    "version": "版",
    "issue": "設計の Issue 番号"
  }
}
*/
struct OfficialManifest {
    std::string name;
    std::string id;
    std::string version;
    std::string issue;
};

// {
//   責務: [official_manifest: 公式AI 新幹線トビウオの manifest を返す],
//   戻り値: [manifest: 名前・ID・版・Issue番号],
//   処理: [1: 固定の値を詰める]
// }
[[nodiscard]] OfficialManifest official_manifest();

/*
{
  "責務": { "MoveTrace": "1 回の探索の判断と消費を保持する（テレメトリと失敗分類の入力）" },
  "フィールド": {
    "nodes": "使った葉評価の数",
    "normal_budget": "この手の基準予算",
    "bank_balance": "探索後の ComputeBank の残高",
    "bank_available": "深読みを決めた時点で引き出せた量",
    "bank_withdrawn": "深読みへ引き出した量",
    "value": "選んだ手の値（手番側の視点。searched が false なら無効）",
    "best_value": "読んだ根手の最良値（searched が false なら無効）",
    "gap": "最良と次善の差",
    "alarms": "戦術警報の数",
    "candidates": "読み切れた根手の数",
    "expected_width": "選んだ手の次の自分の手番の候補幅の予測",
    "complexity": "選んだ手の予測複雑さ（将来費用の合計）",
    "depth": "読んだ手数",
    "searched": "根手を読んで値を得たか",
    "critical": "臨界局面と判定したか",
    "shock": "複雑さの衝撃と判定したか",
    "prepared_hit": "先読みの手を即指ししたか",
    "fallback": "読み切れず fallback の手を返したか"
  }
}
*/
struct MoveTrace {
    std::uint64_t nodes = 0;
    std::uint64_t normal_budget = 0;
    std::uint64_t bank_balance = 0;
    std::uint64_t bank_available = 0;
    std::uint64_t bank_withdrawn = 0;
    int value = 0;
    int best_value = 0;
    int gap = 0;
    std::size_t alarms = 0;
    std::size_t candidates = 0;
    double expected_width = 0.0;
    double complexity = 0.0;
    unsigned depth = 0;
    bool searched = false;
    bool critical = false;
    bool shock = false;
    bool prepared_hit = false;
    bool fallback = false;
};

/*
{
  "責務": { "ShinkansenTobiuoEngine": "自分の次回以降の意思決定コストを下げる根手を選ぶ Engine。合法手・終局・千日手は Core に従う" },
  "処理": [
    "合法手が無ければ詰みの結果を返し、1手なら即座にその手を返す",
    "相手の応手ごとに次の自分の手番の候補幅を数え、各根手の3手先の値と予測複雑さを求める",
    "Official は予想の進行に沿って future_horizon 手番先までの費用を割引して足す",
    "安全帯の中で予測複雑さが最小の根手を選ぶ",
    "Official では、先読みキャッシュの一致時は即指し、臨界局面は ComputeBank から引き出して上位根手を4手先まで読む"
  ],
  "フィールド": {
    "config_": "設定（構築時に固定）",
    "variant_": "公式または Pure 系の版",
    "bank_": "時間予備の銀行（Official のみ使う）",
    "cache_": "先読みキャッシュ（Official のみ使う）",
    "last_expected_": "前回の探索で予想した相手の応手後の局面の SFEN が有るか",
    "trace_": "対局内の探索ごとの記録"
  },
  "補足": [
    "時間切れ・中断・予算切れでも、評価が完了した候補か合法手の先頭を返す",
    "履歴は使わない（千日手は Core の裁定に任せる）"
  ]
}
*/
class ShinkansenTobiuoEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // {
    //   "責務": { "ShinkansenTobiuoEngine": "設定と版を保持して探索器を作る" },
    //   "引数": { "config": "設定", "variant": "公式または Pure 系の版" },
    //   "副作用": {},
    //   "エラー": { "std::invalid_argument": "normal_node_budget・refine_top_k・cache_capacity が不正（0 以下）、または割引率が 0 以上 1 以下でない" }
    // }
    explicit ShinkansenTobiuoEngine(TobiuoConfig config = {}, TobiuoVariant variant = TobiuoVariant::Official);

    // {
    //   "責務": { "name": "Engine の表示名（版の Registry ID）を返す" },
    //   "戻り値": { "name": "版の Registry ID" },
    //   "副作用": {},
    //   "エラー": {}
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   "責務": { "search": "局面の根手を、自分の将来の意思決定コストを下げる基準で選ぶ" },
    //   "処理": [
    //     "合法手を生成し、無ければ詰みの結果、1手なら即座にその手を返す",
    //     "Official は先読みキャッシュの一致を確認し、一致すれば即指しする",
    //     "通常の3手先の探索で各根手の値と予測複雑さを求める",
    //     "Official は臨界局面（または相手の逸脱による複雑さの衝撃）で ComputeBank から引き出して上位根手を4手先まで読む",
    //     "安全帯の中で予測複雑さが最小の根手を選び、先読みを登録する"
    //   ],
    //   "引数": { "position": "探索する局面（変更しない）", "limits": "時間・ノード・深さの制限。node_limit があれば深読みしない" },
    //   "戻り値": { "result": "選んだ合法手、評価値（手番側の視点）、使った葉評価の数、深さ、停止理由の説明" },
    //   "副作用": { "bank_": "節約と引き出しで変わる", "cache_": "選んだ手の先読みで入れ替わる" },
    //   "エラー": {}
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    // {
    //   "責務": { "bank": "時間予備の残高を返す（テレメトリ用）" },
    //   "戻り値": { "balance": "ComputeBank の残高" },
    //   "副作用": {},
    //   "エラー": {}
    // }
    [[nodiscard]] std::uint64_t bank_balance() const;

    // {
    //   "責務": { "new_game": "次の対局のために、ComputeBank・先読みキャッシュ・記録を初期化する" },
    //   "副作用": { "bank_": "空になる", "cache_": "空になる", "trace_": "空になる" },
    //   "エラー": {}
    // }
    void new_game();

    // {
    //   "責務": { "trace": "対局内の探索ごとの記録を返す" },
    //   "戻り値": { "trace": "古い順の記録" },
    //   "副作用": {},
    //   "エラー": {}
    // }
    [[nodiscard]] const std::vector<MoveTrace>& trace() const;

  private:
    TobiuoConfig config_;
    TobiuoVariant variant_;
    ComputeBank bank_;
    PreparedLineCache cache_;
    bool last_expected_{false};
    std::vector<MoveTrace> trace_{};
};

// {
//   責務: [make_shinkansen_tobiuo_participant: 版と設定から Registry に登録する競技個体を作る],
//   引数: [config: 設定] [variant: 公式または Pure 系の版],
//   戻り値: [participant: family・model・設定 hash と ID を設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] kadoka::best::Participant
make_shinkansen_tobiuo_participant(const TobiuoConfig& config = {}, TobiuoVariant variant = TobiuoVariant::Official);

// {
//   責務: [register_shinkansen_tobiuo_participant: 個体を作って ParticipantRegistry へ登録する],
//   引数: [registry: 登録先の Registry] [config: 設定] [variant: 版],
//   戻り値: [participant: 登録した個体],
//   副作用: [registry へ個体を追加する],
//   エラー: [同じIDが登録済みなら std::invalid_argument]
// }
kadoka::best::Participant register_shinkansen_tobiuo_participant(kadoka::best::ParticipantRegistry& registry,
                                                                 const TobiuoConfig& config = {},
                                                                 TobiuoVariant variant = TobiuoVariant::Official);

} // namespace kadoka::tobiuo
