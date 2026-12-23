#pragma once

/*
{
  "責務": "酒酔いアメーバの根手選択をCoreのEngineとして提供し、失敗類型・Registry用の個体情報・Pure版の設定を提供する",
  "依存": ["kadoka_shogi_core（合法手・終局・千日手）", "kadoka_shogi_alpha_beta（αβ探索）", "kadoka_shogi_best_manifest（競技個体）"]
}
*/

#include "kadoka/amoeba/population.hpp"
#include "kadoka/best/manifest.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::amoeba {

/*
{
  "責務": { "FailureKind": "酒酔いアメーバの失敗類型を識別する" },
  "値": {
    "DrunkCapture": "目先の1枚に釣られ大損する",
    "PopulationCollapse": "自軍の個体数が急減する",
    "BadTrade": "捕獲連鎖の後に個体数で負ける",
    "KingNeglect": "増殖欲求で王が危険になる",
    "Hoarding": "持ち駒を集めるだけで使えない",
    "FalseGrowth": "一時的な増加がすぐ回収される",
    "ValueBlindness": "個体数に偏り重要な駒差を無視する",
    "GrowthStagnation": "捕獲機会を作れず停滞する"
  }
}
*/
enum class FailureKind : std::uint8_t {
    DrunkCapture,
    PopulationCollapse,
    BadTrade,
    KingNeglect,
    Hoarding,
    FalseGrowth,
    ValueBlindness,
    GrowthStagnation,
};

/*
{
  "責務": { "failure_kind_name": "失敗類型を保存形式の固定名へ変換する" },
  "引数": { "kind": "変換する失敗類型" },
  "戻り値": { "name": "snake_case の固定名" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "既知の値のみを扱う" }
}
*/
[[nodiscard]] std::string_view failure_kind_name(FailureKind kind) noexcept;

/*
{
  "責務": { "AmoebaOptions": "酒酔いアメーバの探索と評価の設定を保持する" },
  "フィールド": {
    "name": "Engine の表示名（Registry ID）",
    "max_depth": "αβ探索の既定の深さ。暫定値 #325",
    "default_node_limit": "search の node_limit が無い時のノード上限。暫定値 #325",
    "weights": "個体数評価の重み",
    "capture_extension_plies": "捕獲する根手に与える探索延長（手数）。暫定値 #325",
    "avoid_perpetual_loss": "根手が連続王手の千日手で自軍の負けになる時、他の合法手へ置き換えるか",
    "score_repetition_draw": "履歴つきの要求で、千日手の引分けを0点として他の根手と比べるか"
  },
  "補足": ["既定値は Issue #325 の既存値。変えた時は設定の hash も変える"]
}
*/
struct AmoebaOptions {
    std::string name = "sakeyoi_amoeba_v1";
    int max_depth = 3;                        // 暫定値 #325
    std::int64_t default_node_limit = 200000; // 暫定値 #325
    PopulationWeights weights{};
    int capture_extension_plies = 1; // 暫定値 #325
    bool avoid_perpetual_loss = true;
    bool score_repetition_draw = true; // 暫定値 #325
};

/*
{
  "責務": { "pure_population_options": "個体数だけで根手を選ぶPure版（pure_piece_population_maximizer_v1）の設定を返す" },
  "処理": ["深さ1、駒価値の補正0、捕獲延長0の設定を作る"],
  "戻り値": { "options": "Pure版の設定" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない" }
}
*/
[[nodiscard]] AmoebaOptions pure_population_options();

/*
{
  "責務": { "pure_capture_growth_options": "捕獲の延長を持つ参照版（pure_capture_growth_search_v1）の設定を返す" },
  "処理": ["深さ2、駒価値の補正0、捕獲延長1の設定を作る（#317 の参照候補、数値は暫定 #325）"],
  "戻り値": { "options": "参照版の設定" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない" }
}
*/
[[nodiscard]] AmoebaOptions pure_capture_growth_options();

/*
{
  "責務": { "AbComparisonVariant": "A/B比較で使う、個体数の設定の組合せを1方式として保持する" },
  "フィールド": {
    "key": "比較表で使う方式の固定名（snake_case）",
    "options": "その方式の探索と評価の設定（名前は ab_ で始まる）"
  },
  "補足": [
    "学習版（Population Forecast）・適応リスク・駒得の対照は依存先が未実装のため含めない（doc/ai/SAKEYOI_AMOEBA_V1.md の未実装を参照）",
    "公式版（sakeyoi_amoeba_v1）は population + 駒価値の補正の方式に当たるため、比較では公式版を使う"
  ]
}
*/
struct AbComparisonVariant {
    std::string key;
    AmoebaOptions options;
};

/*
{
  "責務": { "ab_comparison_variants": "A/B比較の方式のうち、既存の設定だけで作れる3方式を返す" },
  "処理": [
    "深さ1・捕獲延長0・駒価値0の個体数だけの貪欲方式を作る（pure_count_greedy）",
    "深さ2・捕獲延長0・駒価値0の1手先の応手を見る方式を作る（count_shallow_reply）",
    "既定の深さ（3）・捕獲延長1・駒価値0のαβ方式を作る（population_alpha_beta）"
  ],
  "戻り値": { "variants": "方式の固定名と設定の一覧（上の順）" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない" },
  "補足": ["深さ・捕獲延長は #325 の既存の値（公式版・Pure版・参照版）の桁に合わせた。Issue #325 は数値を指定していない"]
}
*/
[[nodiscard]] std::vector<AbComparisonVariant> ab_comparison_variants();

/*
{
  "責務": { "AmoebaTelemetry": "1回の根手選択の個体数と捕獲の観測値を保持する" },
  "フィールド": {
    "before": "探索前の自軍視点の個体数",
    "after": "選んだ根手の後の自軍視点の個体数",
    "captures": "手番側の合法な捕獲手の数",
    "recapturable": "取り返される捕獲手の数",
    "depth_reached": "完了した探索の深さ",
    "nodes": "使ったノード数",
    "repetition_override": "連続王手の千日手を避けて根手を置き換えたか",
    "repetition_draw_moves": "千日手による引分けになる根手の数（履歴つきの要求だけ数える）"
  }
}
*/
struct AmoebaTelemetry {
    PopulationCount before{};
    PopulationCount after{};
    int captures = 0;
    int recapturable = 0;
    int depth_reached = 0;
    std::uint64_t nodes = 0;
    bool repetition_override = false;
    int repetition_draw_moves = 0;
};

/*
{
  "責務": { "SakeyoiAmoebaEngine": "個体数を主目的とするαβ探索の根手選択をCoreのEngineとして動かす。合法手・終局・千日手はCoreに従う" },
  "処理": [
    "合法手を生成し、無ければ負けの評価を返す",
    "PopulationEvaluator を葉の評価にして αβ 探索を反復深化で行う（捕獲する根手は探索を延長する）",
    "履歴つきの要求では、選んだ根手が連続王手の千日手で自軍の負けになるなら他の合法手へ置き換える",
    "予算切れでも合法手の先頭を返す（合法fallback）"
  ],
  "フィールド": { "options_": "探索の設定（構築時に固定）" },
  "補足": [
    "局面は変更しない",
    "詰みは PopulationEvaluator より上位（kMateScore）として探索に入る"
  ]
}
*/
class SakeyoiAmoebaEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    /*
    {
      "責務": { "SakeyoiAmoebaEngine": "設定を検査して探索器を作る" },
      "引数": { "options": "探索の設定" },
      "戻り値": { "engine": "作った探索器" },
      "エラー": { "std::invalid_argument": "max_depth・default_node_limit が1未満、capture_extension_plies が負、または重みが不正" }
    }
    */
    explicit SakeyoiAmoebaEngine(AmoebaOptions options = {});

    /*
    {
      "責務": { "name": "Engine の表示名を返す" },
      "戻り値": { "name": "設定の name" },
      "副作用": { "なし": "読み取りのみ" },
      "エラー": { "なし": "例外を投げない" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "history_aware": "履歴つき search を使うかを返す" },
      "戻り値": { "aware": "千日手の判定に履歴を使うため true" },
      "副作用": { "なし": "読み取りのみ" },
      "エラー": { "なし": "例外を投げない" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴なしで根手を選ぶ（千日手の回避は行わない）" },
      "処理": ["run に履歴なしで委譲する"],
      "引数": {
        "position": "探索する局面（変更しない）",
        "limits": "時間・ノード・深さの制限"
      },
      "戻り値": { "result": "合法手・評価値（手番側の視点）・ノード数・深さ・説明" },
      "副作用": { "なし": "局面は変更しない" },
      "エラー": { "なし": "不正な制限は既定値へ置き換える" }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": { "search": "履歴つきの要求で根手を選び、連続王手の千日手で負ける手を避ける" },
      "処理": [
        "履歴の末尾と探索局面が一致するかを確かめる",
        "run に履歴つきで委譲する"
      ],
      "引数": { "request": "局面・制限・履歴をまとめた要求" },
      "戻り値": { "result": "探索結果" },
      "副作用": { "なし": "履歴と局面は変更しない" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

    /*
    {
      "責務": { "last_telemetry": "直前の根手選択の観測値を返す" },
      "戻り値": { "telemetry": "直前の観測値（まだ選択していなければ既定値）" },
      "副作用": { "なし": "読み取りのみ" },
      "エラー": { "なし": "例外を投げない" }
    }
    */
    [[nodiscard]] const AmoebaTelemetry& last_telemetry() const noexcept;

  private:
    /*
    {
      "責務": { "run": "根手を選ぶ共通処理" },
      "処理": [
        "合法手を生成し、無ければ負けの評価を返す",
        "αβ探索を実行し、捕獲する根手に延長を与える",
        "履歴がある時は連続王手の千日手で負ける根手を置き換える",
        "観測値を telemetry_ に保存する"
      ],
      "引数": {
        "position": "探索する局面",
        "limits": "探索の制限",
        "use_history": "履歴を使うか",
        "history": "履歴（use_history が true の時だけ使う）"
      },
      "戻り値": { "result": "探索結果" },
      "副作用": { "telemetry_": "観測値を書き換える" },
      "エラー": { "なし": "例外を投げない（履歴の検査は呼び出し側）" }
    }
    */
    shogi::SearchResult run(const shogi::Position& position, const shogi::SearchLimits& limits, bool use_history,
                            std::span<const shogi::Position> history);

    AmoebaOptions options_;
    AmoebaTelemetry telemetry_{};
};

/*
{
  "責務": { "make_sakeyoi_amoeba_participant": "Registry に登録する 酒酔いアメーバ の競技個体を作る" },
  "引数": { "options": "個体の設定。既定は公式版" },
  "戻り値": { "participant": "family・モデル参照・設定 hash と ID を設定した個体" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない" }
}
*/
[[nodiscard]] kadoka::best::Participant make_sakeyoi_amoeba_participant(const AmoebaOptions& options = {});

/*
{
  "責務": { "make_sakeyoi_amoeba_manifest": "公式「酒酔いアメーバ」の kadoka.best_manifest.v1 を作る（raw 層、モデル参照と設定 hash を含む）" },
  "処理": [
    "layer を raw、model を name と version v1 にする",
    "探索・評価の設定を config に入れ、refresh_config_hash で hash を計算する",
    "validate_manifest で検査できる形にして返す"
  ],
  "引数": { "options": "公式版の設定。既定は公式版" },
  "戻り値": { "manifest": "設定 hash を含む manifest" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない（検証は呼び出し側の validate_manifest で行う）" },
  "補足": ["package_version は 1.0.0 の暫定値 #325"]
}
*/
[[nodiscard]] kadoka::best::KadokaBestManifest make_sakeyoi_amoeba_manifest(const AmoebaOptions& options = {});

} // namespace kadoka::amoeba
