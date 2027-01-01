#pragma once

#include "kadoka/m2cts/m2cts.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::m2cts {

/*
{
  "責務": { "wilson_lower_bound": "成功数と試行数から Wilson score の片側下限を返す（勝率の統計比較に使う）" },
  "処理": ["p = successes / trials の Wilson 下限を求める", "successes は 0 以上 trials 以下の有限値として扱う"],
  "引数": { "successes": "成功数（引き分けは 0.5 として数えてよい）", "trials": "試行数。正の値", "z": "片側の正規分位点。既定 1.645（約 95%）" },
  "戻り値": { "lower": "下限。0 以上 1 以下" },
  "エラー": { "std::invalid_argument": "trials が正でない、successes が範囲外、z が正でない、または非有限" }
}
*/
[[nodiscard]] double wilson_lower_bound(double successes, double trials, double z = 1.645);

/*
{
  "責務": { "DatasetRecipe": "専門家1体の学習データの配合（Dataset Recipe）を保持する" },
  "フィールド": {
    "expert": "対象の専門家",
    "version": "レシピの版。空は不可",
    "self_play_ratio": "自己生成データの比率 [0,1]",
    "other_data_ratio": "他者データの比率 [0,1]",
    "general_retention_ratio": "領域外の基本能力を保持するための一般能力セットの比率 [0,1]"
  },
  "補足": ["3つの比率の合計は 1。専門家ごとに別のレシピを持つ（#435）"]
}
*/
struct DatasetRecipe {
    ExpertId expert{ExpertId::Eldest};
    std::string version{"recipe-v1"};
    double self_play_ratio{0.5};
    double other_data_ratio{0.3};
    double general_retention_ratio{0.2};
};

/*
{
  "責務": { "RecipeCounts": "レシピに従って配分した1件あたりのサンプル数を保持する" },
  "フィールド": {
    "self_play": "自己生成データの件数",
    "other_data": "他者データの件数",
    "general_retention": "一般能力セットの件数",
    "total": "3件数の合計。配分前の総数と一致する"
  }
}
*/
struct RecipeCounts {
    std::uint64_t self_play{0};
    std::uint64_t other_data{0};
    std::uint64_t general_retention{0};
    std::uint64_t total{0};
};

/*
{
  "責務": { "validate_dataset_recipe": "レシピの版・比率が配合として妥当かを検査する" },
  "処理": ["版が空でないことを確かめる", "各比率が有限で 0 以上 1 以下か確かめる", "3比率の合計が 1 に一致するか（許容誤差 1e-9）確かめる"],
  "引数": { "recipe": "検査するレシピ" },
  "エラー": { "std::invalid_argument": "版が空、比率が範囲外、または合計が 1 でない" }
}
*/
void validate_dataset_recipe(const DatasetRecipe& recipe);

/*
{
  "責務": { "allocate_recipe_counts": "総数をレシピの比率に従って3種類の件数へ配分する" },
  "処理": [
    "各比率に総数を掛けた値の整数部を先に配る",
    "残りを小数部の大きい順に1件ずつ配る（同点は先に並ぶ方を優先）",
    "件数の合計が総数と一致する"
  ],
  "引数": { "recipe": "検査済みのレシピ", "total": "配分する総数" },
  "戻り値": { "counts": "配分した件数" },
  "エラー": { "std::invalid_argument": "レシピが妥当でない" }
}
*/
[[nodiscard]] RecipeCounts allocate_recipe_counts(const DatasetRecipe& recipe, std::uint64_t total);

/*
{
  "責務": { "MatchTally": "候補と基準の対局結果（候補側の勝ち・引き分け・負け）を保持する" },
  "フィールド": {
    "wins": "候補の勝ち数",
    "draws": "引き分け数。得点は 0.5 として数える",
    "losses": "候補の負け数"
  }
}
*/
struct MatchTally {
    std::uint64_t wins{0};
    std::uint64_t draws{0};
    std::uint64_t losses{0};
};

/*
{
  "責務": { "PromotionOptions": "昇格判定の閾値を保持する" },
  "フィールド": {
    "min_games": "判定に必要な最小の対局数（先後交換の組を含む）",
    "z": "Wilson 下限の片側の正規分位点",
    "margin": "得点率の下限がこの値を超えたら昇格する。0.5 からの余裕"
  },
  "補足": ["既定値は暫定の初期設定（#435）。同予算の比較結果を見て見直す"]
}
*/
struct PromotionOptions {
    std::uint64_t min_games{400}; // 暫定（#435）
    double z{1.645};
    double margin{0.0}; // 暫定（#435）
};

/*
{
  "責務": { "PromotionReason": "昇格判定の結果の理由を表す" },
  "フィールド": {
    "Promoted": "基準を統計的に上回ったため昇格する",
    "TooFewGames": "対局数が min_games に満たないため保留する",
    "NotSignificant": "得点率の下限が閾値を超えないため昇格しない"
  }
}
*/
enum class PromotionReason : std::uint8_t { Promoted, TooFewGames, NotSignificant };

/*
{
  "責務": { "PromotionDecision": "候補の昇格判定の結果と根拠の指標を保持する" },
  "フィールド": {
    "promote": "昇格してよいか",
    "reason": "判定の理由",
    "games": "対局数",
    "score": "候補の得点率（勝ち + 引き分けの半分）/ 対局数",
    "lower_bound": "得点率の Wilson 片側下限"
  }
}
*/
struct PromotionDecision {
    bool promote{false};
    PromotionReason reason{PromotionReason::TooFewGames};
    std::uint64_t games{0};
    double score{0.0};
    double lower_bound{0.0};
};

/*
{
  "責務": { "decide_promotion": "候補と基準の対局結果から昇格してよいかを判定する" },
  "処理": [
    "対局数が min_games 未満なら TooFewGames で昇格しない",
    "得点率の Wilson 下限が 0.5 + margin を超えたら Promoted、超えなければ NotSignificant"
  ],
  "引数": { "tally": "候補の対局結果", "options": "閾値" },
  "戻り値": { "decision": "判定結果" },
  "エラー": { "std::invalid_argument": "対局数が 0 の時の不正な閾値（z が正でない等）" }
}
*/
[[nodiscard]] PromotionDecision decide_promotion(const MatchTally& tally, const PromotionOptions& options = {});

/*
{
  "責務": { "ChampionSet": "探索中に固定して使う専門家の組（bundle）と Router 版の組（checkpoint 組）を保持する" },
  "フィールド": {
    "bundle": "3専門家が揃った bundle。版は空でないこと",
    "router_version": "組にする Router 版。空は不可"
  },
  "補足": ["bundle と Router は必ず組で昇格・rollback する（bundle 単位、#435）"]
}
*/
struct ChampionSet {
    ExpertBundle bundle{};
    std::string router_version{};
};

/*
{
  "責務": { "validate_champion_set": "checkpoint 組が昇格してよい完全な組かを検査する" },
  "処理": ["bundle の版と Router 版が空でないことを確かめる", "3専門家すべてが空でないことを確かめる"],
  "引数": { "set": "検査する組" },
  "エラー": { "std::invalid_argument": "版が空、または専門家に欠けがある" }
}
*/
void validate_champion_set(const ChampionSet& set);

/*
{
  "責務": { "ChampionSlot": "現行の Champion 組と1段階前の組を保持し、昇格と rollback を原子的に行う" },
  "処理": [
    "昇格は判定が Promoted の時だけ行い、候補の検査が通ってから現行と差し替える",
    "rollback は1段階前の組へ戻す。戻した後は前段がなくなる"
  ],
  "フィールド": {
    "current_": "現行の組。探索の開始時に固定して参照する",
    "previous_": "1段階前の組。無ければ rollback できない"
  },
  "補足": ["探索中の組の差し替えは行わない。対局の開始前に昇格する（#435）"]
}
*/
class ChampionSlot {
  public:
    /*
    {
      "責務": { "ChampionSlot": "初期の組を検査して現行に置く" },
      "引数": { "initial": "初期の checkpoint 組" },
      "エラー": { "std::invalid_argument": "組が不完全" }
    }
    */
    explicit ChampionSlot(ChampionSet initial);

    /*
    {
      "責務": { "current": "現行の組を返す" },
      "戻り値": { "set": "現行の組への参照" }
    }
    */
    [[nodiscard]] const ChampionSet& current() const noexcept;

    /*
    {
      "責務": { "previous": "1段階前の組を返す" },
      "戻り値": { "set": "1段階前の組。無ければ空" }
    }
    */
    [[nodiscard]] const std::optional<ChampionSet>& previous() const noexcept;

    /*
    {
      "責務": { "promote": "判定が Promoted の候補の組を現行にし、現行を1段階前へ退避する" },
      "処理": ["判定が昇格でなければ拒否する", "候補の組を検査する", "版が現行と同じなら拒否する", "検査が通った後に現行と前段を差し替える"],
      "引数": { "candidate": "候補の組", "decision": "候補の判定結果" },
      "エラー": { "std::invalid_argument": "判定が昇格でない、組が不完全、または版が現行と同じ" },
      "副作用": ["成功時のみ現行と前段を変える。失敗時は状態を変えない"]
    }
    */
    void promote(ChampionSet candidate, const PromotionDecision& decision);

    /*
    {
      "責務": { "rollback": "1段階前の組へ戻す" },
      "処理": ["前段が無ければ拒否する", "現行と前段を入れ替え、前段を空にする"],
      "エラー": { "std::logic_error": "前段が無い" },
      "副作用": ["現行を前段の組にする"]
    }
    */
    void rollback();

  private:
    ChampionSet current_;
    std::optional<ChampionSet> previous_;
};

/*
{
  "責務": { "expected_calibration_error": "予測確率と実際の結果から期待校正誤差（ECE）を返す" },
  "処理": [
    "確率を等幅の bins 個の区間へ振り分ける（1.0 は最後の区間へ入れる）",
    "区間ごとに平均予測と実際の頻度の差の絶対値を、件数の割合で重み付けして足す"
  ],
  "引数": { "probabilities": "予測確率 [0,1]", "outcomes": "実際の結果（勝ちを true）", "bins": "区間数。1 以上" },
  "戻り値": { "ece": "期待校正誤差 [0,1]。件数が 0 なら 0" },
  "エラー": { "std::invalid_argument": "長さが違う、確率が非有限または範囲外、または bins が 0" }
}
*/
[[nodiscard]] double expected_calibration_error(std::span<const double> probabilities, std::span<const bool> outcomes,
                                                std::size_t bins = 10);

/*
{
  "責務": { "PhaseDomain": "専門領域（序盤・中盤・終盤）を表す。局面の分類は呼び出し側が決める（#435）" },
  "フィールド": {
    "Opening": "序盤の専門領域（長女の初期カリキュラム）",
    "Middlegame": "中盤の専門領域（次女の初期カリキュラム）",
    "Endgame": "終盤の専門領域（三女の初期カリキュラム）"
  },
  "補足": ["専門領域は手数で固定しない。局面ごとに呼び出し側が割り当てる"]
}
*/
enum class PhaseDomain : std::uint8_t { Opening, Middlegame, Endgame };

/*
{
  "責務": { "MatchOutcome": "候補側から見た1局の結果を表す" },
  "フィールド": {
    "Win": "候補の勝ち",
    "Draw": "引き分け（得点は 0.5）",
    "Loss": "候補の負け"
  }
}
*/
enum class MatchOutcome : std::uint8_t { Win, Draw, Loss };

/*
{
  "責務": { "DomainGame": "1局の専門領域と候補側から見た結果の組を保持する" },
  "フィールド": {
    "domain": "局面の専門領域。対局中の注目局面で決める",
    "outcome": "候補側から見た結果"
  }
}
*/
struct DomainGame {
    PhaseDomain domain{PhaseDomain::Opening};
    MatchOutcome outcome{MatchOutcome::Draw};
};

/*
{
  "責務": { "DomainTallies": "専門領域ごとの対局結果を、PhaseDomain の値を添字として保持する" },
  "補足": ["添字は static_cast<std::size_t>(PhaseDomain) で得る。3要素の固定長"]
}
*/
using DomainTallies = std::array<MatchTally, 3>;

/*
{
  "責務": { "tally_by_domain": "1局ごとの結果を専門領域別の MatchTally に集計する（専門領域別勝率の材料、#435）" },
  "処理": ["各局の専門領域の添字の MatchTally に、結果を勝ち・引き分け・負けとして1件加える", "入力の順序に依存しない"],
  "引数": { "games": "専門領域と結果を並べた対局列。空でもよい" },
  "戻り値": { "tallies": "専門領域ごとの集計。対局が無い領域は全て 0" },
  "エラー": { "std::invalid_argument": "専門領域または結果の値が定義外" }
}
*/
[[nodiscard]] DomainTallies tally_by_domain(std::span<const DomainGame> games);

/*
{
  "責務": { "promote_from_match": "対局結果の判定が Promoted の時だけ、候補の組を Champion 組へ昇格する（対局結果から昇格へ流す処理、#435）" },
  "処理": [
    "decide_promotion で候補の対局結果を判定する",
    "判定が Promoted の時だけ ChampionSlot::promote で候補を現行にする",
    "判定が保留・不採用の時は候補を使わず、Champion 組を変えない"
  ],
  "引数": {
    "slot": "昇格先の Champion 組",
    "candidate": "候補の checkpoint 組",
    "tally": "候補と基準の対局結果",
    "options": "昇格判定の閾値"
  },
  "戻り値": { "decision": "判定結果。昇格した時は promote が true" },
  "エラー": { "std::invalid_argument": "判定の閾値が不正、候補の組が不完全、または候補の版が現行と同じ（判定が Promoted の時のみ）" },
  "副作用": ["昇格した時だけ slot の現行と前段を変える。例外時は slot を変えない"]
}
*/
[[nodiscard]] PromotionDecision promote_from_match(ChampionSlot& slot, ChampionSet candidate, const MatchTally& tally,
                                                   const PromotionOptions& options = {});

/*
{
  "責務": { "HoldoutRatios": "学習・選抜・最終 holdout へ割り当てるグループの比率を保持する（初期値は暫定、#435）" },
  "フィールド": {
    "train": "学習に使うグループの比率",
    "select": "候補の選抜に使うグループの比率",
    "holdout": "最終評価だけに使うグループの比率"
  },
  "補足": ["既定値は暫定（#435）。合計が 1 でなければ split_holdout が拒否する"]
}
*/
struct HoldoutRatios {
    double train{0.7};    // 暫定（#435）
    double select{0.15};  // 暫定（#435）
    double holdout{0.15}; // 暫定（#435）
};

/*
{
  "責務": { "HoldoutSplit": "学習・選抜・最終 holdout に分けたグループのキーを保持する" },
  "フィールド": {
    "train": "学習に使うグループのキー（昇順）",
    "select": "選抜に使うグループのキー（昇順）",
    "holdout": "最終評価に使うグループのキー（昇順）"
  },
  "補足": ["3つの集合は互いに素で、入力のキーをすべて含む"]
}
*/
struct HoldoutSplit {
    std::vector<std::uint64_t> train;
    std::vector<std::uint64_t> select;
    std::vector<std::uint64_t> holdout;
};

/*
{
  "責務": { "split_holdout": "対局相手などのグループ単位で、学習・選抜・最終 holdout を互いに素に分ける（学習・選抜・最終 holdout の分離と未見相手の検証の材料、#435）" },
  "処理": [
    "比率が有限かつ0以上で、合計が 1 であることを確かめる",
    "グループのキーが重複しないことを確かめる",
    "seed と各キーから決まるハッシュの順に並べ、同じ入力・seed なら同じ分割になるようにする",
    "比率に従って件数を配分する（最大剰余法。比率0の集合には件数を配らない）",
    "先頭から train・select・残りを holdout へ割り当て、各集合を昇順に整える"
  ],
  "引数": {
    "group_keys": "分割するグループのキー（対局相手の ID など）。空でもよい",
    "ratios": "学習・選抜・holdout の比率",
    "seed": "分割の乱数種"
  },
  "戻り値": { "split": "互いに素な3集合" },
  "エラー": { "std::invalid_argument": "比率が負・非有限・合計が 1 でない、またはキーが重複する" },
  "副作用": { "なし": "入力は変更しない" },
  "補足": ["同じキーは必ず同じ集合へ入るため、相手単位の分離に使う。局面単位の分離は呼び出し側がキーを局面にして行う"]
}
*/
[[nodiscard]] HoldoutSplit split_holdout(std::span<const std::uint64_t> group_keys, const HoldoutRatios& ratios,
                                         std::uint64_t seed);

/*
{
  "責務": { "PositionEntry": "局面の ID と、同じ対局・同じ相手などをまとめるグループのキーを保持する（#435）" },
  "フィールド": {
    "position_id": "局面の一意な ID。同じ ID を2回入れると拒否する",
    "group_key": "同じ値の局面は同じ集合へ入るグループのキー。局面単位で分けたい時は position_id と同じ値にする"
  },
  "補足": ["group_key の値が同じ局面は学習・選抜・holdout の同じ集合に入る（#435）"]
}
*/
struct PositionEntry {
    std::uint64_t position_id{0}; // 局面の一意な ID（#435）
    std::uint64_t group_key{0};   // 同じ値の局面は同じ集合へ入る（#435）
};

/*
{
  "責務": { "split_holdout_positions": "局面を学習・選抜・最終 holdout に分ける。同じグループの局面は同じ集合に入れ、グループの割当は split_holdout と同じ規則（局面 ID や group_key のハッシュ、同じ比率、#435）で決める" },
  "処理": [
    "局面 ID が重複しないことを確かめる",
    "group_key の重複を除き、split_holdout で各グループを3集合のいずれかへ割り当てる（比率の検査もこの中で行う）",
    "各局面を、自分の group_key が割り当てられた集合へ入れる",
    "各集合の局面 ID を昇順に整える"
  ],
  "引数": {
    "positions": "分ける局面。空でもよい",
    "ratios": "学習・選抜・holdout の比率（既定は暫定、#435）",
    "seed": "分割の乱数種"
  },
  "戻り値": { "split": "局面 ID を入れた互いに素な3集合。全局面を含む" },
  "エラー": { "std::invalid_argument": "比率が不正、または局面 ID が重複する" },
  "副作用": { "なし": "入力は変更しない" },
  "補足": ["group_key を局面 ID と同じ値にすると局面単位の分離になる。対局相手単位で分けたい時は相手の ID を group_key にする（#435）"]
}
*/
[[nodiscard]] HoldoutSplit split_holdout_positions(std::span<const PositionEntry> positions,
                                                   const HoldoutRatios& ratios, std::uint64_t seed);

} // namespace kadoka::shogi::m2cts
