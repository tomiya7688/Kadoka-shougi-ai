#pragma once

#include "kadoka/best/champion_gate.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/memo/policy.hpp"
#include "kadoka/model_registry/model_registry.hpp"

#include <vector>

namespace kadoka::memo {

/* {"責務": "昇格した固定方策の版を積み、直前の版へ戻せるようにする", "フィールド": {"versions_": "昇格順の版"}} */
class ChampionSlot {
  public:
    /* {"責務": "最初のChampionを置く", "引数": {"model": "版", "policy": "方策"}} */
    ChampionSlot(best::ArtifactReference model, MemoPolicy policy);

    /* {"責務": "共通の昇格ゲートがpromoteの時だけ昇格する", "引数": {"input": "現ChampionとcandidateのID・成績・閾値（候補は現Championと異なるIDにする）", "policy": "候補の方策"}, "戻り値": "昇格したらtrue", "エラー": {"invalid_argument": "入力不正、または比較元が現Championでない"}} */
    bool promote(const best::GateInput& input, MemoPolicy policy);

    /* {"責務": "直前の版へ戻す", "戻り値": "戻せたらtrue（最初の版ではfalse）"} */
    bool rollback() noexcept;

    /* {"責務": "現在の版を参照する", "戻り値": "ID と版"} */
    [[nodiscard]] const best::ArtifactReference& model() const noexcept {
        return versions_.back().first;
    }

    /* {"責務": "現在の方策を参照する", "戻り値": "固定方策"} */
    [[nodiscard]] const MemoPolicy& policy() const noexcept {
        return versions_.back().second;
    }

  private:
    std::vector<std::pair<best::ArtifactReference, MemoPolicy>> versions_;
};

/* {"責務": "方策のAI Package用model manifestを作る", "引数": {"model": "ID と版", "policy": "方策（内容のSHA-256を記録）", "license": "配布ライセンス"}, "戻り値": "検証済みmanifest", "エラー": {"invalid_argument": "項目が不正"}} */
[[nodiscard]] model_registry::ModelManifest make_package_manifest(const best::ArtifactReference& model,
                                                                  const MemoPolicy& policy, const std::string& license);

/* {"責務": "リーグ登録用の参加者を作る", "引数": {"model": "ID と版", "policy": "方策"}, "戻り値": "experimental区分のParticipant"} */
[[nodiscard]] best::Participant make_participant(const best::ArtifactReference& model, const MemoPolicy& policy);

} // namespace kadoka::memo
