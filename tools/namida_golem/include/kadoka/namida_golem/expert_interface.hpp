#pragma once

#include "kadoka/namida_golem/regret_pipeline.hpp"

#include <map>
#include <memory>
#include <optional>
#include <string>

namespace kadoka::namida_golem {

// {
//   責務: [Expert: メタ AI（賢者メリースライム）が複数の専門家を同じ形で呼ぶための抽象。局面の参照から報告を返す],
//   補足: [メリースライム側の Engine（#16）はこのリポジトリに無いため、Engine からの呼び出しは未接続。この型は呼ぶ側が使う契約だけを定める]
// }
class Expert {
  public:
    virtual ~Expert() = default;

    // {
    //   責務: [expert_id: 専門家の識別子を返す],
    //   戻り値: [識別子（例: regret-counterfactual）]
    // }
    virtual std::string expert_id() const = 0;

    // {
    //   責務: [query: 局面の参照に対する報告を返す],
    //   引数: [state_ref: 局面（情報集合）の参照]
    //   戻り値: [報告。知らない局面は nullopt]
    // }
    virtual std::optional<RegretExpertReport> query(const std::string& state_ref) const = 0;
};

// {
//   責務: [RegretExpert: 学習済みのソルバーを Regret / Counterfactual Expert として公開する],
//   フィールド: [solver_: ソルバー（共有）] [index_: 情報集合キーから番号への表] [hard_threshold_: 困難局面の閾値]
// }
class RegretExpert final : public Expert {
  public:
    // {
    //   責務: [コンストラクタ: 情報集合キーの表を作る],
    //   引数: [solver: 学習済みのソルバー（共有）] [hard_threshold: 困難局面の閾値（#309 仮値 0.05 を呼び出し側が決める）]
    // }
    RegretExpert(std::shared_ptr<const GenericCfrSolver> solver, double hard_threshold);

    std::string expert_id() const override;

    std::optional<RegretExpertReport> query(const std::string& state_ref) const override;

  private:
    std::shared_ptr<const GenericCfrSolver> solver_;
    std::map<std::string, std::size_t> index_;
    double hard_threshold_;
};

// {
//   責務: [serialize_expert_report: 報告を版付きの行形式（タブ区切り）に直列化する],
//   引数: [report: 検査を通った報告]
//   戻り値: [文字列。1行目 kadoka.regret_expert_report.v1。数値は %.17g],
//   エラー: [validate_expert_report が空でなければ std::invalid_argument]
// }
std::string serialize_expert_report(const RegretExpertReport& report);

// {
//   責務: [parse_expert_report: 直列化した報告を読み戻して検査する],
//   引数: [text: serialize_expert_report の出力] [error: 失敗理由の出力先]
//   戻り値: [報告。版・列数・数値・検査のどれかが不正なら nullopt]
// }
std::optional<RegretExpertReport> parse_expert_report(const std::string& text, std::string* error);

} // namespace kadoka::namida_golem
