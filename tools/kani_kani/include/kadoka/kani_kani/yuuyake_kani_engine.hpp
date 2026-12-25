#pragma once

// {
//   責務: [夕焼けガニ（カニカニ銀専門の公式AI）をCoreのEngineとして動かす。専門領域内では専門手を選び、専門外では汎用探索へ fallback する],
//   依存: [kadoka_shogi_core（合法手・局面遷移・終局）] [kadoka_shogi_alpha_beta（汎用 fallback と評価関数）] [kadoka_shogi_best_manifest（競技個体）]
// }

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/kani_kani/crab_analysis.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace kadoka::kanikani {

// 登録ID（Registry ID）の識別子
inline constexpr const char* kYuuyakeKaniId = "yuuyake_kani";

// 比較用の汎用基準（専門の判定を使わない同じ探索）の登録ID
inline constexpr const char* kPureKaniGeneralReferenceId = "pure_kani_general_reference_v1";

/*
{
  "責務": { "KaniMode": "探索の方式を表す" },
  "値": {
    "Specialist": "専門領域の判定を使い、専門手を選ぶ（夕焼けガニ本体）",
    "GeneralReference": "専門の判定を使わず汎用探索だけを行う（比較用の基準）"
  },
  "補足": ["GeneralReference は Specialist と同じ探索器で、専門の処理だけを外した対照である"]
}
*/
enum class KaniMode : unsigned char {
    Specialist,
    GeneralReference,
};

/*
{
  "責務": { "YuuyakeKaniOptions": "夕焼けガニの設定を保持する" },
  "フィールド": {
    "thresholds": "専門領域の信頼度の境界値（仮の値 #341）",
    "minimax_depth": "根手の評価に使う固定深さのminimax（search の depth_limit があればそれを使う）。仮の値 #341",
    "default_node_limit": "search の node_limit が無い時のノード数の上限。仮の値 #341",
    "crab_weight_cp": "CrabAttackUtility 1単位を何 centipawn の加点にするか。仮の値 #341",
    "kani_origin": "カニカニ銀の系譜（DESCENDANT の判定）を持つ対局か",
    "cache_capacity": "同一局面の結果を覚える上限件数（時間制限が無い時だけ使う）。仮の値 #341",
    "mode": "探索の方式"
  },
  "補足": ["既定値は暫定の設定。変えた時は設定の hash も変える", "仮の値は League の結果で自動調整する前の初期値（#341）"]
}
*/
struct YuuyakeKaniOptions {
    TerritoryThresholds thresholds{};
    int minimax_depth = 2;                   // 仮の値 #341
    std::int64_t default_node_limit = 20000; // 仮の値 #341
    int crab_weight_cp = 100;                // 仮の値 #341
    bool kani_origin = false;
    std::size_t cache_capacity = 4096; // 仮の値 #341
    KaniMode mode = KaniMode::Specialist;
};

/*
{
  "責務": { "YuuyakeKaniEngine": "夕焼けガニの根手選択をCoreのEngineとして動かす。合法手・終局判定はCoreに従い、独自の合法手生成をしない" },
  "処理": [
    "合法手を生成し、無ければ投了相当の結果を返す",
    "専門領域の信頼度が低ければ汎用 fallback（αβ）へ渡す",
    "専門領域内では各根手を固定深さのminimaxで評価し、CrabAttackUtility を加点する",
    "専門手の評価損が entry_tolerance_cp 以下なら専門手を、超えれば汎用の最善手を選ぶ",
    "時間切れ・ノード上限では完了した根手の中から選び、無ければ最初の合法手を返す（合法fallback）"
  ],
  "フィールド": {
    "options_": "設定（構築時に固定）",
    "cache_": "同一局面の結果（時間制限が無い時だけ使う）",
    "cache_hits_": "キャッシュの命中数"
  },
  "補足": [
    "評価器は alpha_beta::MaterialEvaluator に固定する（対照群と同じ評価器）",
    "相手の協力を前提にしない。手番側の視点のスコアを返す"
  ]
}
*/
class YuuyakeKaniEngine final : public shogi::Engine {
  public:
    using shogi::Engine::search;

    // {
    //   責務: [YuuyakeKaniEngine: 設定を保持して探索器を作る],
    //   引数: [options: 夕焼けガニの設定],
    //   戻り値: [engine: 作った探索器],
    //   副作用: [なし],
    //   エラー: [minimax_depth が1未満、default_node_limit が1未満、crab_weight_cp が負ならinvalid_argument]
    // }
    explicit YuuyakeKaniEngine(YuuyakeKaniOptions options = {});

    // {
    //   責務: [name: Engineの表示名（Registry ID）を返す],
    //   戻り値: [name: 方式に応じて "yuuyake_kani" または汎用基準の登録ID],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::string name() const override;

    // {
    //   責務: [search: 局面の根手を専門判定と汎用探索で選ぶ],
    //   処理: [1: 合法手を生成する] [2: キャッシュを確かめる] [3: 専門の信頼度で汎用 fallback か専門選択かを決める] [4: 結果を覚える],
    //   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限（node_limit・time_limit・depth_limit）],
    //   戻り値: [result: 合法手（無ければ空）・評価値（手番側の視点）・使ったノード数・深さ・停止理由と状態の説明],
    //   副作用: [キャッシュに結果を覚える（時間制限が無い時だけ）],
    //   エラー: [なし（不正な制限は既定値に置き換える）]
    // }
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;

    // {
    //   責務: [cache_hits: キャッシュの命中数を返す（検査と telemetry 用）],
    //   戻り値: [hits: 命中数],
    //   副作用: [なし],
    //   エラー: [なし]
    // }
    [[nodiscard]] std::size_t cache_hits() const noexcept;

  private:
    YuuyakeKaniOptions options_;
    std::unordered_map<std::string, shogi::SearchResult> cache_;
    std::size_t cache_hits_ = 0;
};

// {
//   責務: [make_yuuyake_kani_participant: Registryに登録する夕焼けガニの競技個体を作る],
//   引数: [なし],
//   戻り値: [participant: family・層・種別・モデル参照・設定hashとIDを設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] kadoka::best::Participant make_yuuyake_kani_participant();

// {
//   責務: [make_kani_general_reference_participant: 比較用の汎用基準（専門判定なし）の競技個体を作る],
//   引数: [なし],
//   戻り値: [participant: 汎用基準の設定hashとIDを設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] kadoka::best::Participant make_kani_general_reference_participant();

} // namespace kadoka::kanikani
