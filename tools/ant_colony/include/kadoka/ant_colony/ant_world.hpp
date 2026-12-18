#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace kadoka::ant_colony {

// 物理世界の版。固定刻みの更新則を変えたら必ず上げる。 (#324)
inline constexpr std::string_view kAntWorldEngineVersion = "ant_world_v1";

// 餌の特徴チャネル数。環境符号化（move -> food）の出力次元と一致させる。 (#324)
inline constexpr std::size_t kFoodFeatureCount = 4;

// 1 tick の更新で使う固定の時間刻み。値を変えると再現性の記録と合わなくなる。 (#324)
inline constexpr double kFixedTimeStep = 1.0;

/*
{
  "責務": { "DeterministicRng": "同じseedなら同じ列を返す、外部依存のない擬似乱数を提供する" },
  "フィールド": { "state_": "splitmix64の内部状態" },
  "処理": ["seedから状態を作る", "splitmix64で状態を進めて64bit値を返す", "上位53bitから[0,1)の実数を作る"],
  "補足": ["標準ライブラリの分布を使わないため、処理系が変わっても同じ列になる", "乱数の消費順は呼び出し順で決まる"]
}
*/
class DeterministicRng {
  public:
    // 責務: seedから乱数列を開始する
    // 引数: seed は乱数の初期値
    explicit DeterministicRng(std::uint64_t seed) noexcept;

    // 責務: 次の64bit値を返し内部状態を進める
    // 戻り値: 一様な64bit値
    [[nodiscard]] std::uint64_t next_u64() noexcept;

    // 責務: [0,1)の一様な実数を返す
    // 戻り値: 0以上1未満の実数
    [[nodiscard]] double next_unit() noexcept;

    // 責務: [-1,1)の一様な実数を返す
    // 戻り値: -1以上1未満の実数
    [[nodiscard]] double next_signed() noexcept;

  private:
    std::uint64_t state_{0};
};

/*
{
  "責務": { "Vec2": "2次元の位置または速度を保持する" },
  "フィールド": { "x": "横方向の成分", "y": "縦方向の成分" },
  "処理": ["値を保持する"],
  "補足": ["単位は盤面の一辺を1とした相対値"]
}
*/
struct Vec2 {
    double x{0.0};
    double y{0.0};
};

/*
{
  "責務": { "Obstacle": "円形の静的障害物を保持する" },
  "フィールド": { "center": "中心位置", "radius": "半径" },
  "処理": ["中心と半径を保持する"],
  "補足": ["v1の既定値は空。障害物の応答は genome の obstacle_response で決まる (#324)"]
}
*/
struct Obstacle {
    Vec2 center{};
    double radius{0.0};
};

/*
{
  "責務": { "FoodSite": "1つの餌（合法手1つに対応）の位置と特徴を保持する" },
  "フィールド": {
    "food_id": "餌の識別子。合法手の food_id と1対1",
    "position": "盤面上の位置",
    "radius": "到達判定の半径",
    "features": "符号化された客観的特徴（捕獲・成り・駒打ち・駒種）。評価値は含まない"
  },
  "処理": ["値を保持する"],
  "補足": ["features の意味は food_encoding.hpp の encode_move_features を参照する"]
}
*/
struct FoodSite {
    std::size_t food_id{0};
    Vec2 position{};
    double radius{0.0};
    std::array<double, kFoodFeatureCount> features{};
};

/*
{
  "責務": { "AntBehavior": "アリ1匹の行動パラメータを保持する。遺伝子から変換して使う" },
  "フィールド": {
    "movement_tendency": "移動の積極性 [0,1]",
    "speed": "最大速度（盤面の一辺/tick）",
    "acceleration": "餌刺激に対する加速の強さ [0,1]",
    "turning_response": "左右の刺激差への旋回の強さ [0,1]",
    "sensor_angle": "左右の感覚方向の角度（rad）",
    "sensor_range": "感覚の届く距離",
    "food_response": "餌刺激の重み [0,2]",
    "pheromone_sensitivity": "フェロモンへの反応の強さ [0,1]",
    "pheromone_deposit_rate": "フェロモンを置く量 [0,1]",
    "pheromone_type_preference": "2種類のフェロモンのうち channel1 の重み [0,1]",
    "neighbor_attraction": "近くの個体への引力（負で斥力）[-1,1]",
    "obstacle_response": "障害物や境界で跳ね返る際の減衰 [0,1]",
    "exploration_tendency": "ランダムな旋回の強さ [0,1]",
    "inertia": "速度を保つ割合 [0,0.99]",
    "noise": "雑音の強さ [0,1]",
    "memory_rate": "直前の旋回を保つ割合 [0,1]",
    "decision_threshold": "収束判定の閾値 [0,1]。0.5 + 0.5倍の占有率で収束とみなす",
    "food_channel_gain": "餌の特徴チャネルごとの重み [0,1]",
    "ant_count": "アリの数 [8,256]"
  },
  "処理": ["値を保持する"],
  "補足": ["範囲の検査は genome.hpp の validate_genome が行う", "memory_rate は旋回の慣性として使う (#324)"]
}
*/
struct AntBehavior {
    double movement_tendency{0.5};
    double speed{0.01};
    double acceleration{0.5};
    double turning_response{0.5};
    double sensor_angle{0.6};
    double sensor_range{0.2};
    double food_response{1.0};
    double pheromone_sensitivity{0.5};
    double pheromone_deposit_rate{0.5};
    double pheromone_type_preference{0.5};
    double neighbor_attraction{0.0};
    double obstacle_response{0.5};
    double exploration_tendency{0.3};
    double inertia{0.5};
    double noise{0.2};
    double memory_rate{0.5};
    double decision_threshold{0.5};
    std::array<double, kFoodFeatureCount> food_channel_gain{};
    std::size_t ant_count{64};
};

/*
{
  "責務": { "WorldSpec": "盤面の大きさと判定の設定を保持する" },
  "フィールド": {
    "arena_size": "正方形の盤面の一辺",
    "pheromone_grid": "フェロモン格子の一辺の分割数",
    "food_capture_radius_scale": "餌の到達判定半径の、格子間隔に対する倍率"
  },
  "処理": ["値を保持する"],
  "補足": ["既定値は v1 の仮の値。実測後に決める (#324)"]
}
*/
struct WorldSpec {
    double arena_size{1.0};
    std::size_t pheromone_grid{32};
    double food_capture_radius_scale{0.4}; // 仮の値 (#324)
};

/*
{
  "責務": { "AntState": "1匹のアリの位置と速度を保持する" },
  "フィールド": { "position": "位置", "velocity": "速度", "heading_memory": "直前の旋回量" },
  "処理": ["値を保持する"],
  "補足": []
}
*/
struct AntState {
    Vec2 position{};
    Vec2 velocity{};
    double heading_memory{0.0};
};

/*
{
  "責務": { "AntWorld": "固定刻みで動くアリの物理世界。餌への集まりを数える" },
  "フィールド": {
    "spec_": "盤面設定",
    "behavior_": "アリ1匹の行動パラメータ",
    "foods_": "餌の一覧（food_id の順）",
    "obstacles_": "障害物の一覧",
    "ants_": "アリの状態",
    "pheromone_": "2チャネルのフェロモン格子",
    "food_buckets_": "餌を探すための空間格子",
    "rng_": "乱数",
    "tick_": "経過 tick",
    "window_sum_": "最後N tickの餌ごとの個体数の合計",
    "window_history_": "直近N tickの餌ごとの個体数"
  },
  "処理": [
    "餌を空間格子へ登録する",
    "各 tick で感覚・旋回・速度・位置・フェロモンを更新する",
    "各アリは最も近い餌1つに数え、重複を排除する",
    "直近N tickの平均を集計に使う"
  ],
  "補足": [
    "同じ入力と seed なら同じ結果になる（同一実行環境）",
    "速度と位置は同一 tick 内で同期更新する（旧位置を読む）",
    "物理は判断の一部であり、描画とは分離する"
  ]
}
*/
class AntWorld {
  public:
    // 責務: 餌・障害物・行動パラメータから世界を作り、アリを seed で配置する
    // 引数: spec は盤面設定, foods は food_id 順の餌, obstacles は障害物, behavior は行動, seed は乱数の初期値, window は集計の窓の tick 数
    // 戻り値: 作成された世界
    // エラー: 餌が空、窓が0、アリが0、または行動の値が範囲外のとき std::invalid_argument
    AntWorld(WorldSpec spec, std::vector<FoodSite> foods, std::vector<Obstacle> obstacles, AntBehavior behavior,
             std::uint64_t seed, std::size_t window);

    // 責務: 1 tick 進める
    // 処理: [感覚を取る, 旋回と速度を決める, 位置を更新して境界と障害物で跳ね返す, フェロモンを置いて拡散させる, 個体数を窓へ記録する]
    // 副作用: アリの状態、フェロモン格子、窓の記録を書き換える
    void step();

    // 責務: 指定 tick 数だけ step を呼ぶ
    // 引数: ticks は進める tick 数
    void run(std::size_t ticks);

    // 責務: 現在の瞬間の個体数を餌ごとに数える（各アリは最も近い餌1つにだけ数える）
    // 戻り値: food_id 順の個体数
    [[nodiscard]] std::vector<std::size_t> instantaneous_counts() const;

    // 責務: 直近N tickの餌ごとの平均個体数を返す
    // 戻り値: food_id 順の平均。記録が無ければ全て0
    [[nodiscard]] std::vector<double> window_mean_counts() const;

    // 責務: 直近N tickの合計の中で最も多い餌の占有率を返す
    // 戻り値: 0以上1以下の占有率。合計が0なら0
    [[nodiscard]] double leader_share() const;

    // 責務: 現在の経過 tick を返す
    [[nodiscard]] std::size_t tick() const noexcept {
        return tick_;
    }

    // 責務: アリの状態を返す（テストと検査用）
    [[nodiscard]] const std::vector<AntState>& ants() const noexcept {
        return ants_;
    }

    // 責務: 餌の一覧を返す
    [[nodiscard]] const std::vector<FoodSite>& foods() const noexcept {
        return foods_;
    }

    // 責務: 数値が有限かどうかを確認する（物理の不安定の検出）
    // 戻り値: 全アリの位置と速度が有限なら true
    [[nodiscard]] bool all_finite() const;

    // 責務: 集計で使う窓の tick 数を返す
    [[nodiscard]] std::size_t window() const noexcept {
        return window_;
    }

  private:
    // 責務: 餌の空間格子を作る
    void build_food_buckets();
    // 責務: 点の近くにある餌の添字を列挙する
    // 引数: point は中心, radius は範囲
    // 戻り値: 範囲内の餌の添字（餌の到達判定とは別の探索用）
    [[nodiscard]] std::vector<std::size_t> foods_near(Vec2 point, double radius) const;
    // 責務: 点の餌の刺激を計算する
    // 引数: point は感覚点, range は感覚の届く距離
    // 戻り値: 距離で減衰した餌刺激の合計
    [[nodiscard]] double food_stimulus(Vec2 point, double range) const;
    // 責務: 点のフェロモン濃度を、嗜好を反映して返す
    [[nodiscard]] double pheromone_at(Vec2 point) const;
    // 責務: フェロモンを置き、蒸発と拡散を行う
    void update_pheromone(const std::vector<bool>& found_food);
    // 責務: 窓へ現在の個体数を記録する
    void record_window();
    // 責務: 指定した位置が属する格子の添字を返す
    [[nodiscard]] std::size_t pheromone_cell(Vec2 point, std::size_t channel) const;

    WorldSpec spec_{};
    AntBehavior behavior_{};
    std::vector<FoodSite> foods_{};
    std::vector<Obstacle> obstacles_{};
    std::vector<AntState> ants_{};
    std::vector<double> pheromone_{};
    std::vector<std::vector<std::size_t>> food_buckets_{};
    std::size_t bucket_side_{16};
    double bucket_size_{1.0};
    double max_food_radius_{0.0};
    DeterministicRng rng_;
    std::size_t tick_{0};
    std::size_t window_{1};
    std::vector<std::vector<std::size_t>> window_history_{};
    std::size_t window_next_{0};
    std::size_t window_filled_{0};
};

} // namespace kadoka::ant_colony
