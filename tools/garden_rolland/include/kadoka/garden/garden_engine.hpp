#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/garden/garden_features.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace kadoka::shogi::garden {

/* 機能の有無を表すビット。ablation（Pure/Reference）で使う */
inline constexpr std::uint32_t kFeatureTerritory = 1u << 0;
inline constexpr std::uint32_t kFeatureTempo = 1u << 1;
inline constexpr std::uint32_t kFeatureWaitingGraph = 1u << 2;
inline constexpr std::uint32_t kFeatureAttackGate = 1u << 3;
inline constexpr std::uint32_t kFeatureBishopDrop = 1u << 4;
inline constexpr std::uint32_t kFeatureKnightLaunch = 1u << 5;
inline constexpr std::uint32_t kFeatureTheoryBook = 1u << 6;
inline constexpr std::uint32_t kAllGardenFeatures = 0x7fu;

/*
{
  "責務": { "GardenEngineConfig": "空中庭園ロールランドの機能の有無と閾値を保持する" },
  "フィールド": {
    "features": "有効にする機能のビットの和（kFeature* の OR）",
    "territory_threshold": "この信頼度を下回ると汎用の fallback へ移る（#349 の既定値）",
    "book_min_confidence": "定跡の枝の確からしさがこの値以上なら既知の最善手を指す（#349 の既定値）"
  },
  "補足": ["territory 機能が無い場合は信頼度を 1 として扱い、fallback に移らない"]
}
*/
struct GardenEngineConfig {
    std::uint32_t features{kAllGardenFeatures};
    double territory_threshold{0.3};
    double book_min_confidence{0.5};
};

/*
{
  "責務": { "PureVariant": "Pure/Reference として 1 機能だけを使う個体の種類を表す（Issue #349 の 22 節）" },
  "値": {
    "KakugawariKoshikakeginBookV1": "pure_kakugawari_koshikakegin_book_v1（領域判定と定跡）",
    "TempoGeometryV1": "pure_tempo_geometry_v1（手番の順番）",
    "WaitingMoveGraphV1": "pure_waiting_move_graph_v1（手待ちグラフ）",
    "BishopDropGeometryV1": "pure_bishop_drop_geometry_v1（角打ち）",
    "KoshikakeginAttackGateV1": "pure_koshikakegin_attack_gate_v1（仕掛け）",
    "ResearchFrontierV1": "pure_research_frontier_v1（研究の frontier）"
  }
}
*/
enum class PureVariant : std::uint8_t {
    KakugawariKoshikakeginBookV1,
    TempoGeometryV1,
    WaitingMoveGraphV1,
    BishopDropGeometryV1,
    KoshikakeginAttackGateV1,
    ResearchFrontierV1,
};

/*
{
  "責務": { "pure_variant_id": "Pure/Reference の個体 ID を返す" },
  "引数": { "variant": "個体の種類" },
  "戻り値": { "id": "Registry の ID" }
}
*/
[[nodiscard]] std::string_view pure_variant_id(PureVariant variant);

/*
{
  "責務": { "pure_variant_config": "Pure/Reference の個体の設定（1 機能だけを有効にする）を返す" },
  "引数": { "variant": "個体の種類" },
  "戻り値": { "config": "機能の設定" }
}
*/
[[nodiscard]] GardenEngineConfig pure_variant_config(PureVariant variant);

/*
{
  "責務": { "GardenRollandEngine": "角換わり腰掛け銀の領域で、特徴と定跡を使って手を選ぶ Core 向けの Engine" },
  "処理": [
    "終端なら指さずに終える。合法手は Core の生成だけを使う",
    "定跡の枝が確からしければ、その既知の最善手を指す（新手に変えない）",
    "領域の信頼度が閾値未満、または中断要求があれば、汎用の fallback（駒得）で選ぶ",
    "それ以外は領域の信頼度で領域の評価と fallback を混ぜて、最大の手を指す",
    "千日手になる手は、他に手があれば避ける（Core の adjudicate_repetition）"
  ],
  "フィールド": { "config_": "機能と閾値", "book_": "定跡（空でもよい）", "cancel_": "中断要求の旗" },
  "補足": [
    "時間切れや中断でも必ず合法手を返す",
    "探索は 1 手先の評価だけで、深さの探索は行わない（#349 の既定の実装）"
  ]
}
*/
class GardenRollandEngine final : public Engine {
  public:
    /*
    {
      "責務": { "GardenRollandEngine": "設定と定跡を受けて Engine を作る" },
      "引数": {
        "config": "機能と閾値",
        "book": "定跡。nullptr なら定跡が無いものとして扱う"
      }
    }
    */
    explicit GardenRollandEngine(GardenEngineConfig config = {}, std::shared_ptr<const TheoryBook> book = nullptr);

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "garden_rolland" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴の無い局面を探索する" },
      "引数": {
        "position": "探索対象の局面",
        "limits": "時間・ノードの上限。1 手先の評価なので使わなくても合法手を返す"
      },
      "戻り値": { "result": "best_move は合法手。info は停止理由と領域の状態" },
      "副作用": { "状態": "なし" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "history_aware": "千日手の判定に履歴を使うため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理する。千日手の判定に実対局の履歴を使う" },
      "引数": { "request": "局面・上限・履歴。履歴が空でなければ末尾は局面と一致すること" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴の末尾が局面と一致しない場合" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "request_cancel": "中断を要求する。次の探索は fallback の合法手を返す" },
      "副作用": { "cancel_": "true になる" }
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": { "clear_cancel": "中断要求を取り消す" },
      "副作用": { "cancel_": "false になる" }
    }
    */
    void clear_cancel() noexcept;

    /*
    {
      "責務": { "cancel_requested": "中断要求が立っているかを返す" },
      "戻り値": { "requested": "立っていれば true" }
    }
    */
    [[nodiscard]] bool cancel_requested() const noexcept;

    /*
    {
      "責務": { "config": "設定を返す" },
      "戻り値": { "config": "機能と閾値" }
    }
    */
    [[nodiscard]] const GardenEngineConfig& config() const noexcept;

  private:
    /*
    {
      "責務": { "search_core": "探索の本体。両方の search から呼ばれる" },
      "処理": [
        "終端なら指さずに終える。合法手が無ければ同様",
        "定跡が確からしければ既知の最善手を返す",
        "各合法手の値を機能の有無で作り、領域の信頼度で混ぜる",
        "千日手になる手を避け、同点は USI の文字列の小さい方を選ぶ"
      ],
      "引数": {
        "position": "探索対象の局面",
        "history": "局面履歴。空なら千日手の判定を省く。末尾は position"
      },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] SearchResult search_core(const Position& position, std::span<const Position> history);

    GardenEngineConfig config_;
    std::shared_ptr<const TheoryBook> book_;
    std::atomic<bool> cancel_{false};
};

} /* namespace kadoka::shogi::garden */
