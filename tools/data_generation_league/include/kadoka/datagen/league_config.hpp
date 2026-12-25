#pragma once

#include "kadoka/best/participant_registry.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::datagen {

/* {
  "責務": "EvalFeature: データ生成リーグの軽量評価が使う固定10特徴（M,K,U,C,T,A,P,D,H,E）を識別する",
  "補足": "尺度校正は未実施（#500）。特徴の順序は保存形式の一部なので変更しない"
} */
enum class EvalFeature : std::uint8_t {
    material,
    king_safety,
    mobility,
    control,
    tactical,
    attack,
    promotion,
    development,
    drop,
    endgame,
};

/* {
  "責務": "kEvalFeatureCount: EvalFeatureの個数を保持する",
  "補足": "特徴ベクトルの長さと一致させる"
} */
inline constexpr std::size_t kEvalFeatureCount = 10;

/* {
  "責務": "FeatureVector: 1候補手の正規化済み特徴値を EvalFeature の順で保持する",
  "補足": "値は手番視点で校正済みの値を入れる。未校正の値を入れた場合は選択側で区別できない（#500）"
} */
using FeatureVector = std::array<double, kEvalFeatureCount>;

/* {
  "責務": "SelectorLevel: 候補選択の4段階（R0 argmax から R3 一様抽出）を識別する",
  "補足": "R0 は同点を固定順で決め、R1〜R3 は帯の中から抽出する"
} */
enum class SelectorLevel : std::uint8_t { r0, r1, r2, r3 };

/* {
  "責務": "SelectorParams: 候補選択の帯幅と softmax 温度を保持する",
  "フィールド": {
    "level": "選択段階",
    "band": "最善との差の許容幅（正規化score・歩1相当単位）",
    "temperature": "softmax の温度。R1 と R2 では0より大きい必要がある"
  },
  "補足": "初期値は #500 の初期案。未校正尺度には直接適用しない"
} */
struct SelectorParams {
    SelectorLevel level = SelectorLevel::r0;
    double band = 0.0;
    double temperature = 1.0;
};

/* {
  "責務": "SpecialRule: 特殊12参加者の固有規則（定跡・犠牲・反撃など）を識別する",
  "補足": "規則の実行本体は未実装（#500）。ここでは設定の識別と登録だけを扱う"
} */
enum class SpecialRule : std::uint8_t {
    opening_mix,
    opening_break,
    sacrifice,
    counterattack,
    exchange,
    contact_avoid,
    comeback,
    conversion,
    rare_move,
    disagreement,
    frontier,
    weight_mix,
};

/* {
  "責務": "LeagueParticipantConfig: データ生成リーグの1参加者設定（名前・family・選択段階・特殊規則）を保持する",
  "フィールド": {
    "name": "dg_<family>_r<n> または dg_<特殊名> の正式名",
    "family": "評価器 family 名。特殊参加者は balanced を基準にする",
    "selector": "候補選択の段階",
    "special": "特殊規則。基本48体は std::nullopt"
  },
  "補足": "IDは既存 ParticipantRegistry の participant_id で作る"
} */
struct LeagueParticipantConfig {
    std::string name;
    std::string family;
    SelectorLevel selector = SelectorLevel::r0;
    std::optional<SpecialRule> special;
};

/* {
  "責務": "league_configs: データ生成リーグの60参加者（基本48体と特殊12体）の設定を固定順で返す",
  "引数": "なし",
  "戻り値": "60件の設定。順序は基本48体（family順・R0〜R3順）の後に特殊12体",
  "処理": "family表と特殊表から組み合わせを作る",
  "補足": "基本48体は12 family × 4 selector、特殊12体は balanced と R2 を基準にする（#500）"
} */
[[nodiscard]] std::vector<LeagueParticipantConfig> league_configs();

/* {
  "責務": "selector_params: 選択段階に対応する初期帯幅と温度を返す",
  "引数": "level: 選択段階",
  "戻り値": "R0 は帯0、R1 は Δ0.5 / T0.2、R2 は Δ1.5 / T0.7、R3 は Δ3.0 の初期案（#500）",
  "処理": "段階ごとの定数表を引く"
} */
[[nodiscard]] SelectorParams selector_params(SelectorLevel level) noexcept;

/* {
  "責務": "family_weights: 評価器 family の特徴重みを返す",
  "引数": "family: family 名",
  "戻り値": "balanced は全特徴1。対象特徴は3倍（pilot で2〜4倍を決める、#500）。未知の family は std::invalid_argument",
  "処理": "family名から対象特徴を引き、重みを組み立てる"
} */
[[nodiscard]] std::array<double, kEvalFeatureCount> family_weights(std::string_view family);

/* {
  "責務": "weighted_score: 特徴ベクトルと重みの内積で候補の正規化scoreを計算する",
  "引数": "features: 候補の特徴値 / weights: family_weights の結果",
  "戻り値": "重み付き和。NaN や無限大を含む入力は std::invalid_argument",
  "処理": "各特徴に重みを掛けて合計する"
} */
[[nodiscard]] double weighted_score(const FeatureVector& features,
                                    const std::array<double, kEvalFeatureCount>& weights);

/* {
  "責務": "select_move_index: 正規化scoreの列から1候補の添字を選ぶ",
  "引数": "scores: 候補の正規化score（合法性の確定後の候補だけを渡す） / params: 段階と帯・温度 / calibrated: scoreが歩1相当に校正済みか / seed: 抽出の再現用seed",
  "戻り値": "scores 上の添字。R0 は最大値（同点は最小添字）",
  "処理": "R0 は argmax。R1〜R3 は最善との差が帯以内の候補に softmax（R3 は一様）を適用し、seed から決めた一様乱数で抽出する",
  "補足": "候補空・NaN・無限大・帯や温度が不正・未校正で R1〜R3 を使う場合は std::invalid_argument（#500）"
} */
[[nodiscard]] std::size_t select_move_index(const std::vector<double>& scores, const SelectorParams& params,
                                            bool calibrated, std::uint64_t seed);

/* {
  "責務": "selection_probabilities: select_move_index が各候補を選ぶ確率を、最終候補集合の上で返す",
  "引数": "scores: 候補の正規化score（合法性の確定後の候補だけを渡す） / params: 段階と帯・温度 / calibrated: scoreが歩1相当に校正済みか",
  "戻り値": "scores と同じ長さの確率列。総和は1。R0 は argmax（同点は最小添字）の1点に1を与える",
  "処理": "select_move_index と同じ帯・softmax・一様の規則で重みを作り、総和で割る。帯の外の候補は0",
  "補足": "選択確率は保存用の記録に使う（#500）。入力の検査は select_move_index と同じ条件で std::invalid_argument"
} */
[[nodiscard]] std::vector<double> selection_probabilities(const std::vector<double>& scores,
                                                          const SelectorParams& params, bool calibrated);

/* {
  "責務": "to_participant: 参加者設定を ParticipantRegistry に登録できる個体へ変換する",
  "引数": "config: 参加者設定",
  "戻り値": "kind=experimental、layer=raw、設定hash付きの個体（IDは計算済み）",
  "処理": "family・selector・特殊規則から設定hashを作り、participant_id で ID を作る",
  "補足": "実行予算の hash は固定node数の仮値（#500）。学習は必須ではないため layer は raw"
} */
[[nodiscard]] kadoka::best::Participant to_participant(const LeagueParticipantConfig& config);

/* {
  "責務": "register_league: 60参加者を登録済みの Registry へ追加する",
  "引数": "registry: 追加先の Registry",
  "戻り値": "なし。ID重複は std::invalid_argument",
  "処理": "league_configs の各設定を to_participant で変換し登録する"
} */
void register_league(kadoka::best::ParticipantRegistry& registry);

} // namespace kadoka::datagen
