#pragma once

// {
//   責務: [長老ピヨル（#440）の対局外の学習、規則構造の候補生成と監査、知恵袋archive、Champion管理を提供する。対局中の規則は変更しない],
//   依存: [kadoka/fuzzy/piyoru.hpp, kadoka/best/champion_gate.hpp]
// }

#include "kadoka/best/champion_gate.hpp"
#include "kadoka/fuzzy/piyoru.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::fuzzy::piyoru {

// {
//   責務: [Sample: 学習・評価に使う1局面],
//   フィールド: [game_id: 対局の識別子（タブと改行と,を含まない）] [values: 正規化済み特徴] [target: 目標評価0..1（手番側の結果など）]
// }
struct Sample {
    std::string game_id;
    std::vector<std::optional<double>> values;
    double target = 0.5;
};

// {
//   責務: [DataSplit: 学習・選抜・最終評価を対局単位で分けた組],
//   フィールド: [train: 学習用] [validation: 選抜用] [test: 最終評価用（採否に使わない）]
// }
struct DataSplit {
    std::vector<Sample> train;
    std::vector<Sample> validation;
    std::vector<Sample> test;
};

// {
//   責務: [split_by_game: 対局IDのhashで決定的に6:2:2へ分ける],
//   引数: [samples: 局面の列],
//   戻り値: [同じ対局が複数の組に入らない分割]
// }
[[nodiscard]] DataSplit split_by_game(const std::vector<Sample>& samples);

// {
//   責務: [mean_squared_error: 規則集の推論値と目標の平均二乗誤差を求める],
//   引数: [set: 規則集] [samples: 局面の列] [kind: 推論方式],
//   戻り値: [誤差。局面が無ければnullopt]
// }
[[nodiscard]] std::optional<double> mean_squared_error(const RuleSet& set, const std::vector<Sample>& samples,
                                                       InferenceKind kind);

// {
//   責務: [TuneConfig: 重みとmembership境界の制約付き最適化の設定。値は暫定（#440）],
//   フィールド: [weight_step: 重みの刻み] [min_weight: 重みの下限] [shift_step: 境界移動の刻み] [max_shift: 移動量の上限] [passes: 走査回数]
// }
struct TuneConfig {
    double weight_step = 0.25;
    double min_weight = 0.0;
    double shift_step = 0.05;
    double max_shift = 0.15;
    int passes = 3;
};

// {
//   責務: [tune_parameters: 座標降下で規則重みと入力membershipの平行移動を学習する。規則の構造は変えない],
//   引数: [base: 初期規則集] [train: 学習用] [config: 制約],
//   戻り値: [学習誤差が下がった変更だけを適用した規則集。版に+weightsを付ける]
// }
[[nodiscard]] RuleSet tune_parameters(const RuleSet& base, const std::vector<Sample>& train, const TuneConfig& config);

// {
//   責務: [StructureIssues: 規則の重複と矛盾の組を持つ],
//   フィールド: [duplicates: 前件と後件が同じ規則IDの組] [contradictions: 前件が同じで後件が違う規則IDの組]
// }
struct StructureIssues {
    std::vector<std::pair<std::string, std::string>> duplicates;
    std::vector<std::pair<std::string, std::string>> contradictions;
};

// {
//   責務: [inspect_structure: 重複と矛盾を調べる。規則は1段で中間概念が無いため依存の循環は生じない],
//   引数: [set: 規則集],
//   戻り値: [重複と矛盾の一覧]
// }
[[nodiscard]] StructureIssues inspect_structure(const RuleSet& set);

// {
//   責務: [propose_structures: 削除・重複統合・追加の候補規則集を作る],
//   引数: [base: 現在の規則集] [max_rules: 規則数の上限],
//   戻り値: [上限以内で矛盾の無い候補。保護規則は削除しない]
// }
[[nodiscard]] std::vector<RuleSet> propose_structures(const RuleSet& base, std::size_t max_rules);

// {
//   責務: [KnowledgeStage: 手作り固定版・パラメータ学習版・規則構造学習版を区別する],
//   値: [manual: 手作り] [parameters: 重みと境界の学習] [structure: 構造の学習]
// }
enum class KnowledgeStage { manual, parameters, structure };

// {
//   責務: [ArchiveEntry: 知恵袋の1世代],
//   フィールド: [generation: 世代番号（1始まり）] [parent: 親の世代（0は無し）] [stage: 区分] [accepted: 採否] [reason: 採否理由] [validation_loss: 選抜用の誤差] [game_ids: 由来の棋譜] [rules: 規則集]
// }
struct ArchiveEntry {
    std::size_t generation = 0;
    std::size_t parent = 0;
    KnowledgeStage stage = KnowledgeStage::manual;
    bool accepted = false;
    std::string reason;
    double validation_loss = 0.0;
    std::vector<std::string> game_ids;
    RuleSet rules;
};

// {
//   責務: [KnowledgeArchive: 採否を問わず世代を追記だけで保存する],
//   フィールド: [entries_: 世代順の記録]
// }
class KnowledgeArchive {
  public:
    // {
    //   責務: [append: 世代番号を振って追記する],
    //   引数: [entry: 追記する世代（generationは上書き）],
    //   戻り値: [世代番号],
    //   エラー: [親が未来の世代、理由や識別子に区切り文字がある場合は std::invalid_argument]
    // }
    std::size_t append(ArchiveEntry entry);

    // {
    //   責務: [entries: 記録を参照する],
    //   戻り値: [世代順の記録]
    // }
    [[nodiscard]] const std::vector<ArchiveEntry>& entries() const noexcept;

  private:
    std::vector<ArchiveEntry> entries_;
};

// {
//   責務: [serialize_archive: archiveを版付きのタブ区切り文書にする],
//   引数: [archive: 保存する記録],
//   戻り値: [文書]
// }
[[nodiscard]] std::string serialize_archive(const KnowledgeArchive& archive);

// {
//   責務: [deserialize_archive: 文書からarchiveを復元する。入力の概念はinitial_rule_setを基準にする],
//   引数: [text: serialize_archive の文書],
//   戻り値: [復元したarchive],
//   エラー: [形式不正は std::invalid_argument]
// }
[[nodiscard]] KnowledgeArchive deserialize_archive(const std::string& text);

// {
//   責務: [improve_structure: 学習用で最良の候補を選び、独立した選抜用が改善した時だけ採用してarchiveに残す],
//   引数: [base: 現在の規則集] [split: 分割済みデータ] [max_rules: 規則数の上限] [min_gain: 必要な改善量（事前固定）] [parent: 親の世代] [archive: 記録先],
//   戻り値: [採用した規則集。不採用ならbase]
// }
[[nodiscard]] RuleSet improve_structure(const RuleSet& base, const DataSplit& split, std::size_t max_rules,
                                        double min_gain, std::size_t parent, KnowledgeArchive& archive);

// {
//   責務: [ChampionLine: Championの世代の並びを持ち、昇格とrollbackを行う],
//   フィールド: [line_: 昇格順の世代番号。末尾が現Champion]
// }
class ChampionLine {
  public:
    // {
    //   責務: [ChampionLine: 最初のChampionを指定する],
    //   引数: [initial: 世代番号]
    // }
    explicit ChampionLine(std::size_t initial);

    // {
    //   責務: [champion: 現Championの世代を返す],
    //   戻り値: [世代番号]
    // }
    [[nodiscard]] std::size_t champion() const noexcept;

    // {
    //   責務: [apply: 昇格ゲートを評価し、promoteの時だけ候補を昇格する],
    //   引数: [candidate: 候補の世代] [input: 棋力と安全指標（速度・fallback率など）と事前固定の閾値。公式と候補のモデルIDは世代ごとに別にする],
    //   戻り値: [昇格したらtrue。入力不正・据え置き・対局不足はfalse]
    // }
    bool apply(std::size_t candidate, const best::GateInput& input);

    // {
    //   責務: [rollback: 直前のChampionへ戻す],
    //   戻り値: [戻せたらtrue。初代だけならfalse]
    // }
    bool rollback() noexcept;

  private:
    std::vector<std::size_t> line_;
};

} // namespace kadoka::fuzzy::piyoru
