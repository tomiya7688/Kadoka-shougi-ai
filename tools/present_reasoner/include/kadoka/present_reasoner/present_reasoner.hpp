#pragma once

/*
{
  "責務": { "present_reasoner": "現在局面と合法手IDだけから静的に判断する推論器（未来局面を生成しない）の入力・出力型と関数を提供する" },
  "依存": ["kadoka_shogi_core（Position、Move、合法手生成）"],
  "補足": [
    "合法手を適用した後続局面（successor）は作らない",
    "探索・PV・ロールアウト・未来局面の評価は使わない",
    "入力は現在の Position と合法手の列だけに限る"
  ]
}
*/

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::present_reasoner {

using shogi::Move;
using shogi::PieceType;
using shogi::Position;

/*
{
  "責務": { "kDefaultPasses": "静的推論の既定の段数。1段は無反復の1-pass静的基準線を表す" },
  "補足": ["#414 の v0 の1-pass静的基準線に合わせた既定値"]
}
*/
constexpr unsigned kDefaultPasses = 1; // #414 仮の既定値（v0 の1-pass基準線）

/*
{
  "責務": { "kMaxPasses": "静的推論の段数の上限。設定値がこれを超えれば拒否する" },
  "補足": [
    "#414 の段数表（1, 2, 4, 8, 16, 32）の最大値に合わせた安全上限",
    "無限段は採らない（有限の上限を設定値として扱う）"
  ]
}
*/
constexpr unsigned kMaxPasses = 32; // #414 仮の安全上限（段数表の最大値）

/*
{
  "責務": { "kPresentReasonerVersion": "推論器の版の名前。判断の出力に載せ、結果の再現と比較に使う" },
  "補足": ["v0 は1-pass基準線と段数の受け口を持つ版"]
}
*/
inline constexpr const char* kPresentReasonerVersion = "present_reasoner_v0";

/*
{
  "責務": { "PresentOnlyInput": "推論器へ渡せる唯一の入力。現在局面と、その局面の合法手（行動ID＝添字）の列だけを持つ" },
  "フィールド": {
    "position": "現在局面の複製。後続局面を作るための情報は含まない",
    "legal_actions": "現在局面の合法手。添字を行動IDとして使う"
  },
  "補足": ["局面の履歴・探索結果・未来局面の情報はこの型に入らない"]
}
*/
struct PresentOnlyInput {
    Position position;
    std::vector<Move> legal_actions;
};

/*
{
  "責務": { "PresentReasonerConfig": "静的推論の設定。現段階は段数だけを持つ" },
  "フィールド": { "passes": "静的推論の段数。1 以上 kMaxPasses 以下" },
  "補足": ["#414 の段数別の精度・費用の測定に使うため、設定値として外出しする"]
}
*/
struct PresentReasonerConfig {
    unsigned passes = kDefaultPasses;
};

/*
{
  "責務": { "StopReason": "推論器が段を止めた理由。判断の出力（停止理由）に載せる" },
  "値": {
    "Converged": "前段と評価が一致して収束した",
    "PassLimit": "段数の上限に達した",
    "Cancelled": "取消要求を受けて止めた（行動は返さない）"
  }
}
*/
enum class StopReason { Converged, PassLimit, Cancelled };

/*
{
  "責務": { "PresentDecision": "推論器の判断結果。行動の選択、行動ごとのスコア、局面の評価、段数の記録、停止理由、版をまとめる" },
  "フィールド": {
    "action_index": "選んだ行動ID（合法手の添字）。合法手が無い、または取消で止めた時は nullopt",
    "action_scores": "行動IDごとのスコア（センチポーン相当。大きいほど良い）。取消時は空",
    "value_cp": "手番側から見た現在局面の静的評価（センチポーン相当）",
    "passes_run": "実際に回した段数",
    "converged": "評価値と最善行動の両方が前段と一致して収束したら true（#414 の StaticConvergence の v0 版。潜在表現の差分は未実装）",
    "pass_values": "段ごとの評価値の記録",
    "pass_top_actions": "段ごとの最善行動（合法手の添字）の記録。合法手が無い段は nullopt",
    "stop_reason": "段を止めた理由（StopReason）",
    "version": "推論器の版の名前（kPresentReasonerVersion）"
  }
}
*/
struct PresentDecision {
    std::optional<std::size_t> action_index{};
    std::vector<double> action_scores{};
    int value_cp = 0;
    unsigned passes_run = 0;
    bool converged = false;
    std::vector<int> pass_values{};
    std::vector<std::optional<std::size_t>> pass_top_actions{};
    StopReason stop_reason = StopReason::PassLimit;
    const char* version = kPresentReasonerVersion;
};

/*
{
  "責務": { "make_present_only_input": "現在局面から、推論器へ渡す入力（局面の複製と合法手の列）を作る" },
  "処理": [
    "局面を複製する",
    "コアの合法手生成で現在局面の合法手を列挙する",
    "列挙順を行動IDの添字として保つ"
  ],
  "引数": { "current": "現在の局面。読み取りだけを行う" },
  "戻り値": { "input": "現在局面と合法手の入力" },
  "副作用": { "なし": "引数の局面は変更しない" },
  "補足": ["後続局面は作らない"]
}
*/
[[nodiscard]] PresentOnlyInput make_present_only_input(const Position& current);

/*
{
  "責務": { "validate_present_only_input": "入力の合法手が、現在局面の合法手生成結果と一致するかを確かめる" },
  "処理": [
    "現在局面の合法手を生成する",
    "入力の各行動が生成結果に含まれるかを調べる",
    "含まれない行動が1つでもあれば拒否する"
  ],
  "引数": { "input": "検査する入力" },
  "戻り値": {},
  "副作用": { "なし": "入力は変更しない" },
  "エラー": { "std::invalid_argument": "合法手でない行動が含まれる" }
}
*/
void validate_present_only_input(const PresentOnlyInput& input);

/*
{
  "責務": { "static_material_value_cp": "現在局面の素材収支を、手番側から見た静的評価として返す" },
  "処理": [
    "盤上の駒を、手番側の駒と相手側の駒に分けて駒価値を合計する",
    "持ち駒を同じ駒価値で合計する",
    "手番側の合計から相手側の合計を引く"
  ],
  "引数": { "position": "評価する現在局面" },
  "戻り値": { "value_cp": "手番側から見た素材収支（センチポーン相当）" },
  "副作用": { "なし": "局面は変更しない" },
  "補足": ["玉の駒価値は0とする（玉は取られない前提）"]
}
*/
[[nodiscard]] int static_material_value_cp(const Position& position);

/*
{
  "責務": { "hanging_balance_cp": "現在局面の、取られうるのに守られていない駒の収支を、手番側から見て返す（Pass 2 の現在の戦術的緊張）" },
  "処理": [
    "玉以外の盤上の駒を1枚ずつ調べる",
    "相手の駒で、手番側の利きがあり、相手側の利きが無いものは、駒価値を加える",
    "手番側の駒で、相手側の利きがあり、手番側の利きが無いものは、駒価値を引く",
    "合計を返す"
  ],
  "引数": { "position": "評価する現在局面。利きは現在の盤面だけから求める" },
  "戻り値": { "value_cp": "手番側から見たぶら下がり収支（センチポーン相当）。正なら相手の守られていない駒を取れる側が有利" },
  "副作用": { "なし": "局面は変更しない" },
  "補足": [
    "後続局面は作らない。合法手の適用も行わない",
    "利きの有無は is_square_attacked（現在の盤面の利き）だけで判定する",
    "持ち駒は対象外（盤上の駒だけを見る）"
  ]
}
*/
[[nodiscard]] int hanging_balance_cp(const Position& position);

/*
{
  "責務": { "action_score_cp": "現在局面の1手について、その手が現在の局面から得る静的な利得を返す" },
  "処理": [
    "移動先に相手の駒があれば、取る駒の持ち駒価値を加える",
    "成る手なら、成駒と元の駒の価値の差を加える",
    "打つ手は利得を0とする"
  ],
  "引数": {
    "position": "現在局面。後続局面は作らない",
    "move": "評価する合法手"
  },
  "戻り値": { "score": "利得（センチポーン相当）" },
  "副作用": { "なし": "局面は変更しない" },
  "補足": ["移動元の駒と移動先の駒だけを現在局面から読む"]
}
*/
[[nodiscard]] double action_score_cp(const Position& position, const Move& move);

/*
{
  "責務": { "is_pass_converged": "前段と今段の評価値・最善行動が両方一致したかを返す。収束による段の打ち切り規則（#414 の StaticConvergence の v0 版）" },
  "処理": [
    "評価値が前段と等しいかを調べる",
    "最善行動が前段と等しいかを調べる（両方が nullopt の場合も等しいとする）",
    "両方が等しい場合だけ真を返す"
  ],
  "引数": {
    "previous_value": "前段の評価値（手番側から見た素材収支）",
    "value": "今段の評価値",
    "previous_top": "前段の最善行動の添字。合法手が無い段は nullopt",
    "top": "今段の最善行動の添字。合法手が無い段は nullopt"
  },
  "戻り値": { "converged": "評価値と最善行動の両方が一致すれば真" },
  "副作用": { "なし": "引数を変更しない" },
  "補足": [
    "1段目は前段が無いため呼ばない（呼び出し側の責務）",
    "潜在表現の差分（latent_delta）は見ない。#414 の仕様不足のため未実装"
  ]
}
*/
[[nodiscard]] bool is_pass_converged(int previous_value, int value, std::optional<std::size_t> previous_top,
                                     std::optional<std::size_t> top);

/*
{
  "責務": { "passes_within_budget": "段数の要求を、ノード数と時間の予算の内に収まる段数へ切り詰める純粋関数（#414 の時間・ノード予算）" },
  "処理": [
    "要求段数が 1 以上 kMaxPasses 以下かを検査する",
    "ノード予算があれば、ノード予算を1段あたりのノード数で割った段数を上限にする",
    "時間予算があれば、時間予算を1段あたりの時間で割った段数を上限にする",
    "要求段数と上限の小さい方を取り、1 以上 kMaxPasses 以下に収める"
  ],
  "引数": {
    "requested_passes": "要求する段数（1 以上 kMaxPasses 以下）",
    "node_budget": "全体のノード数の予算。nullopt なら制限しない",
    "nodes_per_pass": "1段あたりのノード数。node_budget があるときは 1 以上",
    "time_budget_ms": "全体の時間の予算（ミリ秒）。nullopt なら制限しない",
    "ms_per_pass": "1段あたりの時間（ミリ秒）。time_budget_ms があるときは 1 以上"
  },
  "戻り値": { "passes": "予算内で回してよい段数。1 以上 kMaxPasses 以下" },
  "副作用": { "なし": "引数を変更しない。時計や計数器を読まない" },
  "エラー": { "std::invalid_argument": "要求段数が範囲外、または予算がある時に1段あたりの費用が 0" },
  "補足": [
    "予算が1段分に満たない場合も、判断には必ず1段を回すため 1 を返す。予算を超えうるため、呼び出し側は予算を別に検査すること",
    "ノード数と時間は呼び出し側が測る値。この関数は測定を行わない",
    "既定値は持たない。予算を指定しない（nullopt）場合は要求段数だけで決まる（#414）"
  ]
}
*/
[[nodiscard]] unsigned passes_within_budget(unsigned requested_passes, std::optional<std::uint64_t> node_budget,
                                            std::uint64_t nodes_per_pass, std::optional<std::uint64_t> time_budget_ms,
                                            std::uint64_t ms_per_pass);

/*
{
  "責務": { "PresentStaticReasoner": "現在局面と合法手だけから、段数を指定して静的に判断する推論器" },
  "フィールド": { "config_": "段数などの設定" },
  "処理": [
    "入力を検査する",
    "段ごとに現在局面の静的評価を求め、前段と一致したら収束とする",
    "合法手ごとの静的スコアを求め、最大のものを選ぶ（同点は先頭の行動）"
  ],
  "補足": [
    "#414 の Pass 2 以降の関係解析（攻防・ぶら下がり・反復の補正）は未実装",
    "その段は素材評価の再計算だけであり、収束判定の枠のみを持つ"
  ]
}
*/
class PresentStaticReasoner {
  public:
    /*
    {
      "責務": { "PresentStaticReasoner": "設定を受け取り推論器を作る" },
      "引数": { "config": "段数などの設定" },
      "エラー": { "std::invalid_argument": "段数が 1 未満、または kMaxPasses を超える" }
    }
    */
    explicit PresentStaticReasoner(PresentReasonerConfig config);

    /*
    {
      "責務": { "decide": "現在局面と合法手だけから、行動と評価を決める" },
      "処理": [
        "入力を検査する",
        "段ごとに取消の旗を見て、真なら次の段へ進まずに止め、行動を返さない",
        "段数だけ静的評価を回し、収束を記録する",
        "各合法手の静的スコアを求め、最大のものを選ぶ"
      ],
      "引数": {
        "input": "現在局面と合法手の入力",
        "cancel": "取消要求の旗。nullptr なら取消を見ない。真になったら次の段の前に止める"
      },
      "戻り値": { "decision": "行動、スコア、評価、段数の記録、停止理由、版" },
      "副作用": { "なし": "入力も推論器の状態も変更しない（取消の旗は読むだけ）" },
      "エラー": { "std::invalid_argument": "入力が合法手生成結果と一致しない" }
    }
    */
    [[nodiscard]] PresentDecision decide(const PresentOnlyInput& input,
                                         const std::atomic<bool>* cancel = nullptr) const;

    /*
    {
      "責務": { "config": "設定の読み取り専用の参照を返す" },
      "戻り値": { "config": "段数などの設定" }
    }
    */
    [[nodiscard]] const PresentReasonerConfig& config() const noexcept;

  private:
    PresentReasonerConfig config_{};
};

} // namespace kadoka::present_reasoner
