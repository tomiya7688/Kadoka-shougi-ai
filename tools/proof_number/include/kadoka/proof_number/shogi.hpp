#pragma once

/* {"責務": "将棋のCore審判をProofGameへ接続し、数学者エレメンダールのEngine、参加者情報、昇格の安全規則を提供する（Issue #436）", "依存": ["kadoka_shogi_core", "kadoka_shogi_best_manifest", "search.hpp"]} */

#include "kadoka/best/champion_gate.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/proof_number/search.hpp"

#include <set>

namespace kadoka::proof_number {

/* {"責務": "ShogiProofGame: 合法手、打ち歩詰め、成り、持駒、千日手、連続王手、入玉宣言、500手をCoreへ委譲する。状態は初期局面からのSFENをセミコロンで連ねた履歴", "補足": ["合意による持将棋は相手の同意が必要なため扱わない", "入玉宣言は着手 win として扱う"]} */
class ShogiProofGame final : public ProofGame {
  public:
    /* {"責務": "rule_version: 版を返す", "引数": {}, "戻り値": {"version": "版"}} */
    [[nodiscard]] std::string rule_version() const override;
    /* {"責務": "side_to_move: 末尾局面の手番を返す", "引数": {"state": "履歴"}, "戻り値": {"side": "先手はFirst"}} */
    [[nodiscard]] Side side_to_move(const std::string& state) const override;
    /* {"責務": "legal_moves: Coreの合法手と成立する入玉宣言を返す", "引数": {"state": "履歴"}, "戻り値": {"moves": "USI形式の手。終局では空"}} */
    [[nodiscard]] std::vector<std::string> legal_moves(const std::string& state) const override;
    /* {"責務": "apply: 合法手を適用して履歴を伸ばす", "引数": {"state": "履歴", "move": "USI形式かwin"}, "戻り値": {"next": "次の状態"}, "エラー": {"std::invalid_argument": "合法でない手"}} */
    [[nodiscard]] std::string apply(const std::string& state, const std::string& move) const override;
    /* {"責務": "terminal: 宣言、千日手、詰み、500手の順に裁定する", "引数": {"state": "履歴"}, "戻り値": {"outcome": "結果または対局中"}} */
    [[nodiscard]] std::optional<Outcome> terminal(const std::string& state) const override;
};

/* {"責務": "shogi_state: 局面の履歴を状態文字列にする", "引数": {"history": "初期局面からの局面列"}, "戻り値": {"state": "状態"}, "エラー": {"std::invalid_argument": "空の履歴"}} */
[[nodiscard]] std::string shogi_state(std::span<const shogi::Position> history);

/* {"責務": "ElementalMathEngine: 手番側の強制勝利を命題にPN-MCTSで着手を選ぶ。検証器を通らない証明は使わない", "フィールド": {"config_": "固定設定"}} */
class ElementalMathEngine final : public shogi::Engine {
  public:
    /* {"責務": "ElementalMathEngine: 固定設定を保持する", "引数": {"config": "探索設定"}, "戻り値": {}} */
    explicit ElementalMathEngine(SearchConfig config = default_config());
    /* {"責務": "default_config: 将棋の初期設定を返す", "引数": {}, "戻り値": {"config": "証明予算配分の設定。数値は #436 の仮の値"}} */
    [[nodiscard]] static SearchConfig default_config();
    /* {"責務": "name: 名前を返す", "引数": {}, "戻り値": {"name": "elemental_math"}} */
    [[nodiscard]] std::string name() const override;
    /* {"責務": "history_aware: 履歴を使うことを返す", "引数": {}, "戻り値": {"aware": "true"}} */
    [[nodiscard]] bool history_aware() const override;
    /* {"責務": "search: 現在局面だけを履歴として探索する", "引数": {"position": "局面", "limits": "制限"}, "戻り値": {"result": "結果"}} */
    [[nodiscard]] shogi::SearchResult search(const shogi::Position& position,
                                             const shogi::SearchLimits& limits) override;
    /* {"責務": "search: 履歴付きで探索する", "処理": ["1: 履歴の末尾を照合する", "2: 制限を設定へ反映する", "3: 探索し、証跡を再検証する"], "引数": {"request": "探索要求"}, "戻り値": {"result": "手、評価、節点数、停止理由と証明状態のinfo"}, "エラー": {"std::invalid_argument": "履歴の不一致"}} */
    [[nodiscard]] shogi::SearchResult search(const shogi::SearchRequest& request) override;

  private:
    SearchConfig config_;
};

/* {"責務": "make_registry_participant: 再現に必要な設定hashを持つ参加者を作る", "引数": {"config": "探索設定"}, "戻り値": {"participant": "Registryへ登録できる参加者"}} */
[[nodiscard]] best::Participant make_registry_participant(const SearchConfig& config);

/* {"責務": "proof_safety_rule: 誤証明が1件でも増える候補を昇格させない安全指標を返す", "引数": {}, "戻り値": {"rule": "false_proofsの悪化を0にする規則"}} */
[[nodiscard]] best::SafetyMetricRule proof_safety_rule();

/* {"責務": "champion_after_rollback: 取り消した候補を除いた最新の公式モデルを返す。履歴は書き換えない", "引数": {"history": "昇格ゲート履歴", "initial": "最初の公式モデル", "revoked_versions": "取り消すモデルの id@version"}, "戻り値": {"champion": "公式モデル"}} */
[[nodiscard]] best::ArtifactReference champion_after_rollback(const best::ChampionGateHistory& history,
                                                              const best::ArtifactReference& initial,
                                                              const std::set<std::string>& revoked_versions);

} // namespace kadoka::proof_number
