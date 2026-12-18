#pragma once

// まだない世界（#301）の公式AI定義、潜在World Model、有限horizonの計画、Engine、League登録口を提供します。
// 学習済み重みは未作成です（学習は依存: #428）。既定の重みは未学習（すべて0）で、構造的な事前知識だけが働きます。

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::world_model {

using shogi::Move;
using shogi::Position;

// 潜在状態の次元数です。[先手の駒得, 持ち駒差, 先手玉の筋, 先手玉の段, 後手玉の筋, 後手玉の段, 手番の符号, 合法手数]
inline constexpr std::size_t kLatentDim = 8;
// 指し手特徴量の次元数です。[打ち, 成り, 取った駒の点, 動かす駒の点]
inline constexpr std::size_t kActionFeatureDim = 4;
// dynamics・reward・policy に入力する結合ベクトルの次元数です。
inline constexpr std::size_t kJointDim = kLatentDim + kActionFeatureDim;
// 駒点を正規化する幅です（点 / 40 を材料の単位にします）。
inline constexpr double kMaterialScale = 40.0;
// 終局の評価値です（正規化単位の外。勝ちを正、負けを負で表します）。
inline constexpr double kTerminalScore = 1000.0;

using Latent = std::array<double, kLatentDim>;
using ActionFeatures = std::array<double, kActionFeatureDim>;

/*
{
  "責務": { "ModelProfile": "公式AIの構成の段階を表す。段階ごとに計画の段数と方策の使い方が決まる" },
  "フィールド": {
    "standard": "GTX1080 級で扱う既定の構成。1手先の計画で、方策は使わない（基準線）",
    "strong": "2手先まで計画し、方策を事前分布として使う構成",
    "experimental": "3手先まで計画し、方策を使う実験構成"
  },
  "補足": ["段階の分類は暫定（#301）。設計書の未確定事項を参照"]
}
*/
enum class ModelProfile : std::uint8_t {
    standard,
    strong,
    experimental,
};

/*
{
  "責務": { "profile_name": "ModelProfile を保存形式の名前へ変換する" },
  "処理": ["既知の値を固定名に対応付ける"],
  "引数": { "profile": "変換する構成" },
  "戻り値": { "name": "固定の名前。不明な値は invalid" }
}
*/
[[nodiscard]] std::string_view profile_name(ModelProfile profile) noexcept;

/*
{
  "責務": { "profile_max_horizon": "構成が許す計画の段数の上限を返す" },
  "処理": ["standard は 1、strong は 2、experimental は 3 を返す（#301 暫定）"],
  "引数": { "profile": "構成" },
  "戻り値": { "horizon": "計画の段数の上限" }
}
*/
[[nodiscard]] unsigned profile_max_horizon(ModelProfile profile) noexcept;

/*
{
  "責務": { "profile_default_horizon": "構成の既定の計画の段数を返す" },
  "処理": ["上限と同じ値を既定にする（standard は 1、strong は 2、experimental は 3）"],
  "引数": { "profile": "構成" },
  "戻り値": { "horizon": "既定の段数" }
}
*/
[[nodiscard]] unsigned profile_default_horizon(ModelProfile profile) noexcept;

/*
{
  "責務": { "profile_policy_weight": "構成が探索で方策に与える重みを返す" },
  "処理": ["standard は 0（方策を使わない基準線）、strong と experimental は 0.01 を返す（#301 仮の値）"],
  "引数": { "profile": "構成" },
  "戻り値": { "weight": "方策の事前分布の重み" }
}
*/
[[nodiscard]] double profile_policy_weight(ModelProfile profile) noexcept;

/*
{
  "責務": { "ModelWeights": "潜在モデルの重み（dynamics の残差、reward の残差、value、policy）を保持する" },
  "フィールド": {
    "dynamics": "8x12 の残差行列（行優先）",
    "reward": "12 次元の重み",
    "reward_bias": "報酬のバイアス",
    "value": "8 次元の重み",
    "value_bias": "評価のバイアス",
    "policy": "12 次元の重み（方策の事前分布として探索で使う）"
  },
  "処理": ["重みを保存形式へ変換する", "保存形式から厳密に復元する"]
}
*/
struct ModelWeights {
    std::array<double, kLatentDim * kJointDim> dynamics{};
    std::array<double, kJointDim> reward{};
    double reward_bias{0.0};
    std::array<double, kLatentDim> value{};
    double value_bias{0.0};
    std::array<double, kJointDim> policy{};

    /*
    {
      "責務": { "to_text": "重みを行単位の保存形式へ変換する" },
      "処理": ["名前・件数・値を行ごとに書く"],
      "戻り値": { "text": "数値を17桁で書いた保存形式" }
    }
    */
    [[nodiscard]] std::string to_text() const;

    /*
    {
      "責務": { "from_text": "保存形式から重みを復元する" },
      "処理": ["行の名前と件数を照合する", "数値を読む", "余分な行・欠けた行を拒否する"],
      "引数": { "text": "to_text が作った文字列" },
      "戻り値": { "weights": "復元した重み" },
      "エラー": { "std::invalid_argument": "形式・件数・数値が不正な場合" }
    }
    */
    [[nodiscard]] static ModelWeights from_text(std::string_view text);

    /*
    {
      "責務": { "is_untrained": "全ての重みが0か判定する（未学習の既定状態）" },
      "処理": ["全成分を調べる"],
      "戻り値": { "untrained": "すべて0なら true" }
    }
    */
    [[nodiscard]] bool is_untrained() const noexcept;
};

/*
{
  "責務": { "LatentWorldModel": "実局面から潜在状態を作り、行動条件つきの遷移・報酬・評価・方策を計算する" },
  "処理": [
    "局面を8次元の潜在状態にする",
    "指し手を4次元の特徴量にする",
    "遷移・報酬・評価・方策を重みで計算する"
  ],
  "フィールド": { "weights_": "重み（学習済みまたは未学習）" }
}
*/
class LatentWorldModel {
  public:
    /*
    {
      "責務": { "LatentWorldModel": "重みを受け取ってモデルを作る" },
      "引数": { "weights": "重み" }
    }
    */
    explicit LatentWorldModel(ModelWeights weights);

    /*
    {
      "責務": { "weights": "保持する重みを参照で返す" },
      "戻り値": { "weights": "保持する重み" }
    }
    */
    [[nodiscard]] const ModelWeights& weights() const noexcept;

    /*
    {
      "責務": { "encode": "実局面から潜在状態を作る（representation）" },
      "処理": ["駒得と持ち駒差を正規化する", "両玉の位置を 0 から 1 へ正規化する", "手番の符号と合法手数を入れる"],
      "引数": { "position": "実局面" },
      "戻り値": { "latent": "8次元の潜在状態（先手視点の絶対値。手番は符号で表す）" },
      "副作用": { "なし": "読み取りのみ" }
    }
    */
    [[nodiscard]] Latent encode(const Position& position) const;

    /*
    {
      "責務": { "action_features": "局面で指し手を4次元の特徴量にする" },
      "処理": ["打ちと成りを 0 か 1 にする", "取る駒と動かす駒の点を材料の単位にする"],
      "引数": { "position": "指す前の実局面", "move": "合法手" },
      "戻り値": { "features": "打ち・成り・取った駒の点・動かす駒の点" }
    }
    */
    [[nodiscard]] static ActionFeatures action_features(const Position& position, const Move& move);

    /*
    {
      "責務": { "transition": "行動を条件に次の潜在状態を予測する（dynamics）" },
      "処理": [
        "駒得と持ち駒を、取った駒・打った駒の分だけ構造的に更新する",
        "手番の符号を反転する",
        "残差行列で補正する"
      ],
      "引数": { "latent": "現在の潜在状態", "action": "指し手の特徴量" },
      "戻り値": { "next": "予測した次の潜在状態" }
    }
    */
    [[nodiscard]] Latent transition(const Latent& latent, const ActionFeatures& action) const;

    /*
    {
      "責務": { "reward": "行動の報酬（動く側の視点）を返す" },
      "処理": ["取った駒の点を構造的な事前知識にする", "残差の内積とバイアスを足す"],
      "引数": { "latent": "現在の潜在状態", "action": "指し手の特徴量" },
      "戻り値": { "reward": "取った駒の点と学習残差の和" }
    }
    */
    [[nodiscard]] double reward(const Latent& latent, const ActionFeatures& action) const;

    /*
    {
      "責務": { "value": "潜在状態の評価を手番側の視点で返す" },
      "処理": ["先手視点の駒得を事前知識にし、学習残差を足す", "手番の符号を掛けて手番側の視点にする"],
      "引数": { "latent": "評価する潜在状態" },
      "戻り値": { "value": "手番側から見た評価" }
    }
    */
    [[nodiscard]] double value(const Latent& latent) const;

    /*
    {
      "責務": { "policy_logit": "行動の方策の未正規化の対数尤度を返す" },
      "処理": ["残差の内積を返す（未学習なら0）"],
      "引数": { "latent": "潜在状態", "action": "指し手の特徴量" },
      "戻り値": { "logit": "方策の値。探索では PlanOptions::policy_weight を掛けた事前分布として使う" }
    }
    */
    [[nodiscard]] double policy_logit(const Latent& latent, const ActionFeatures& action) const;

  private:
    ModelWeights weights_{};
};

/*
{
  "責務": { "PlanOptions": "計画の段数・割引・予算・時間・取消・方策の重みをまとめて渡す" },
  "フィールド": {
    "horizon": "計画の段数（1 以上。構成の上限を超えるかは呼び出し側が検査する）",
    "discount": "相手の評価を割り引く係数",
    "policy_weight": "方策の事前分布の重み（0 なら使わない）",
    "node_limit": "評価する根手数の上限。無ければ全件",
    "time_limit": "探索の時間の上限。無ければ無制限",
    "cancel": "取消フラグ。true になったら探索を止める。空なら取消しない"
  }
}
*/
struct PlanOptions {
    unsigned horizon{1};
    double discount{0.9};
    double policy_weight{0.0};
    std::optional<std::uint64_t> node_limit{};
    std::optional<std::chrono::milliseconds> time_limit{};
    const std::atomic<bool>* cancel{nullptr};
};

/*
{
  "責務": { "PlanTrace": "計画の停止理由と評価件数などの固有 trace を保持する" },
  "フィールド": {
    "stop_reason": "completed・node_limit・time_limit・cancelled・terminal_root・no_candidates のいずれか",
    "legal_moves": "根の合法手数",
    "evaluated": "完了した根手数",
    "horizon": "実際に使った計画の段数",
    "nodes": "評価した局面の総数（根手と内部の手の数）"
  }
}
*/
struct PlanTrace {
    std::string stop_reason{};
    std::size_t legal_moves{0};
    std::size_t evaluated{0};
    unsigned horizon{1};
    std::uint64_t nodes{0};
};

/*
{
  "責務": { "PlanResult": "根の計画結果（選んだ手・点数・trace）を保持する" },
  "フィールド": {
    "best": "選んだ合法根手。候補がなければ空",
    "score": "選んだ手の点数",
    "trace": "停止理由などの記録"
  }
}
*/
struct PlanResult {
    std::optional<Move> best{};
    double score{0.0};
    PlanTrace trace{};
};

/*
{
  "責務": { "plan_root": "合法手だけを、潜在モデルの予測で指定の段数まで読んで最善の手を選ぶ" },
  "処理": [
    "終局していれば停止する",
    "合法根手を列挙する",
    "予算と時間と取消の範囲で各根手を評価する。内部の手は実局面の合法手から作り、報酬と遷移は潜在モデルで計算する",
    "途中で止まった根手は採用しない",
    "同点は先に列挙された手にする"
  ],
  "引数": {
    "model": "潜在モデル",
    "position": "根の実局面",
    "options": "段数・割引・予算・時間・取消・方策の重み"
  },
  "戻り値": { "result": "選んだ手・点数・trace。候補が無い場合は空" },
  "副作用": { "なし": "読み取りのみ" },
  "補足": [
    "停止時に完了した根手が無ければ、最初の合法手を点数0で返す（投了しないため）"
  ]
}
*/
[[nodiscard]] PlanResult plan_root(const LatentWorldModel& model, const Position& position, const PlanOptions& options);

/*
{
  "責務": { "OfficialAiDefinition": "まだない世界の公式AI個体の定義と版管理の情報を保持する（汎用 preset とは独立）" },
  "フィールド": {
    "name": "表示名",
    "id": "公式AIのID（ASCII の識別子）",
    "version": "個体の版",
    "profile": "構成の段階",
    "representation_version": "表現部品の版",
    "dynamics_version": "遷移部品の版",
    "prediction_version": "予測部品の版",
    "discount": "相手評価の割引係数（仮の値、#301。実測後に定義する）",
    "horizon": "計画の段数（構成の上限以下）",
    "policy_weight": "方策の事前分布の重み",
    "training_state": "untrained か loaded",
    "weights_hash": "重みの hash",
    "preset_dependency": "汎用 preset への依存（常に none）"
  }
}
*/
struct OfficialAiDefinition {
    std::string name{"まだない世界"};
    std::string id{"mada_nai_sekai"};
    std::string version{"v1"};
    ModelProfile profile{ModelProfile::standard};
    std::string representation_version{"rep-v1"};
    std::string dynamics_version{"dyn-v1"};
    std::string prediction_version{"pred-v1"};
    double discount{0.9};
    unsigned horizon{1};
    double policy_weight{0.0};
    std::string training_state{"untrained"};
    std::string weights_hash{};
    std::string preset_dependency{"none"};
};

/*
{
  "責務": { "make_definition": "重みから構成の既定値を入れた公式AI定義を作る" },
  "処理": ["重みが未学習か判定する", "重みの hash を計算する", "構成の既定の段数と方策の重みを入れる"],
  "引数": { "model": "重みを持つモデル", "profile": "構成（既定は standard）" },
  "戻り値": { "definition": "版・状態・重み hash を入れた定義" }
}
*/
[[nodiscard]] OfficialAiDefinition make_definition(const LatentWorldModel& model,
                                                   ModelProfile profile = ModelProfile::standard);

/*
{
  "責務": { "validate_definition": "定義の不備を人間向けの文で一覧にする" },
  "処理": [
    "ID と版を ASCII の識別子として検査する",
    "discount を検査する",
    "horizon が構成の上限以下かを検査する",
    "policy_weight が有限で0以上かを検査する",
    "preset への依存が none か検査する"
  ],
  "引数": { "definition": "検査する定義" },
  "戻り値": { "errors": "問題が無ければ空の一覧" }
}
*/
[[nodiscard]] std::vector<std::string> validate_definition(const OfficialAiDefinition& definition);

/*
{
  "責務": { "planner_config_map": "探索に関わる設定を hash 用の map にする" },
  "処理": ["構成・段数・割引・方策の重みを文字列にして入れる"],
  "引数": { "definition": "定義" },
  "戻り値": { "config": "探索設定の map" }
}
*/
[[nodiscard]] std::map<std::string, std::string> planner_config_map(const OfficialAiDefinition& definition);

/*
{
  "責務": { "definition_identity": "定義の全項目から再現可能な識別子（sha256 接頭辞付き）を作る" },
  "処理": ["定義を検証する", "項目を正規化した map にする", "SHA-256 を計算する"],
  "引数": { "definition": "識別する定義" },
  "戻り値": { "identity": "sha256 の識別子" },
  "エラー": { "std::invalid_argument": "定義が不正な場合" }
}
*/
[[nodiscard]] std::string definition_identity(const OfficialAiDefinition& definition);

/*
{
  "責務": { "WorldModelEngine": "公式AIを Engine として対局に出す。時間・段数・取消を探索で使う" },
  "処理": [
    "段数は depth_limit を構成の上限で抑えて使い、無ければ定義の段数を使う",
    "時間は time_limit を使う",
    "取消は request_cancel の要求を探索中に確かめる",
    "根の計画を行い、結果の手と trace を SearchResult へ入れる"
  ],
  "フィールド": {
    "definition_": "公式AI定義",
    "model_": "潜在モデル",
    "identity_": "定義の識別子",
    "cancel_": "取消フラグ"
  }
}
*/
class WorldModelEngine final : public shogi::Engine {
  public:
    /*
    {
      "責務": { "WorldModelEngine": "定義とモデルから Engine を作る" },
      "引数": { "definition": "公式AI定義（検証済みであること）", "model": "潜在モデル" },
      "エラー": { "std::invalid_argument": "定義が不正、または重み hash が一致しない場合" }
    }
    */
    WorldModelEngine(OfficialAiDefinition definition, LatentWorldModel model);

    /*
    {
      "責務": { "name": "表示名を返す" },
      "戻り値": { "name": "公式AIの表示名" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "合法根手の中から計画で最善の手を選ぶ" },
      "処理": [
        "取消フラグを下ろす",
        "段数を決める（depth_limit は1以上に丸め、構成の上限で抑える）",
        "時間と予算と取消を PlanOptions に入れて plan_root を呼ぶ",
        "手が無ければ投了を返す",
        "trace を info に入れる"
      ],
      "引数": { "position": "根の局面", "limits": "time_limit・node_limit・depth_limit を使う" },
      "戻り値": { "result": "選んだ手と点数と trace" },
      "副作用": { "cancel_": "取消フラグを下ろす" }
    }
    */
    [[nodiscard]] shogi::SearchResult search(const Position& position, const shogi::SearchLimits& limits) override;

    /*
    {
      "責務": { "request_cancel": "実行中の探索に取消を要求する" },
      "処理": ["取消フラグを立てる。探索は次の確認点で止まり、完了した根手の中から選ぶ"],
      "副作用": { "cancel_": "取消フラグを立てる" },
      "補足": ["探索の開始時に取消フラグを下ろすため、開始前の要求は効かない"]
    }
    */
    void request_cancel() noexcept;

    /*
    {
      "責務": { "definition": "公式AI定義を参照で返す" },
      "戻り値": { "definition": "定義" }
    }
    */
    [[nodiscard]] const OfficialAiDefinition& definition() const noexcept;

  private:
    OfficialAiDefinition definition_{};
    LatentWorldModel model_;
    std::string identity_{};
    std::atomic<bool> cancel_{false};
};

/*
{
  "責務": { "DriftStep": "実棋譜の1手ごとのモデル誤差を保持する" },
  "フィールド": {
    "step": "手数（1 始まり）",
    "one_step_error": "実局面の潜在状態から1手予測した誤差",
    "k_step_error": "予測を連鎖させた誤差"
  }
}
*/
struct DriftStep {
    std::size_t step{0};
    double one_step_error{0.0};
    double k_step_error{0.0};
};

/*
{
  "責務": { "measure_drift": "実棋譜に対して潜在モデルの1手誤差と連鎖誤差を測る（ベンチマーク用の計測）" },
  "処理": [
    "各手を合法手から探す",
    "実局面の潜在状態から1手予測し、実際の次局面と比べる",
    "予測を連鎖させて実際と比べる"
  ],
  "引数": { "model": "潜在モデル", "start": "開始局面", "usi_moves": "USI の指し手列" },
  "戻り値": { "steps": "手ごとの誤差" },
  "エラー": { "std::invalid_argument": "合法でない指し手がある場合" }
}
*/
[[nodiscard]] std::vector<DriftStep> measure_drift(const LatentWorldModel& model, const Position& start,
                                                   std::span<const std::string> usi_moves);

/*
{
  "責務": { "register_official_ai": "公式AIを個体として League の Registry へ登録する" },
  "処理": ["定義を検証する", "設定の hash を作る", "個体 ID を作って登録する"],
  "引数": { "registry": "登録先", "definition": "公式AI定義" },
  "戻り値": { "id": "登録した個体 ID" },
  "副作用": { "registry": "個体を1件追加する" },
  "エラー": { "std::invalid_argument": "定義が不正、または登録が重複する場合" }
}
*/
kadoka::best::ParticipantId register_official_ai(kadoka::best::ParticipantRegistry& registry,
                                                 const OfficialAiDefinition& definition);

} // namespace kadoka::world_model
