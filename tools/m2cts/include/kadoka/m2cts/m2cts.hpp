#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::shogi::m2cts {

// 専門家の数。長女・次女・三女の3体で固定する（Issue #435）
inline constexpr std::size_t kExpertCount = 3;

/*
{
  "責務": { "ExpertId": "龍門の三姉妹の専門家を表す。専門領域は初期カリキュラムであり、手数で固定しない" },
  "フィールド": {
    "Eldest": "長女。序盤の構想・駒組み・長期計画",
    "Second": "次女。中盤の攻防・駒の連携・戦術",
    "Third": "三女。終盤の寄せ・玉の安全・勝ちへの変換"
  },
  "補足": ["各専門家は全局面に対して有効な出力を返す。専門領域の重複を許す"]
}
*/
enum class ExpertId : std::uint8_t { Eldest = 0, Second = 1, Third = 2 };

/*
{
  "責務": { "expert_index": "ExpertId を配列の添字へ変換する" },
  "引数": { "id": "専門家ID" },
  "戻り値": { "index": "0 以上 kExpertCount 未満の添字" }
}
*/
[[nodiscard]] constexpr std::size_t expert_index(ExpertId id) noexcept {
    return static_cast<std::size_t>(id);
}

/*
{
  "責務": { "expert_name": "専門家IDを保存・記録用の固定名へ変換する" },
  "引数": { "id": "専門家ID" },
  "戻り値": { "name": "eldest・second・third のいずれか" }
}
*/
[[nodiscard]] const char* expert_name(ExpertId id) noexcept;

/*
{
  "責務": { "ValueCalibration": "専門家ごとの評価値（手番側視点のcp）を共通の勝敗尺度 [-1,1] へ校正する設定を保持する" },
  "フィールド": {
    "scale_cp": "cp を割る除数。1 以上であること。専門家ごとに違う尺度を同じ勝敗尺度へ揃える",
    "bias": "校正後に足す偏り。既定は 0"
  },
  "補足": ["校正は clamp((cp / scale_cp) + bias, -1, 1)。校正値の既定は初期設定であり学習済みの値ではない（#435）"]
}
*/
struct ValueCalibration {
    std::int32_t scale_cp{1000};
    double bias{0.0};
};

/*
{
  "責務": { "calibrate_value": "手番側視点の評価値cpを、共通の勝敗尺度 [-1,1] の手番側視点へ校正する" },
  "処理": ["cp を scale_cp で割り、bias を足し、[-1,1] に丸める"],
  "引数": { "cp_mover_view": "手番側視点の評価値（cp）", "calibration": "校正設定" },
  "戻り値": { "value": "手番側視点の校正済み評価値。[-1,1]" },
  "エラー": { "std::invalid_argument": "scale_cp が 1 未満、または bias が有限でない" }
}
*/
[[nodiscard]] double calibrate_value(std::int32_t cp_mover_view, const ValueCalibration& calibration);

/*
{
  "責務": { "ExpertQuery": "専門家へ渡す1局面の問い合わせを表す" },
  "フィールド": {
    "position": "評価する局面（寿命は呼び出し側が保証する）",
    "root": "探索の根の手番。value はこの手番から見た値で返す",
    "legal_moves": "Core が列挙した合法手。policy はこの順に並べる"
  }
}
*/
struct ExpertQuery {
    const Position* position{nullptr};
    Color root{Color::Black};
    std::span<const Move> legal_moves{};
};

/*
{
  "責務": { "ExpertOutput": "専門家1体の1局面に対する出力を、共通契約の形で保持する" },
  "フィールド": {
    "id": "出力した専門家",
    "bundle_version": "この出力を作ったバンドルの版。探索の固定版と違えば拒否する",
    "value_root": "根視点へ校正済みの評価値 [-1,1]",
    "policy": "合法手マスク後に正規化した事前確率。legal_moves と同じ並びで、合計は 1",
    "cost": "計算費用の単位（評価した局面数など）。0 以上"
  }
}
*/
struct ExpertOutput {
    ExpertId id{ExpertId::Eldest};
    std::string bundle_version;
    double value_root{0.0};
    std::vector<double> policy;
    double cost{0.0};
};

/*
{
  "責務": { "Expert": "専門家の共通インターフェース。全局面に有効な出力を返すか、返せない時は空を返す" },
  "補足": ["空を返した専門家は欠損として扱い、Router の重みからマスクされる"]
}
*/
class Expert {
  public:
    virtual ~Expert() = default;

    /*
    {
      "責務": { "id": "この専門家のIDを返す" },
      "戻り値": { "id": "ExpertId" }
    }
    */
    [[nodiscard]] virtual ExpertId id() const = 0;

    /*
    {
      "責務": { "bundle_version": "この専門家が属するバンドルの版を返す" },
      "戻り値": { "version": "バンドル版の文字列" }
    }
    */
    [[nodiscard]] virtual std::string bundle_version() const = 0;

    /*
    {
      "責務": { "evaluate": "1局面の校正済み value と合法手マスク済み policy を返す" },
      "引数": { "query": "局面・根手番・合法手" },
      "戻り値": { "output": "出力。評価できなければ空" }
    }
    */
    [[nodiscard]] virtual std::optional<ExpertOutput> evaluate(const ExpertQuery& query) const = 0;
};

/*
{
  "責務": { "HeuristicExpertKind": "固定評価器ベースの専門家の種類を表す" },
  "フィールド": {
    "Material": "駒の価値の差だけで評価する",
    "KingSafety": "駒の価値に玉周りの味方の駒の数を加えて評価する"
  }
}
*/
enum class HeuristicExpertKind : std::uint8_t { Material, KingSafety };

/*
{
  "責務": { "HeuristicExpertConfig": "固定評価器ベースの専門家の設定を保持する" },
  "フィールド": {
    "kind": "評価器の種類",
    "calibration": "value の校正設定",
    "policy_temperature_cp": "policy を softmax にする時の温度（cp）。1 以上",
    "cost_per_evaluation": "1 局面の評価の計算費用の単位"
  },
  "補足": ["学習済みモデルの代替であり、暫定の初期設定。学習済み専門家の接続は #435 の後続"]
}
*/
struct HeuristicExpertConfig {
    HeuristicExpertKind kind{HeuristicExpertKind::Material};
    ValueCalibration calibration{};
    std::int32_t policy_temperature_cp{200};
    double cost_per_evaluation{1.0};
};

/*
{
  "責務": { "HeuristicExpert": "固定評価器の1手先評価から value と policy を作る専門家（学習済みモデルが無い間の標準実装）" },
  "処理": [
    "value: 現局面の評価値を校正し、根視点へ符号を合わせる",
    "policy: 各合法手の1手先の評価（手番側視点）を softmax にして正規化する"
  ],
  "フィールド": { "id_": "専門家ID", "bundle_version_": "属するバンドルの版", "config_": "評価器と校正の設定" }
}
*/
class HeuristicExpert final : public Expert {
  public:
    /*
    {
      "責務": { "HeuristicExpert": "ID・バンドル版・設定から専門家を作る" },
      "引数": { "id": "専門家ID", "bundle_version": "バンドル版（空は不可）", "config": "設定" },
      "エラー": { "std::invalid_argument": "バンドル版が空、温度が1未満、校正が不正" }
    }
    */
    HeuristicExpert(ExpertId id, std::string bundle_version, HeuristicExpertConfig config);

    /*
    {
      "責務": { "id": "専門家IDを返す" },
      "戻り値": { "id": "ExpertId" }
    }
    */
    [[nodiscard]] ExpertId id() const override;

    /*
    {
      "責務": { "bundle_version": "バンドル版を返す" },
      "戻り値": { "version": "バンドル版" }
    }
    */
    [[nodiscard]] std::string bundle_version() const override;

    /*
    {
      "責務": { "evaluate": "校正済み value と正規化済み policy を返す" },
      "引数": { "query": "局面・根手番・合法手" },
      "戻り値": { "output": "出力。局面が無い、または合法手が空なら空" }
    }
    */
    [[nodiscard]] std::optional<ExpertOutput> evaluate(const ExpertQuery& query) const override;

  private:
    ExpertId id_;
    std::string bundle_version_;
    HeuristicExpertConfig config_;
};

/*
{
  "責務": { "ExpertBundle": "探索中に固定する専門家3体と版の組（bundle）を保持する" },
  "フィールド": {
    "version": "bundle の版。node・Router・専門家の出力はすべてこの版と一致しなければならない",
    "experts": "専門家3体。空の枠は欠損として扱う"
  }
}
*/
struct ExpertBundle {
    std::string version;
    std::array<std::shared_ptr<const Expert>, kExpertCount> experts{};
};

/*
{
  "責務": { "make_default_bundle": "固定評価器ベースの専門家3体を持つ既定の bundle を作る" },
  "処理": ["長女は駒の価値のみ、次女と三女は玉安全を含める。校正尺度と温度を専門家ごとに変える"],
  "引数": { "version": "bundle の版" },
  "戻り値": { "bundle": "3体が揃った bundle" },
  "補足": ["値は暫定の初期設定。学習済みモデルへの置換は #435 の後続"]
}
*/
[[nodiscard]] ExpertBundle make_default_bundle(const std::string& version = "bundle-v1");

/*
{
  "責務": { "RouterFeatures": "Router が使う観測可能な局面特徴を保持する。すべて [0,1] に正規化する" },
  "フィールド": {
    "progress": "局面進行度。手数を progress_plies で割った値",
    "exchange_tension": "持ち駒の総数による駒交換の進み具合",
    "material_gap": "駒の価値の差の大きさ",
    "king_safety_gap": "玉安全を含めた評価と駒の価値だけの評価の差の大きさ",
    "depth": "根からの探索深度（手数）",
    "budget_fraction": "使った探索予算の割合"
  }
}
*/
struct RouterFeatures {
    double progress{0.0};
    double exchange_tension{0.0};
    double material_gap{0.0};
    double king_safety_gap{0.0};
    std::uint32_t depth{0};
    double budget_fraction{0.0};
};

/*
{
  "責務": { "extract_router_features": "局面と探索状態から Router の入力特徴を作る" },
  "処理": ["進行度・駒交換・駒の差・玉安全の差を [0,1] へ丸め、深度と予算割合を付ける"],
  "引数": { "position": "局面", "depth": "根からの深度", "budget_fraction": "使った予算の割合。[0,1] に丸める", "progress_plies": "進行度が 1 になる手数。1 以上" },
  "戻り値": { "features": "特徴" },
  "エラー": { "std::invalid_argument": "progress_plies が 0" }
}
*/
[[nodiscard]] RouterFeatures extract_router_features(const Position& position, std::uint32_t depth,
                                                     double budget_fraction, std::uint32_t progress_plies = 160);

/*
{
  "責務": { "RouterDecision": "Router が返す専門家ごとの選好の重み。専門家のマスクと正規化はその後に行う" },
  "フィールド": { "weights": "専門家ごとの非負の重み。全部 0 でもよい（その場合は一様に扱う）" }
}
*/
struct RouterDecision {
    std::array<double, kExpertCount> weights{};
};

/*
{
  "責務": { "Router": "局面特徴から専門家ごとの重みを決める共通インターフェース" },
  "補足": ["version と bundle_version は node へ固定して保存する。bundle_version が違えば探索は開始しない"]
}
*/
class Router {
  public:
    virtual ~Router() = default;

    /*
    {
      "責務": { "version": "Router の版を返す" },
      "戻り値": { "version": "版の文字列" }
    }
    */
    [[nodiscard]] virtual std::string version() const = 0;

    /*
    {
      "責務": { "bundle_version": "この Router が対応する bundle の版を返す" },
      "戻り値": { "version": "bundle 版" }
    }
    */
    [[nodiscard]] virtual std::string bundle_version() const = 0;

    /*
    {
      "責務": { "route": "特徴から専門家ごとの重みを返す" },
      "引数": { "features": "局面特徴" },
      "戻り値": { "decision": "専門家ごとの非負の重み" }
    }
    */
    [[nodiscard]] virtual RouterDecision route(const RouterFeatures& features) const = 0;
};

/*
{
  "責務": { "SingleExpertRouter": "常に1体の専門家だけを選ぶ固定 Router（単一専門家 baseline）" },
  "フィールド": { "expert_": "選ぶ専門家", "bundle_version_": "対応 bundle 版", "version_": "Router 版" }
}
*/
class SingleExpertRouter final : public Router {
  public:
    /*
    {
      "責務": { "SingleExpertRouter": "専門家と bundle 版から Router を作る" },
      "引数": { "expert": "常に選ぶ専門家", "bundle_version": "対応 bundle 版" }
    }
    */
    SingleExpertRouter(ExpertId expert, std::string bundle_version);

    /*
    {
      "責務": { "version": "Router 版を返す" },
      "戻り値": { "version": "single-<専門家名>" }
    }
    */
    [[nodiscard]] std::string version() const override;

    /*
    {
      "責務": { "bundle_version": "対応 bundle 版を返す" },
      "戻り値": { "version": "bundle 版" }
    }
    */
    [[nodiscard]] std::string bundle_version() const override;

    /*
    {
      "責務": { "route": "選んだ専門家だけに重み 1 を返す" },
      "引数": { "features": "使わない" },
      "戻り値": { "decision": "one-hot の重み" }
    }
    */
    [[nodiscard]] RouterDecision route(const RouterFeatures& features) const override;

  private:
    ExpertId expert_;
    std::string bundle_version_;
};

/*
{
  "責務": { "FixedPhaseRouter": "進行度の境界で長女・次女・三女を切り替える固定 Router（固定序中終盤切替 baseline）" },
  "フィールド": { "first_boundary_": "長女から次女へ切り替える進行度", "second_boundary_": "次女から三女へ切り替える進行度", "bundle_version_": "対応 bundle 版" },
  "補足": ["境界は初期カリキュラムの設定であり、専門領域を手数で固定する意味ではない。既定の境界は暫定（#435）"]
}
*/
class FixedPhaseRouter final : public Router {
  public:
    /*
    {
      "責務": { "FixedPhaseRouter": "境界と bundle 版から Router を作る" },
      "引数": { "bundle_version": "対応 bundle 版", "first_boundary": "長女→次女の進行度", "second_boundary": "次女→三女の進行度" },
      "エラー": { "std::invalid_argument": "境界が 0<first<second<=1 を満たさない" }
    }
    */
    explicit FixedPhaseRouter(std::string bundle_version, double first_boundary = 0.25, double second_boundary = 0.6);

    /*
    {
      "責務": { "version": "Router 版を返す" },
      "戻り値": { "version": "fixed-phase-v1" }
    }
    */
    [[nodiscard]] std::string version() const override;

    /*
    {
      "責務": { "bundle_version": "対応 bundle 版を返す" },
      "戻り値": { "version": "bundle 版" }
    }
    */
    [[nodiscard]] std::string bundle_version() const override;

    /*
    {
      "責務": { "route": "進行度に応じた専門家へ重み 1 を返す" },
      "引数": { "features": "progress を使う" },
      "戻り値": { "decision": "one-hot の重み" }
    }
    */
    [[nodiscard]] RouterDecision route(const RouterFeatures& features) const override;

  private:
    std::string bundle_version_;
    double first_boundary_;
    double second_boundary_;
};

/*
{
  "責務": { "UniformRouter": "3体に等しい重みを返す Router（三者平均 baseline）" },
  "フィールド": { "bundle_version_": "対応 bundle 版" }
}
*/
class UniformRouter final : public Router {
  public:
    /*
    {
      "責務": { "UniformRouter": "bundle 版から Router を作る" },
      "引数": { "bundle_version": "対応 bundle 版" }
    }
    */
    explicit UniformRouter(std::string bundle_version);

    /*
    {
      "責務": { "version": "Router 版を返す" },
      "戻り値": { "version": "uniform-v1" }
    }
    */
    [[nodiscard]] std::string version() const override;

    /*
    {
      "責務": { "bundle_version": "対応 bundle 版を返す" },
      "戻り値": { "version": "bundle 版" }
    }
    */
    [[nodiscard]] std::string bundle_version() const override;

    /*
    {
      "責務": { "route": "3体へ等しい重みを返す" },
      "引数": { "features": "使わない" },
      "戻り値": { "decision": "各 1/3 の重み" }
    }
    */
    [[nodiscard]] RouterDecision route(const RouterFeatures& features) const override;

  private:
    std::string bundle_version_;
};

// 学習 Router の局面バケット数（進行度4 × 駒交換3 × 深度2）
inline constexpr std::size_t kBucketCount = 4 * 3 * 2;

/*
{
  "責務": { "bucket_index": "特徴を学習 Router の局面バケットへ写す" },
  "引数": { "features": "局面特徴" },
  "戻り値": { "index": "0 以上 kBucketCount 未満" }
}
*/
[[nodiscard]] std::size_t bucket_index(const RouterFeatures& features) noexcept;

/*
{
  "責務": { "BucketRouterTable": "学習 Router が持つ局面バケットごとの専門家の重みを保持する" },
  "フィールド": {
    "weights": "バケットごとの専門家の重み。合計 1",
    "trained": "そのバケットに教師があったか。無いバケットは固定位相 Router へ戻す",
    "version": "Router 版"
  }
}
*/
struct BucketRouterTable {
    std::array<std::array<double, kExpertCount>, kBucketCount> weights{};
    std::array<bool, kBucketCount> trained{};
    std::string version{"bucket-router-untrained"};
};

/*
{
  "責務": { "BucketRouter": "反事実の教師から学習した局面バケット表で専門家の重みを返す学習 Router" },
  "処理": ["学習済みバケットは表の重みを返し、教師が無いバケットは固定位相 Router に戻す"],
  "フィールド": { "table_": "バケット表", "fallback_": "教師が無いバケット用の固定位相 Router", "bundle_version_": "対応 bundle 版" }
}
*/
class BucketRouter final : public Router {
  public:
    /*
    {
      "責務": { "BucketRouter": "表と bundle 版から Router を作る" },
      "引数": { "bundle_version": "対応 bundle 版", "table": "バケット表" },
      "エラー": { "std::invalid_argument": "学習済みバケットの重みが非負でない、または合計が 1 でない" }
    }
    */
    BucketRouter(std::string bundle_version, BucketRouterTable table);

    /*
    {
      "責務": { "version": "Router 版を返す" },
      "戻り値": { "version": "表の版" }
    }
    */
    [[nodiscard]] std::string version() const override;

    /*
    {
      "責務": { "bundle_version": "対応 bundle 版を返す" },
      "戻り値": { "version": "bundle 版" }
    }
    */
    [[nodiscard]] std::string bundle_version() const override;

    /*
    {
      "責務": { "route": "バケットの重みを返す。教師が無いバケットは固定位相へ戻す" },
      "引数": { "features": "局面特徴" },
      "戻り値": { "decision": "専門家ごとの重み" }
    }
    */
    [[nodiscard]] RouterDecision route(const RouterFeatures& features) const override;

  private:
    BucketRouterTable table_;
    FixedPhaseRouter fallback_;
    std::string bundle_version_;
};

/*
{
  "責務": { "finalize_weights": "Router の重みを欠損専門家でマスクし、合計 1 に正規化する" },
  "処理": [
    "非有限・負の重みは 0 として扱う",
    "欠損（available が false）の専門家の重みを 0 にする",
    "合計が正なら合計で割る。合計が 0 なら有効な専門家へ一様に配る",
    "有効な専門家が1体も無ければ空を返す"
  ],
  "引数": { "raw": "Router の重み", "available": "専門家ごとの有効フラグ" },
  "戻り値": { "weights": "合計 1 の重み。全欠損なら空" }
}
*/
[[nodiscard]] std::optional<std::array<double, kExpertCount>>
finalize_weights(const std::array<double, kExpertCount>& raw, const std::array<bool, kExpertCount>& available);

/*
{
  "責務": { "SelectionMode": "node で何体の専門家を評価するかの方式を表す" },
  "フィールド": {
    "Top1": "最も重い1体だけを評価する（初期の既定）",
    "AdaptiveTopK": "曖昧な局面だけ、期待改善が費用を上回る時に2体目・3体目を追加する",
    "AllExperts": "有効な全専門家を評価して混合する（三者平均や比較実験用）"
  }
}
*/
enum class SelectionMode : std::uint8_t { Top1, AdaptiveTopK, AllExperts };

/*
{
  "責務": { "M2ctsConfig": "M2CTS の探索予算・PUCT・専門家選択の設定を保持する" },
  "フィールド": {
    "seed": "同点の手の選択に使う乱数の種",
    "playouts": "node_limit が無い時の評価回数の上限",
    "c_puct": "PUCT の探索係数",
    "fpu_reduction": "未訪問の子の初期値を親の値から下げる量",
    "batch_size": "専門家別にまとめて推論する leaf の数。1 以上",
    "mode": "専門家の選択方式",
    "ambiguity_ratio": "2体目以降を検討する条件。次点の重み÷最大の重み がこの値以上",
    "min_extra_weight": "追加する専門家の最小の重み",
    "extra_gain_scale": "追加推論の期待改善の尺度（重み×この値）",
    "extra_cost_weight": "追加推論の費用の重み（費用単位×この値）",
    "expert_cost_estimate": "専門家ごとの1回の推論費用の見積もり",
    "progress_plies": "進行度が 1 になる手数",
    "score_scale_cp": "根の Q を cp に戻す尺度",
    "max_trace_nodes": "outcome に保存する node 記録の上限"
  },
  "補足": ["既定値はすべて初期値（暫定、#435）。設定が変われば Registry の config hash も変わる"]
}
*/
struct M2ctsConfig {
    std::uint64_t seed{1};
    std::uint64_t playouts{400};
    double c_puct{1.5};
    double fpu_reduction{0.1};
    std::uint32_t batch_size{8};
    SelectionMode mode{SelectionMode::Top1};
    double ambiguity_ratio{0.8};
    double min_extra_weight{0.2};
    double extra_gain_scale{1.0};
    double extra_cost_weight{0.1};
    std::array<double, kExpertCount> expert_cost_estimate{1.0, 1.0, 1.0};
    std::uint32_t progress_plies{160};
    std::int32_t score_scale_cp{1000};
    std::size_t max_trace_nodes{256};
};

/*
{
  "責務": { "select_expert_set": "マスク済みの重みと選択方式から、node で評価する専門家を決める純粋関数（#435）" },
  "処理": [
    "有効な専門家が1体も無ければ全員 false を返す",
    "Top1: 有効な専門家のうち重みが最大の1体（同点は添字が小さい方）",
    "AllExperts: 有効な全員",
    "AdaptiveTopK: Top1 に加え、次点以降の有効な専門家のうち、重みが最大重み × ambiguity_ratio 以上かつ min_extra_weight 以上で、重み × extra_gain_scale が 追加費用（extra_cost_weight × expert_cost_estimate）を上回るものを足す"
  ],
  "引数": {
    "weights": "欠損でマスク済みの合計 1 の重み",
    "available": "専門家ごとの有効フラグ",
    "config": "選択方式と閾値・費用の設定"
  },
  "戻り値": { "chosen": "評価する専門家のフラグ。有効な専門家が無ければ全て false" },
  "補足": ["閾値・係数は初期値（暫定、#435）。期待改善は重み × 尺度の簡易式で、校正済み value の差は使わない（仕様不足: 期待改善の正式な式は未確定）"]
}
*/
[[nodiscard]] std::array<bool, kExpertCount> select_expert_set(const std::array<double, kExpertCount>& weights,
                                                               const std::array<bool, kExpertCount>& available,
                                                               const M2ctsConfig& config);

/*
{
  "責務": { "NodeTrace": "評価済み node に固定して保存する専門家・Router・出力・費用の記録" },
  "フィールド": {
    "depth": "根からの深度",
    "bundle_version": "node が使った bundle の版",
    "router_version": "node が使った Router の版",
    "weights": "node で使った専門家ごとの混合重み。使わなかった専門家は 0、合計 1",
    "values": "専門家ごとの根視点の校正済み value。使わなかった専門家は 0",
    "mixed_value": "混合後の根視点 value",
    "cost": "node の評価に使った計算費用の合計",
    "exact": "終局・千日手で確定した node（専門家を使わない）",
    "fallback": "全専門家が出力できず固定の駒価値評価へ戻した node"
  }
}
*/
struct NodeTrace {
    std::uint32_t depth{0};
    std::string bundle_version;
    std::string router_version;
    std::array<double, kExpertCount> weights{};
    std::array<double, kExpertCount> values{};
    double mixed_value{0.0};
    double cost{0.0};
    bool exact{false};
    bool fallback{false};
};

/*
{
  "責務": { "ExpertUsage": "探索中の専門家の利用分布・費用・バッチ状況を集計する" },
  "フィールド": {
    "node_counts": "専門家ごとに評価した node の数",
    "cost": "専門家ごとの計算費用の合計",
    "evaluated_nodes": "専門家で評価した node の総数",
    "multi_expert_nodes": "2体以上で評価した node の数",
    "exact_nodes": "終局・千日手で確定した leaf の数",
    "fallback_nodes": "固定の駒価値評価へ戻した node の数",
    "proven_nodes": "勝敗が証明された node の数",
    "batches": "実行したバッチの数",
    "max_batch": "1バッチの最大 leaf 数",
    "abandoned": "期限超過や中断で破棄した leaf の数"
  }
}
*/
struct ExpertUsage {
    std::array<std::uint64_t, kExpertCount> node_counts{};
    std::array<double, kExpertCount> cost{};
    std::uint64_t evaluated_nodes{0};
    std::uint64_t multi_expert_nodes{0};
    std::uint64_t exact_nodes{0};
    std::uint64_t fallback_nodes{0};
    std::uint64_t proven_nodes{0};
    std::uint64_t batches{0};
    std::uint64_t max_batch{0};
    std::uint64_t abandoned{0};
};

/*
{
  "責務": { "RootMoveStats": "根の1手の探索結果の内訳を保持する" },
  "フィールド": {
    "move": "合法手",
    "prior": "根の混合 policy の事前確率",
    "visits": "訪問回数",
    "value_mover": "根の手番から見た平均 value [-1,1]（未訪問は 0）",
    "proven": "勝敗が証明されている場合の値（根の手番視点で +1・0・-1）"
  }
}
*/
struct RootMoveStats {
    Move move{};
    double prior{0.0};
    std::uint64_t visits{0};
    double value_mover{0.0};
    std::optional<double> proven{};
};

/*
{
  "責務": { "M2ctsOutcome": "1回の探索の結果と、評価・診断に使う記録を保持する" },
  "フィールド": {
    "result": "Engine へ返す結果",
    "stop": "停止理由（node_limit・time_limit・cancel・terminal・no_legal_moves・proven・fallback_first_legal）",
    "root_moves": "根の合法手ごとの内訳",
    "root_value": "根の手番から見た平均 value",
    "usage": "専門家の利用分布と費用",
    "traces": "評価済み node の記録（上限あり）",
    "elapsed_ms": "探索にかかった実時間（ミリ秒）",
    "nodes_allocated": "確保した node の数",
    "approx_memory_bytes": "node の概算メモリ（バイト）",
    "bundle_version": "探索中に固定した bundle 版",
    "router_version": "探索中に固定した Router 版"
  }
}
*/
struct M2ctsOutcome {
    SearchResult result{};
    std::string stop;
    std::vector<RootMoveStats> root_moves;
    double root_value{0.0};
    ExpertUsage usage{};
    std::vector<NodeTrace> traces;
    std::int64_t elapsed_ms{0};
    std::uint64_t nodes_allocated{0};
    std::uint64_t approx_memory_bytes{0};
    std::string bundle_version;
    std::string router_version;
};

/*
{
  "責務": { "run_m2cts": "共通 MCTS（PUCT）の各 leaf で Router が専門家を選び、校正済み出力を混合して展開・backup する探索本体" },
  "処理": [
    "bundle・Router の版が一致し、有効な専門家があることを確かめる。違えば開始しない",
    "根が終端なら指さずに終える。合法手が無くても同様に終える",
    "leaf は終局・千日手なら Core の判定で確定値を使い、専門家は使わない",
    "それ以外は Router の重みを欠損でマスクし、選択方式で専門家を選んで node へ固定する",
    "選んだ leaf を batch_size ごとに専門家別にまとめて推論し、期限を各専門家群の前に確かめる",
    "出力は同一根視点の value・合法手マスク済み policy へ混合し、node の評価は一度だけ行って上書きしない",
    "backup は根視点の value を使い、終局で確定した勝ち・負けは証明として親へ伝える",
    "最多訪問の手を返す。勝ちが証明された手があればそれを優先する"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "対局の局面履歴。末尾は position と一致すること",
    "limits": "time_limit・node_limit。depth_limit は使わない",
    "config": "探索設定",
    "bundle": "固定する専門家の組",
    "router": "固定する Router",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "結果と診断記録" },
  "副作用": { "なし": "局面・履歴・bundle・Router は変更しない。乱数は呼び出しごとに seed から作り直す" },
  "エラー": { "std::invalid_argument": "履歴が空、末尾が不一致、設定が不正、bundle と Router の版が不一致、有効な専門家が無い" }
}
*/
[[nodiscard]] M2ctsOutcome run_m2cts(const Position& position, std::span<const Position> history,
                                     const SearchLimits& limits, const M2ctsConfig& config, const ExpertBundle& bundle,
                                     const Router& router, const std::atomic<bool>& cancel);

/*
{
  "責務": { "M2ctsEngine": "M2CTS を既存の Engine 境界へ接続する龍門の三姉妹の公式 AI" },
  "処理": ["bundle と Router は構築時に固定し、対局の途中で差し替えない", "履歴つき探索で千日手を Core の判定へ渡す"],
  "フィールド": { "config_": "探索設定", "bundle_": "固定した専門家の組", "router_": "固定した Router", "cancel_": "中断旗" },
  "補足": ["Engine 名は暫定（個人名・性格は未確定、#435）"]
}
*/
class M2ctsEngine final : public Engine {
  public:
    /*
    {
      "責務": { "M2ctsEngine": "設定・bundle・Router から Engine を作る。Router が空なら固定位相 Router を使う" },
      "引数": { "config": "探索設定", "bundle": "専門家の組。空なら既定の bundle", "router": "Router。空なら固定位相" },
      "エラー": { "std::invalid_argument": "設定が不正、bundle と Router の版が不一致" }
    }
    */
    explicit M2ctsEngine(M2ctsConfig config = {}, std::shared_ptr<const ExpertBundle> bundle = nullptr,
                         std::shared_ptr<const Router> router = nullptr);

    /*
    {
      "責務": { "name": "Engine 名を返す" },
      "戻り値": { "name": "ryumon_m2cts" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。局面だけを履歴とみなす" },
      "引数": { "position": "探索対象の局面", "limits": "上限" },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つきの探索要求を処理する" },
      "引数": { "request": "局面・上限・履歴" },
      "戻り値": { "result": "探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が局面と一致しない" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "search_with_outcome": "履歴つき探索を行い、診断記録つきの結果を返す" },
      "引数": { "request": "局面・上限・履歴" },
      "戻り値": { "outcome": "結果と診断記録" }
    }
    */
    [[nodiscard]] M2ctsOutcome search_with_outcome(const SearchRequest& request);

    /*
    {
      "責務": { "pinned_bundle_version": "対局開始時に固定した bundle 版を返す" },
      "戻り値": { "version": "bundle 版" }
    }
    */
    [[nodiscard]] std::string pinned_bundle_version() const;

    /*
    {
      "責務": { "pinned_router_version": "対局開始時に固定した Router 版を返す" },
      "戻り値": { "version": "Router 版" }
    }
    */
    [[nodiscard]] std::string pinned_router_version() const;

    /*
    {
      "責務": { "request_cancel": "探索の中断を要求する" },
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

  private:
    M2ctsConfig config_;
    std::shared_ptr<const ExpertBundle> bundle_;
    std::shared_ptr<const Router> router_;
    std::atomic<bool> cancel_{false};
};

} // namespace kadoka::shogi::m2cts
