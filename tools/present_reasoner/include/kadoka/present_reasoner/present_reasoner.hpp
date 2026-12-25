#pragma once

/*
{
  "責務": { "present_reasoner": "現在局面と合法手IDだけから静的に判断する推論器（未来局面を生成しない）の入力・出力型と関数を提供する" },
  "依存": ["kadoka_shogi_core（Position、Move、合法手生成）", "kadoka_shogi_dynamic_machine（extract_features による特徴量）"],
  "補足": [
    "合法手を適用した後続局面（successor）は作らない",
    "探索・PV・ロールアウト・未来局面の評価は使わない",
    "入力は現在の Position と合法手の列だけに限る"
  ]
}
*/

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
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
  "責務": { "kPresentFeatureDim": "現在局面の特徴ベクトルの次元。手番側9項目・相手側9項目・攻撃の辺1項目" },
  "補足": ["#414 の特徴量の並び（添字0〜18、固定）と一致させる"]
}
*/
inline constexpr std::size_t kPresentFeatureDim = 19;

/*
{
  "責務": { "PresentFeatureVector": "現在局面を正規化した固定次元の特徴ベクトル（各項目は0以上1以下）" },
  "補足": ["重みを使わず、extract_features の値を上限で割って作る"]
}
*/
using PresentFeatureVector = std::array<double, kPresentFeatureDim>;

/*
{
  "責務": { "kLatentAlpha": "段ごとの再帰更新の係数 α。h_t = (1-α)h_{t-1} + αx の α" },
  "補足": ["#414 仮の値 0.5（学習が無いため実測で調整する前提）"]
}
*/
inline constexpr double kLatentAlpha = 0.5; // #414 仮の値

/*
{
  "責務": { "kLatentEpsilon": "潜在表現の差分（L∞）の収束閾値 ε。差分がこれ以下で収束の条件を満たす" },
  "補足": ["#414 仮の値 1e-3（実測で確かめる）"]
}
*/
inline constexpr double kLatentEpsilon = 1e-3; // #414 仮の値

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
    "static_evaluations": "静的評価の回数の記録（実行段数 × 合法手数）。予算は段数のみで、この値は記録に使う",
    "converged": "評価値と最善行動が前段と一致し、かつ潜在表現の差分が ε 以下の段で true（#414 の StaticConvergence）",
    "pass_values": "段ごとの評価値の記録",
    "pass_latent_deltas": "段ごとの潜在表現の差分（L∞）の記録。1段目は初期状態 0 からの差分",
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
    std::size_t static_evaluations = 0;
    bool converged = false;
    std::vector<int> pass_values{};
    std::vector<double> pass_latent_deltas{};
    std::vector<std::optional<std::size_t>> pass_top_actions{};
    StopReason stop_reason = StopReason::PassLimit;
    const char* version = kPresentReasonerVersion;
};

/*
{
  "責務": { "encode_present_features": "現在局面から固定次元の特徴ベクトルを作る（重みは使わない）" },
  "処理": [
    "extract_features で両色の盤面特徴量を得る",
    "手番側の9項目、相手側の9項目、攻撃の辺の数の順に並べる",
    "各項目を上限値（利きの升数81、手数100、玉の危険度18、敵の利きに入る駒数40、成り駒数4、歩の無い筋数9、攻撃の辺40、駒価値2000）で割り、0〜1 に丸める"
  ],
  "引数": { "position": "特徴を作る現在局面。読み取りだけを行う" },
  "戻り値": { "features": "次元 kPresentFeatureDim の正規化済み特徴ベクトル" },
  "副作用": { "なし": "局面は変更しない" },
  "補足": [
    "後続局面は作らない。手番は色ごとに付け替えて数えるため、引数の手番は結果の並びに影響しない",
    "駒価値は extract_features の単位（歩=1）のまま上限 2000 で割る（#414 仮の値。単位の統一は後続の決定）"
  ]
}
*/
[[nodiscard]] PresentFeatureVector encode_present_features(const Position& position);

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
  "責務": { "PresentStaticReasoner": "現在局面と合法手だけから、段数を指定して静的に判断する推論器" },
  "フィールド": { "config_": "段数などの設定" },
  "処理": [
    "入力を検査し、現在局面の特徴ベクトルを作る",
    "段ごとに潜在状態を固定係数で進め、静的評価と最善行動を求める",
    "評価値・最善行動の安定と潜在状態の差分（ε 以下）で収束とする",
    "合法手ごとの静的スコアを求め、最大のものを選ぶ（同点は先頭の行動）"
  ],
  "補足": [
    "#414 の Pass 2 以降の関係解析（攻防・ぶら下がり・反復の補正）は未実装",
    "段の評価は素材評価と利得の再計算であり、潜在状態は収束の判定だけに使う（#414 仮の係数 α と閾値 ε）"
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
        "入力を検査し、現在局面の特徴ベクトルを作る",
        "段ごとに取消の旗を見て、真なら次の段へ進まずに止め、行動を返さない",
        "段ごとに潜在状態を進め、静的評価と最善行動を記録する。収束なら止める",
        "段数の上限に達したら止め、各合法手の静的スコアを求め、最大のものを選ぶ"
      ],
      "引数": {
        "input": "現在局面と合法手の入力",
        "cancel": "取消要求の旗。nullptr なら取消を見ない。真になったら次の段の前に止める"
      },
      "戻り値": { "decision": "行動、スコア、評価、段数と静的評価回数の記録、停止理由、版" },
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
