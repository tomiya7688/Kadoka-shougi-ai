#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::runtime {

/*
{
  "責務": "ボウケンシャA の資源経済で使う設定値をまとめる（Issue #394）",
  "フィールド": {
    "mp_max": "MP の上限。仮の初期値 1000（HUD 例に合わせる）。#394",
    "ms_per_mp": "1 MP に対応する実時間（ミリ秒）。仮の初期値 10。実測で校正する。#394",
    "safety_margin": "安全余裕。持ち時間からこの量を常に残す。仮の初期値 200ms。#394",
    "expected_total_plies": "対局全体の想定手数（片側ではなく両者の手数）。仮の初期値 160。#394",
    "reserve_start_fraction": "序盤の目標予約割合（MP_max に対する比）。仮の初期値 0.6。#394",
    "reserve_floor_fraction": "終盤の目標予約割合の下限。仮の初期値 0.1。#394",
    "reserve_decay_per_ply": "手数ごとに目標予約割合を下げる量。仮の初期値 0.005。#394",
    "hp_max": "HP の上限。仮の初期値 100（HUD 例に合わせる）。#394",
    "hp_eval_scale_cp": "評価値から HP へ写す logistic の尺度（センチポーン）。仮の初期値 600。#394",
    "crisis_hp_threshold": "この HP 以下で CRISIS とする。仮の初期値 30。#394",
    "crisis_delta_hp_threshold": "この HP 変化量以下で CRISIS とする（負の値）。仮の初期値 -20。#394",
    "uncertainty_threshold": "この不確実性以上で CRISIS とする（0 から 1）。仮の初期値 0.5。#394",
    "close_candidate_gap_cp": "上位候補の評価差がこの値以下なら候補が拮抗とみなす。仮の初期値 30。#394",
    "max_skill_chain": "一手で発動できる Skill の上限数（Normal Attack は数えない）。仮の初期値 2。#394",
    "all_in_turns_remaining": "残り手数がこの値以下の OPPORTUNITY で All In を許可する。仮の初期値 3。#394",
    "wasted_mana_remaining_fraction": "終局時に残った MP の割合（MP_max に対する比）がこの値を超えたら WASTED_MANA とする。仮の初期値 0.5。#394",
    "activation_gain_threshold_cp": "発動後の評価値の改善（センチポーン）がこの値以上なら発動が成功したとみなす。仮の初期値 30。#394"
  }
}
*/
struct EconomyConfig {
    double mp_max{1000.0};
    double ms_per_mp{10.0};
    std::chrono::milliseconds safety_margin{200};
    int expected_total_plies{160};
    double reserve_start_fraction{0.6};
    double reserve_floor_fraction{0.1};
    double reserve_decay_per_ply{0.005};
    double hp_max{100.0};
    double hp_eval_scale_cp{600.0};
    double crisis_hp_threshold{30.0};
    double crisis_delta_hp_threshold{-20.0};
    double uncertainty_threshold{0.5};
    double close_candidate_gap_cp{30.0};
    int max_skill_chain{2};
    int all_in_turns_remaining{3};
    double wasted_mana_remaining_fraction{0.5}; // 仮の初期値。#394
    int activation_gain_threshold_cp{30};       // 仮の初期値。#394
};

/*
{
  "責務": "資源経済の判断に使う対局時計の種類を表す",
  "フィールド": {
    "SuddenDeath": "持ち時間だけを使う。増分も秒読みもない",
    "Increment": "持ち時間に一手ごとの増分が加わる",
    "Byoyomi": "持ち時間の後に毎手更新される秒読みがある",
    "Unlimited": "時間制限がない。MP 制約を無効化する"
  }
}
*/
enum class EconomyTimeControl : std::uint8_t {
    SuddenDeath,
    Increment,
    Byoyomi,
    Unlimited,
};

/*
{
  "責務": "資源経済の判断に使う時計の状態を表す",
  "フィールド": {
    "control": "時間制御の種類",
    "remaining_main": "残りの持ち時間",
    "increment": "一手ごとの増分。Increment の時だけ使う",
    "byoyomi": "一手ごとの秒読み。Byoyomi の時だけ使う",
    "estimated_turns_remaining": "自分の残り手数の予測。1 未満は 1 として扱う"
  }
}
*/
struct ClockState {
    EconomyTimeControl control{EconomyTimeControl::SuddenDeath};
    std::chrono::milliseconds remaining_main{0};
    std::chrono::milliseconds increment{0};
    std::chrono::milliseconds byoyomi{0};
    int estimated_turns_remaining{1};
};

/*
{
  "責務": "1 手あたりの HP を評価値から写す（HP は評価値の別名ではなく正規化した状態量）",
  "処理": "forced_mate_against なら 0。それ以外は hp_max / (1 + exp(-eval_cp / hp_eval_scale_cp)) を [0, hp_max] に収めて返す",
  "引数": {
    "eval_cp": "AI 自身の評価値（センチポーン、自分側が正）",
    "forced_mate_against": "自分側が詰まされる読みが確定しているか",
    "config": "資源経済の設定値"
  },
  "戻り値": "HP。0 以上 hp_max 以下",
  "エラー": "hp_eval_scale_cp が 0 以下、または hp_max が 0 以下の場合は std::invalid_argument"
}
*/
[[nodiscard]] double hp_from_eval(int eval_cp, bool forced_mate_against, const EconomyConfig& config);

/*
{
  "責務": "時計の状態から、この一手に使ってよい実時間の目安を求める",
  "処理": "Unlimited は nullopt。SuddenDeath は (持ち時間 - 安全余裕) / 手数。Increment は それに増分を加える。Byoyomi は持ち時間が残っていれば同様に秒読みを加え、残っていなければ 秒読み - 安全余裕 とする。結果は 0 以上に丸める",
  "引数": {
    "clock": "時計の状態",
    "config": "資源経済の設定値"
  },
  "戻り値": "一手の実時間の目安。時間制限がない時は nullopt",
  "補足": "増分と秒読みは毎手入る前提の再生可能な収入として扱う"
}
*/
[[nodiscard]] std::optional<std::chrono::milliseconds> usable_think_time(const ClockState& clock,
                                                                         const EconomyConfig& config);

/*
{
  "責務": "この手に実際に計上できる時間の上限（HardClockGuard の基準）を求める",
  "処理": "Unlimited は nullopt。それ以外は 持ち時間 - 安全余裕 を基本とし、Byoyomi では秒読みも加える。0 未満は 0 にする。増分は収入として数えない",
  "引数": {
    "clock": "時計の状態",
    "config": "資源経済の設定値"
  },
  "戻り値": "この手で使える実時間の上限。時間制限がない時は nullopt"
}
*/
[[nodiscard]] std::optional<std::chrono::milliseconds> hard_turn_limit(const ClockState& clock,
                                                                       const EconomyConfig& config);

/*
{
  "責務": "MP の予約プールを表す（残量・上限・手ごとの収入）",
  "フィールド": {
    "mp": "現在の残量",
    "max_mp": "上限",
    "income_per_turn": "一手ごとに加わる再生可能な MP"
  },
  "補足": "spend は残量が足りない時に変更せず false を返す。refund は上限を超えない"
}
*/
struct MpReserve {
    double mp{0.0};
    double max_mp{0.0};
    double income_per_turn{0.0};

    /*
    {
      "責務": "指定量の MP を残量から引けるかを調べる",
      "引数": {"amount": "消費したい MP。0 以上"},
      "戻り値": "残量以下なら true"
    }
    */
    [[nodiscard]] bool can_spend(double amount) const noexcept;

    /*
    {
      "責務": "MP を残量から消費する",
      "処理": "can_spend が true の時だけ残量を減らす",
      "引数": {"amount": "消費する MP。0 以上"},
      "戻り値": "消費できたら true。残量不足なら false で残量は変えない"
    }
    */
    [[nodiscard]] bool spend(double amount) noexcept;

    /*
    {
      "責務": "未使用の MP を残量へ戻す",
      "処理": "残量を増やすが max_mp を超えない",
      "引数": {"amount": "戻す MP。0 以上"},
      "戻り値": "なし"
    }
    */
    void refund(double amount) noexcept;

    /*
    {
      "責務": "一手分の収入を残量へ加える",
      "処理": "income_per_turn を加えて max_mp で頭打ちにする",
      "戻り値": "なし"
    }
    */
    void add_income() noexcept;
};

/*
{
  "責務": "時計の状態から MP の予約プールを作る（MP は実時間の残予算に裏付けられる）",
  "処理": "Unlimited は mp = max_mp, 収入 0。それ以外は (持ち時間 - 安全余裕) / ms_per_mp を [0, max_mp] に収める。一手あたりの収入は Increment では増分、Byoyomi では秒読みを ms_per_mp で換算した値",
  "引数": {
    "clock": "時計の状態",
    "config": "資源経済の設定値"
  },
  "戻り値": "予約プール",
  "補足": "将来の収入は含めず、手ごとに MpReserve::add_income で加える。Unlimited は MP 制約の無効化を表す。ms_per_mp が 0 以下なら std::invalid_argument"
}
*/
[[nodiscard]] MpReserve make_mp_reserve(const ClockState& clock, const EconomyConfig& config);

/*
{
  "責務": "実測した Skill の MP と実時間の組を表す（MP と実時間の校正に使う）",
  "フィールド": {
    "mp": "計上した MP",
    "actual": "実際に使った時間"
  }
}
*/
struct CostObservation {
    double mp{0.0};
    std::chrono::milliseconds actual{0};
};

/*
{
  "責務": "実測から 1 MP あたりのミリ秒を校正する",
  "処理": "mp が正の観測だけを集め、合計時間 / 合計 MP を返す。観測がなければ fallback を返す",
  "引数": {
    "observations": "実測の組の一覧",
    "fallback": "観測がない時に使う値。正の値であること"
  },
  "戻り値": "1 MP あたりのミリ秒",
  "エラー": "fallback が 0 以下の場合は std::invalid_argument"
}
*/
[[nodiscard]] double calibrate_ms_per_mp(const std::vector<CostObservation>& observations, double fallback);

/*
{
  "責務": "手数に応じた目標予約量（TargetReserve）を求める",
  "処理": "割合 = reserve_start_fraction - reserve_decay_per_ply * ply を reserve_floor_fraction 以上 reserve_start_fraction 以下に収め、max_mp を掛ける",
  "引数": {
    "ply": "現在の手数。負の値は 0 として扱う",
    "config": "資源経済の設定値"
  },
  "戻り値": "目標予約量（MP）"
}
*/
[[nodiscard]] double target_reserve_mp(int ply, const EconomyConfig& config);

/*
{
  "責務": "今の局面が通常・危機・好機のどれかを表す",
  "フィールド": {
    "Normal": "通常。Skill を積極的に使わない",
    "Crisis": "HP 低下、HP の急落、不確実性の高さのいずれか",
    "Opportunity": "詰みの兆候、または決定的な利得がある"
  }
}
*/
enum class SituationFlag : std::uint8_t {
    Normal,
    Crisis,
    Opportunity,
};

/*
{
  "責務": "状況判定の入力を表す",
  "フィールド": {
    "hp": "現在の HP",
    "delta_hp": "HP の変化量（現在 - 前の手）",
    "uncertainty": "評価の不確実性（0 から 1）",
    "mate_signal": "詰みの兆候があるか",
    "decisive_gain": "決定的な利得があるか"
  }
}
*/
struct SituationInput {
    double hp{0.0};
    double delta_hp{0.0};
    double uncertainty{0.0};
    bool mate_signal{false};
    bool decisive_gain{false};
};

/*
{
  "責務": "状況が CRISIS か OPPORTUNITY かを判定する（TargetReserve の破棄条件に使う）",
  "処理": "mate_signal または decisive_gain なら Opportunity。それ以外で hp <= crisis_hp_threshold、delta_hp <= crisis_delta_hp_threshold、uncertainty >= uncertainty_threshold のいずれかなら Crisis。どちらでもなければ Normal",
  "引数": {
    "input": "状況判定の入力",
    "config": "資源経済の設定値"
  },
  "戻り値": "状況の種類",
  "補足": "好機と危機が重なる場合は、勝ち切れる好機を優先する"
}
*/
[[nodiscard]] SituationFlag detect_situation(const SituationInput& input, const EconomyConfig& config);

/*
{
  "責務": "自分の残り手数を、手数から推定する（v0 のヒューリスティック）",
  "処理": "(expected_total_plies - ply + 1) / 2 を 1 以上に丸める",
  "引数": {
    "ply": "現在の手数",
    "config": "資源経済の設定値"
  },
  "戻り値": "自分の残り手数の予測（1 以上）"
}
*/
[[nodiscard]] int estimate_turns_remaining(int ply, const EconomyConfig& config);

/*
{
  "責務": "Skill の識別子を表す（Normal Attack を含む）",
  "フィールド": {
    "Normal": "Normal Attack。MP を使わない通常の探索",
    "DeepSearch": "より深い探索",
    "WideScan": "根の候補を広げる",
    "TacticalEmergency": "王手・駒取り・詰み方向の強制手を重視する探索",
    "ReEvaluate": "別の評価や追加の PV で不確実性を確認する",
    "AllIn": "残り MP の大部分を使う上限付き探索"
  }
}
*/
enum class SkillId : std::uint8_t {
    Normal,
    DeepSearch,
    WideScan,
    TacticalEmergency,
    ReEvaluate,
    AllIn,
};

/*
{
  "責務": "Skill の種類数を表す（telemetry の配列の大きさ）"
}
*/
inline constexpr std::size_t kSkillCount = 6;

/*
{
  "責務": "Skill の識別子を設定用の文字列に変換する",
  "処理": "normal, deep_search, wide_scan, tactical_emergency, re_evaluate, all_in を返す",
  "引数": {"id": "Skill の識別子"},
  "戻り値": "静的な文字列"
}
*/
[[nodiscard]] std::string_view to_string(SkillId id) noexcept;

/*
{
  "責務": "Pure/Reference（#317）の参照名を表す。MP 配分器と HP 発動の参照名",
  "処理": "mp_scheduler は pure_mp_scheduler_v1、hp_trigger は pure_hp_trigger_v1。Issue #317 の名称に従う",
  "補足": "参照名は実装の識別に使う文字列で、対局の強さを保証しない"
}
*/
inline constexpr std::string_view kPureMpSchedulerName = "pure_mp_scheduler_v1";
inline constexpr std::string_view kPureHpTriggerName = "pure_hp_trigger_v1";

/*
{
  "責務": "Skill ごとの Pure/Reference 参照名を返す（#317 の名称）",
  "処理": "DeepSearch は pure_skill_deep_search_v1、WideScan は pure_skill_wide_scan_v1、TacticalEmergency は pure_skill_tactical_emergency_v1、ReEvaluate は pure_skill_re_evaluate_v1、AllIn は pure_all_in_budget_v1 を返す。Normal は参照名を持たないので nullopt",
  "引数": {"id": "Skill の識別子"},
  "戻り値": "参照名。Normal の時は nullopt"
}
*/
[[nodiscard]] std::optional<std::string_view> pure_reference_name(SkillId id) noexcept;

/*
{
  "責務": "Skill の実行に必要な資源の上限を表す",
  "フィールド": {
    "mp": "消費する MP。0 以上",
    "node_cap": "探索ノード数の上限。未設定は探索側の既定値に従う",
    "time_cap": "実時間の上限。未設定は mp から換算する",
    "model_call_cap": "モデル呼び出しの上限。未設定は制限なし"
  }
}
*/
struct ResourceCost {
    double mp{0.0};
    std::optional<std::uint64_t> node_cap{};
    std::optional<std::chrono::milliseconds> time_cap{};
    std::optional<std::uint32_t> model_call_cap{};
};

/*
{
  "責務": "Skill の定義（識別子・版・費用・発動の目安）を表す",
  "フィールド": {
    "id": "Skill の識別子",
    "version": "Skill の版。identity に使う",
    "cost": "資源の上限",
    "trigger": "主に発動する状況",
    "consumes_all_mp": "true なら残り MP のすべてを費用とする（All In）"
  },
  "補足": "実行器（探索への接続）はこの部品に含めない。探索側の依存は #394 の未実装部分として残す"
}
*/
struct SkillDefinition {
    SkillId id{SkillId::Normal};
    std::string version{"v0"};
    ResourceCost cost{};
    SituationFlag trigger{SituationFlag::Normal};
    bool consumes_all_mp{false};
};

/*
{
  "責務": "Skill の定義を識別子ごとに登録して引く",
  "処理": "add は重複と負の MP を拒否する。make_v0 は v0 の 6 Skill を登録する",
  "フィールド": {
    "defs_": "登録順の Skill 定義"
  }
}
*/
class SkillRegistry {
  public:
    /*
    {
      "責務": "Skill 定義を登録する",
      "引数": {"def": "登録する定義"},
      "戻り値": "なし",
      "エラー": "同じ識別子が登録済み、または cost.mp が負の場合は std::invalid_argument"
    }
    */
    void add(SkillDefinition def);

    /*
    {
      "責務": "識別子から Skill 定義を引く",
      "引数": {"id": "Skill の識別子"},
      "戻り値": "定義へのポインタ。未登録なら nullptr"
    }
    */
    [[nodiscard]] const SkillDefinition* find(SkillId id) const noexcept;

    /*
    {
      "責務": "登録済みの Skill 定義を登録順で返す",
      "戻り値": "定義の一覧"
    }
    */
    [[nodiscard]] std::vector<SkillDefinition> list() const;

    /*
    {
      "責務": "v0 の標準 Skill 一覧を作る",
      "処理": "Normal 0 MP、DeepSearch 120 MP、WideScan 80 MP、TacticalEmergency 180 MP、ReEvaluate 45 MP、AllIn は残り MP 全体。値は Issue #394 の HUD 例に従う（仮の値。#394 で実測校正する）",
      "戻り値": "v0 の登録簿"
    }
    */
    [[nodiscard]] static SkillRegistry make_v0();

  private:
    std::vector<SkillDefinition> defs_{};
};

/*
{
  "責務": "HardClockGuard の判定結果を表す",
  "フィールド": {
    "Allowed": "実時間の上限に収まる",
    "DeadlineRisk": "Skill の上限が実時間の上限を超えるため禁止する",
    "Unlimited": "時間制限がないため判定しない"
  }
}
*/
enum class GuardVerdict : std::uint8_t {
    Allowed,
    DeadlineRisk,
    Unlimited,
};

/*
{
  "責務": "Skill 実行の実時間と探索ノードの上限を表す（MP 上ではなく実 deadline 側の制限）",
  "フィールド": {
    "max_wall": "実時間の上限",
    "node_cap": "探索ノードの上限。未設定は制限なし"
  }
}
*/
struct SkillRunLimit {
    std::chrono::milliseconds max_wall{0};
    std::optional<std::uint64_t> node_cap{};
};

/*
{
  "責務": "Skill の費用から実行上限を作る",
  "処理": "time_cap が未設定なら mp * ms_per_mp を実時間とする。time_cap があればその小さい方。node_cap は費用の値を引き継ぐ",
  "引数": {
    "cost": "Skill の資源費用",
    "config": "資源経済の設定値"
  },
  "戻り値": "実行上限"
}
*/
[[nodiscard]] SkillRunLimit make_run_limit(const ResourceCost& cost, const EconomyConfig& config);

/*
{
  "責務": "実行上限が実時間の上限に収まるかを判定する（HardClockGuard）",
  "処理": "時間制限がなければ Unlimited。max_wall が hard_turn_limit を超えれば DeadlineRisk。それ以外は Allowed。MP 上で撃てても時間切れなら禁止する",
  "引数": {
    "limit": "Skill の実行上限",
    "clock": "時計の状態",
    "config": "資源経済の設定値"
  },
  "戻り値": "判定結果"
}
*/
[[nodiscard]] GuardVerdict check_hard_clock(const SkillRunLimit& limit, const ClockState& clock,
                                            const EconomyConfig& config);

/*
{
  "責務": "Skill の発動を要求した結果を表す",
  "フィールド": {
    "id": "要求された Skill",
    "granted": "発動が許可されたか",
    "reason": "許可・拒否の理由",
    "reserved_mp": "予約した MP",
    "situation": "要求時の状況",
    "ply": "要求時の手数（局面区分の決定に使う）",
    "limit": "許可された場合の実行上限"
  }
}
*/
struct SkillGrant {
    enum class Reason : std::uint8_t {
        Granted,
        UnknownSkill,
        ChainCapReached,
        InsufficientMp,
        ReserveBlocked,
        DeadlineRisk,
    };

    SkillId id{SkillId::Normal};
    bool granted{false};
    Reason reason{Reason::UnknownSkill};
    double reserved_mp{0.0};
    SituationFlag situation{SituationFlag::Normal};
    int ply{0};
    SkillRunLimit limit{};
};

/*
{
  "責務": "対局の局面区分（手数帯）を表す（MP by phase の区分。Issue #394）",
  "フィールド": {
    "Opening": "序盤。手数 1 から 40",
    "Middlegame": "中盤。手数 41 から 80",
    "Endgame": "終盤。手数 81 以降"
  },
  "補足": "手数帯は仮の区分。局面の内容（駒数など）では区分しない。#394"
}
*/
enum class GamePhase : std::uint8_t {
    Opening,
    Middlegame,
    Endgame,
};

/*
{
  "責務": "局面区分の数を表す（EconomyTelemetry::mp_spent_by_phase の大きさ）",
  "補足": "GamePhase の要素数と一致させる"
}
*/
inline constexpr std::size_t kGamePhaseCount = 3;

/*
{
  "責務": "資源経済の集計値を表す（telemetry の基礎。外部への送信は含めない）",
  "フィールド": {
    "mp_spent_total": "実際に使った MP の合計（返還後）",
    "mp_spent_by_skill": "Skill ごとの実使用 MP（SkillId の順）",
    "mp_spent_by_phase": "局面区分ごとの実使用 MP（GamePhase の順）。発動時の手数で区分する",
    "emergency_spend": "CRISIS 中の実使用 MP",
    "opportunity_spend": "OPPORTUNITY 中の実使用 MP",
    "reserve_violations": "目標予約を破って予約した回数",
    "denied_requests": "拒否された要求の回数",
    "mana_empty_ply": "予約後の MP が 0 になった最初の手数（MANA_EMPTY の失敗 mode）。到達していなければ未設定"
  }
}
*/
struct EconomyTelemetry {
    double mp_spent_total{0.0};
    std::array<double, kSkillCount> mp_spent_by_skill{};
    std::array<double, kGamePhaseCount> mp_spent_by_phase{};
    double emergency_spend{0.0};
    double opportunity_spend{0.0};
    int reserve_violations{0};
    int denied_requests{0};
    std::optional<int> mana_empty_ply{};
};

/*
{
  "責務": "Skill の発動要求を資源・時間・連鎖の条件で審査し、MP を予約・返還する",
  "処理": "request で Normal 以外は連鎖上限、HardClockGuard、残量、目標予約の順に審査し、許可なら MP を予約する。finish で実時間から実使用 MP を計算し、未使用分を返還して校正の観測を残す。begin_turn で連鎖を数え直す",
  "フィールド": {
    "registry_": "Skill 定義の登録簿（参照。寿命は呼び出し側）",
    "config_": "資源経済の設定値",
    "reserve_": "MP の予約プール",
    "chain_used_": "この手で発動した Skill の数",
    "observations_": "校正用の実測",
    "telemetry_": "集計値"
  }
}
*/
class SkillResourceManager {
  public:
    /*
    {
      "責務": "審査器を作る",
      "引数": {
        "registry": "Skill 定義の登録簿。寿命は呼び出し側",
        "config": "資源経済の設定値",
        "reserve": "初期の MP 予約プール"
      },
      "戻り値": "なし"
    }
    */
    SkillResourceManager(const SkillRegistry& registry, const EconomyConfig& config, MpReserve reserve);

    /*
    {
      "責務": "この手の連鎖数を 0 に戻す",
      "戻り値": "なし"
    }
    */
    void begin_turn() noexcept;

    /*
    {
      "責務": "Skill の発動を要求し、許可なら MP を予約する",
      "処理": "Normal は費用 0・連鎖に数えず許可。それ以外は 未登録 → 連鎖上限 → HardClockGuard → 残量 → 目標予約（CRISIS/OPPORTUNITY では破棄可）の順に審査する。AllIn の費用は残り MP 全体",
      "引数": {
        "id": "要求する Skill",
        "clock": "時計の状態",
        "situation": "要求時の状況",
        "ply": "現在の手数"
      },
      "戻り値": "審査結果",
      "副作用": "許可時は MP を予約し連鎖数を増やす。拒否時は denied_requests を増やす"
    }
    */
    [[nodiscard]] SkillGrant request(SkillId id, const ClockState& clock, SituationFlag situation, int ply);

    /*
    {
      "責務": "許可された Skill の実行完了を記録し、未使用の MP を返還する",
      "処理": "実使用 MP = 実時間 / ms_per_mp を予約量の範囲で求め、差分を返還する。観測と集計を更新する。Normal の grant は何もしない",
      "引数": {
        "grant": "request が返した許可",
        "actual": "実際に使った時間"
      },
      "戻り値": "なし",
      "副作用": "予約プール・観測・集計を変更する"
    }
    */
    void finish(const SkillGrant& grant, std::chrono::milliseconds actual);

    /*
    {
      "責務": "現在の MP 予約プールを返す",
      "戻り値": "予約プールへの参照"
    }
    */
    [[nodiscard]] const MpReserve& reserve() const noexcept;

    /*
    {
      "責務": "集計値を返す",
      "戻り値": "集計値への参照"
    }
    */
    [[nodiscard]] const EconomyTelemetry& telemetry() const noexcept;

    /*
    {
      "責務": "校正用の実測を返す",
      "戻り値": "実測の一覧への参照"
    }
    */
    [[nodiscard]] const std::vector<CostObservation>& observations() const noexcept;

  private:
    const SkillRegistry& registry_;
    EconomyConfig config_;
    MpReserve reserve_;
    int chain_used_{0};
    std::vector<CostObservation> observations_{};
    EconomyTelemetry telemetry_{};
};

/*
{
  "責務": "v0 の決定的な Skill 方針への入力を表す",
  "フィールド": {
    "situation": "現在の状況",
    "hp": "現在の HP",
    "uncertainty": "評価の不確実性",
    "candidate_gap_cp": "上位候補の評価差（センチポーン）",
    "mp_available": "予約可能な MP の残量",
    "target_reserve": "目標予約量",
    "clock_guard_ok": "HardClockGuard が時間切れの危険なしと判定したか",
    "chain_available": "連鎖上限に余りがあるか",
    "estimated_turns_remaining": "自分の残り手数の予測"
  }
}
*/
struct PolicyInput {
    SituationFlag situation{SituationFlag::Normal};
    double hp{0.0};
    double uncertainty{0.0};
    double candidate_gap_cp{0.0};
    double mp_available{0.0};
    double target_reserve{0.0};
    bool clock_guard_ok{true};
    bool chain_available{true};
    int estimated_turns_remaining{1};
};

/*
{
  "責務": "状況と資源から、この手に発動する Skill を決める（v0 は規則ベース。学習型ではない）",
  "処理": "時間・連鎖の条件を満たさなければ Normal。Opportunity は AllIn（終盤）→ TacticalEmergency → DeepSearch の順で、目標予約を無視して試す。Crisis は ReEvaluate（不確実性）→ TacticalEmergency（低 HP）→ DeepSearch。Normal は候補が拮抗していれば WideScan、それ以外は Normal。各 Skill は残量と予約条件を満たす時だけ選ぶ",
  "引数": {
    "input": "方針への入力",
    "registry": "Skill 定義の登録簿",
    "config": "資源経済の設定値"
  },
  "戻り値": "選んだ Skill。何も撃たない時は Normal"
}
*/
[[nodiscard]] SkillId choose_skill_v0(const PolicyInput& input, const SkillRegistry& registry,
                                      const EconomyConfig& config);

/*
{
  "責務": "手数から局面区分（序盤・中盤・終盤）を求める（Issue #394 の仮の手数帯）",
  "処理": "手数 40 以下（1 未満を含む）は Opening、41 から 80 は Middlegame、81 以上は Endgame とする",
  "引数": {
    "ply": "現在の手数（1 始まり）"
  },
  "戻り値": "局面区分",
  "補足": "区分の境界 40 と 80 は仮の値。#394"
}
*/
[[nodiscard]] GamePhase phase_of_ply(int ply) noexcept;

/*
{
  "責務": "終局時の残 MP が無駄（WASTED_MANA）かを判定する（Issue #394）",
  "処理": "残 MP / max_mp が config.wasted_mana_remaining_fraction を超えたら true。max_mp が 0 以下なら例外",
  "引数": {
    "reserve": "終局時の MP 予約プール",
    "config": "資源経済の設定値"
  },
  "戻り値": "WASTED_MANA なら true",
  "エラー": "max_mp が 0 以下の場合は std::invalid_argument"
}
*/
[[nodiscard]] bool is_wasted_mana(const MpReserve& reserve, const EconomyConfig& config);

/*
{
  "責務": "Skill 発動の 1 件分の結果を表す（発動前後の評価値と消費 MP）",
  "フィールド": {
    "eval_before_cp": "発動前の評価値（センチポーン。手番側から見た値）",
    "eval_after_cp": "発動後の評価値（同じ視点）",
    "mp_spent": "この発動で実際に使った MP（0 以上）"
  }
}
*/
struct ActivationOutcome {
    int eval_before_cp{0};
    int eval_after_cp{0};
    double mp_spent{0.0};
};

/*
{
  "責務": "1 回の発動が成功したかを判定する（発動後に評価値が閾値以上改善したか）",
  "処理": "eval_after_cp - eval_before_cp が config.activation_gain_threshold_cp 以上なら true",
  "引数": {
    "eval_before_cp": "発動前の評価値（センチポーン）",
    "eval_after_cp": "発動後の評価値（同じ視点）",
    "config": "資源経済の設定値"
  },
  "戻り値": "成功なら true",
  "補足": "閾値は仮の値。#394"
}
*/
[[nodiscard]] bool activation_succeeded(int eval_before_cp, int eval_after_cp, const EconomyConfig& config) noexcept;

/*
{
  "責務": "Skill 発動の成功率を求める（Issue #394 の skill activation success）",
  "処理": "発動ごとに activation_succeeded を判定し、成功数 / 件数を返す。件数が 0 なら値なし",
  "引数": {
    "outcomes": "発動結果の一覧",
    "config": "資源経済の設定値"
  },
  "戻り値": "成功率（0 から 1）。件数が 0 なら値なし"
}
*/
[[nodiscard]] std::optional<double> skill_activation_success_rate(const std::vector<ActivationOutcome>& outcomes,
                                                                  const EconomyConfig& config);

/*
{
  "責務": "消費 MP あたりの評価値改善を求める（Issue #394 の value gained per MP）",
  "処理": "各発動の改善量（eval_after_cp - eval_before_cp）の合計を、消費 MP の合計で割る。悪化は負の寄与として合計に含める",
  "引数": {
    "outcomes": "発動結果の一覧"
  },
  "戻り値": "1 MP あたりの評価値改善（センチポーン）。消費 MP の合計が 0 なら値なし",
  "エラー": "mp_spent が負の発動が含まれる場合は std::invalid_argument"
}
*/
[[nodiscard]] std::optional<double> value_gained_per_mp(const std::vector<ActivationOutcome>& outcomes);

} // namespace kadoka::shogi::runtime
