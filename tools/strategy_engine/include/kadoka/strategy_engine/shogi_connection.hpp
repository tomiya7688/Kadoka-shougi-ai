#pragma once

/* {
  "責務": {"shogi_connection": "StrategyEngine を将棋の局面と、依存元の型（ユキムラ #305 の YukiExpert・ExpertManifest、メリースライム #443 の ExpertCall・RootEvidence・ExpertSpec）へ接続する。将棋の Game Adapter、ユキムラの StrategyLike 包み、Manifest の変換、専門AI実行への接続を提供する（Issue #210）"},
  "依存": [
    "kadoka/strategy_engine/strategy_engine.hpp（StrategyEngine・StrategyManifest）",
    "kadoka/yukimura/expert.hpp（YukiExpert・ExpertManifest・profile_for_time）（kadoka_shogi_yukimura）",
    "kadoka/merry_slime/expert_runner.hpp（ExpertCall・ExpertCallResult・ExpertSpec）と evidence_fusion.hpp（RootEvidence）（kadoka_shogi_merry_slime）",
    "kadoka/movegen.hpp・kadoka/usi.hpp（kadoka_shogi_core）"
  ],
  "補足": ["ExpertRunner への登録は ExpertSpec.cancellable を要求するが、YukiExpert に取消の契約は無い（Issue #498 で実装する）。そのため to_expert_spec は cancellable を false にし、登録は拒否される"]
}
*/

#include "kadoka/ai_technique/contract.hpp"
#include "kadoka/merry_slime/budget_plan.hpp"
#include "kadoka/merry_slime/evidence_fusion.hpp"
#include "kadoka/merry_slime/expert_runner.hpp"
#include "kadoka/position.hpp"
#include "kadoka/strategy_engine/strategy_engine.hpp"
#include "kadoka/yukimura/expert.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::strategy_engine {

/* {
  "責務": {"ShogiMoveKey": "将棋の指し手を == で比べられる値として包む（shogi::Move は == を持たないため）"},
  "フィールド": {"move": "包んだ指し手（移動元・移動先・打つ駒・成り）"},
  "補足": ["比較は4つのフィールドで行う。同じ手は同じ値とみなす"]
}
*/
struct ShogiMoveKey {
    shogi::Move move{};

    /* {
      "責務": {"operator==": "2つの指し手が同じかを、移動元・移動先・打つ駒・成りで比べる"},
      "処理": ["1: 移動元・移動先・打つ駒・成りを順に比べる"],
      "引数": {"left": "比べる手", "right": "比べる手"},
      "戻り値": {"same": "同じ手なら true"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    friend bool operator==(const ShogiMoveKey& left, const ShogiMoveKey& right) {
        return left.move.from == right.move.from && left.move.to == right.move.to &&
               left.move.drop_piece == right.move.drop_piece && left.move.promote == right.move.promote;
    }
};

/* {
  "責務": {"ShogiAdapter": "将棋の Game Adapter。局面（shogi::Position）と合法手（ShogiMoveKey）を供給する（#208 の GameAdapterLike）"},
  "フィールド": {"game_name": "対応ゲームの名前（\"shogi\"）"},
  "補足": ["合法手は kadoka_shogi_core の generate_legal_moves に任せる（規則の正本はコア側）"]
}
*/
struct ShogiAdapter {
    using State = shogi::Position;
    using Move = ShogiMoveKey;
    static constexpr std::string_view game_name = "shogi";

    /* {
      "責務": {"legal_moves": "局面の合法手を ShogiMoveKey の列で返す"},
      "処理": ["1: generate_legal_moves で合法手を生成する", "2: 各手を ShogiMoveKey に包む"],
      "引数": {"state": "局面（変更しない）"},
      "戻り値": {"moves": "合法手の列。詰みなどで空のこともある"},
      "副作用": "なし",
      "エラー": {}
    }
    */
    [[nodiscard]] std::vector<ShogiMoveKey> legal_moves(const shogi::Position& state) const;
};

/* {
  "責務": {"YukiStrategy": "YukiExpert（ユキムラ #305）を StrategyLike として包み、時間の帯で1手を決めさせる"},
  "フィールド": {"expert_": "包んだ Expert（寿命は呼び出し側が保つ）"},
  "補足": ["時間制限（time_limit）は必須。既定の予算は決めていない（未決定の値を置かない）", "node_limit と depth_limit は未対応（ユキムラは時間の帯で止まる）"]
}
*/
class YukiStrategy final {
  public:
    using Request = ai_technique::DecisionRequest<shogi::Position, ShogiMoveKey>;

    /* {
      "責務": {"YukiStrategy": "YukiExpert を参照して Strategy を作る"},
      "処理": ["1: Expert を保持する"],
      "引数": {"expert": "ユキムラの Expert（寿命は Strategy より長いこと）"},
      "戻り値": {},
      "副作用": "なし",
      "エラー": {}
    }
    */
    explicit YukiStrategy(const yukimura::YukiExpert& expert);

    /* {
      "責務": {"name": "Strategy の識別子（ExpertManifest から作る family.technique@version）を返す"},
      "処理": ["1: Expert の manifest から from_expert_manifest で識別子を作る"],
      "引数": {},
      "戻り値": {"name": "例: expert.yukimura@1"},
      "副作用": "なし",
      "エラー": {"std::invalid_argument": "Manifest の識別子が形式を満たさない"}
    }
    */
    [[nodiscard]] std::string name() const;

    /* {
      "責務": {"decide": "time_limit の予算で YukiExpert::choose を呼び、1手を決める"},
      "処理": [
        "1: time_limit が無ければ拒否する（既定の予算は未決定）",
        "2: node_limit・depth_limit が指定されていれば拒否する（未対応）",
        "3: 予算をミリ秒に直し、profile_for_time で帯を選ぶ",
        "4: choose で1手を選び、最善手を ShogiMoveKey にして Decision を作る"
      ],
      "引数": {"request": "1手の決定の入力（局面と合法手）"},
      "戻り値": {"decision": "選んだ手・評価値（cp相当）・ノード数・到達深さ。確信度は empty（#212 で定義）"},
      "副作用": "なし",
      "エラー": {"std::invalid_argument": "time_limit が無い、node_limit・depth_limit がある、予算が1ms未満", "std::logic_error": "合法手があるのに最善手が無い"}
    }
    */
    [[nodiscard]] ai_technique::Decision<ShogiMoveKey> decide(const Request& request) const;

  private:
    const yukimura::YukiExpert& expert_;
};

/* {
  "責務": {"from_expert_manifest": "ExpertManifest（#305）を StrategyManifest に変換する。識別子は expert.<id>@<版> とする"},
  "処理": [
    "1: technique_id を \"expert.\" + id + \"@\" + network_version で作る（family は expert に固定する）",
    "2: display_name・search・learns を複写し、source を \"expert\" とする",
    "3: validate_manifest で検査する"
  ],
  "引数": {"expert": "専門AIの識別情報", "game": "対応ゲームの名前（例: shogi）"},
  "戻り値": {"manifest": "変換した StrategyManifest"},
  "副作用": "なし",
  "エラー": {"std::invalid_argument": "id が識別子の形式を満たさない、または game が空"},
  "補足": ["family を専門AIごとに変える案は退けた（family は手法の系統を表し、#210 の探索ファミリとは別の軸のため）"]
}
*/
[[nodiscard]] StrategyManifest from_expert_manifest(const yukimura::ExpertManifest& expert, std::string_view game);

/* {
  "責務": {"to_expert_spec": "StrategyManifest を専門AIの宣言（ExpertSpec #443）に変換する"},
  "処理": [
    "1: technique_id を family.technique@version に分け、family と version を取り出す",
    "2: id に technique_id を入れ、supports_proof は false、cancellable は false とする",
    "3: cost_ms を入れる"
  ],
  "引数": {"manifest": "手法の識別情報", "cost_ms": "1局面あたりの想定費用（ミリ秒。ExpertRunner では記録のみ使う）"},
  "戻り値": {"spec": "専門AIの宣言"},
  "副作用": "なし",
  "エラー": {"std::invalid_argument": "technique_id が識別子の形式を満たさない"},
  "補足": ["cancellable を false にするため、ExpertRunner::register_expert は拒否する（取消契約は Issue #498 で実装する）"]
}
*/
[[nodiscard]] merry_slime::ExpertSpec to_expert_spec(const StrategyManifest& manifest, double cost_ms);

/* {
  "責務": {"make_root_evidence": "1手の決定を、専門AIの根の評価（RootEvidence #443）に変換する"},
  "処理": [
    "1: move_usi を move_to_usi で作る",
    "2: score と depth を複写し、尺度は CentiPawn、視点は手番側、種類は点推定、状態は完了とする"
  ],
  "引数": {"expert_id": "専門AIの識別子（ExpertSpec.id と同じ）", "decision": "手法の決定結果"},
  "戻り値": {"evidence": "根の評価"},
  "副作用": "なし",
  "エラー": {},
  "補足": ["ユキムラの評価値の尺度を cp 相当と仮定している。尺度の確認は未完了（#210）"]
}
*/
[[nodiscard]] merry_slime::RootEvidence make_root_evidence(const std::string& expert_id,
                                                           const ai_technique::Decision<ShogiMoveKey>& decision);

/* {
  "責務": {"make_expert_call": "StrategyEngine の手法を、専門AI実行器（ExpertRunner #443）の実行関数に変換する"},
  "処理": [
    "1: 割り当ての時間を time_limit にして engine.decide を呼ぶ（ノード数は指定しない。超過は ExpertRunner が事後に判定する）",
    "2: 決定の時間を steady_clock で測り、ノード数と根の評価を ExpertCallResult に入れる"
  ],
  "引数": {"engine": "手法を登録した Engine（寿命は呼び出し側が保つ）", "technique_id": "手法の識別子", "state": "局面（寿命は呼び出し側が保つ）", "seed": "乱数の種"},
  "戻り値": {"call": "専門AI実行器に登録する実行関数"},
  "副作用": "実行関数を呼ぶと engine.decide が呼ばれる",
  "エラー": {"std::invalid_argument": "割り当て時間が1ms未満（実行時に投げ、専門AIは Failed として記録される）"}
}
*/
[[nodiscard]] merry_slime::ExpertCall make_expert_call(const StrategyEngine<ShogiAdapter>& engine,
                                                       std::string technique_id, const shogi::Position& state,
                                                       std::uint64_t seed);

} // namespace kadoka::strategy_engine
