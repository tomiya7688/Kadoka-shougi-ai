#pragma once

/* {"責務": "局面依存の寄せ評価器を提供する。3手以内の必勝（王手と非王手の両方）と即詰まされを局面から確定し、未証明の手は寄せの特徴の加重和で評価する", "依存": ["kadoka_shogi_core（合法手・局面遷移・利き）"], "補足": "3手より深い証明は FinishProver へ接続する（Issue #191・#192 の実装に依存し、現在は未接続）。千日手は Position に履歴が無いため扱わない"} */

#include "kadoka/finish_evaluator/finish_evaluator.hpp"

namespace kadoka::finish_evaluator {

/* {"責務": "FinishFeatures: 候補手を指した後の局面の、寄せに関する特徴を保持する", "フィールド": {"king_escapes": "相手玉が動ける合法手の数（逃走先）", "replies": "相手の合法応手の数（受けの幅）", "sealed": "相手玉の周囲8升のうち攻め方の利きがある升の数（退路封鎖）", "attackers": "相手玉か周囲8升に利く攻め方の盤上の駒の数（脅威の独立性・連携）", "threat": "王手でない手で、相手が何もしなければ次に詰む（詰めろ）なら1、それ以外は0", "proximity": "攻め方の盤上の駒（玉を除く）の相手玉への近さの合計（到達性・寄せ距離の代用）"}} */
struct FinishFeatures {
    int king_escapes = 0;
    int replies = 0;
    int sealed = 0;
    int attackers = 0;
    int threat = 0;
    double proximity = 0.0;
};

/* {"責務": "FinishWeights: 未証明の手の評価に使う特徴の重みを保持する", "フィールド": {"escape": "逃走先1つあたりの減点", "reply": "応手10手あたりの減点", "sealed": "封鎖1升あたりの加点", "attacker": "攻め駒1枚あたりの加点", "threat": "詰めろの加点", "proximity": "近さの合計への係数"}, "補足": "既定値は finish_weight_experiment の比較で選んだ（人工局面による仮の値、Issue #193）"} */
struct FinishWeights {
    double escape = 1.0;    /* #193 仮の値（人工局面の比較で選定） */
    double reply = 1.0;     /* #193 仮の値（人工局面の比較で選定） */
    double sealed = 0.0;    /* #193 仮の値（人工局面の比較で選定） */
    double attacker = 0.0;  /* #193 仮の値（人工局面の比較で選定） */
    double threat = 0.0;    /* #193 仮の値（人工局面の比較で選定） */
    double proximity = 0.0; /* #193 仮の値（人工局面の比較で選定） */
};

/* {"責務": "FinishProver: 3手より深い詰み・必至の証明を差し込む接続口（Issue #191・#192）", "補足": "実装は本層に含めない"} */
class FinishProver {
  public:
    /* {"責務": "~FinishProver: 派生クラスを基底ポインタ経由で安全に破棄する", "副作用": "なし", "エラー": "なし"} */
    virtual ~FinishProver() = default;

    /* {"責務": "prove: 候補手を指した後の局面の証明状態を返す", "引数": {"after_move": "候補手を指した後の局面（相手の手番）"}, "戻り値": {"status": "候補手を指した側から見た証明状態。分からなければ Unknown"}, "副作用": "派生クラスの定義に従う", "エラー": "派生クラスの定義に従う"} */
    [[nodiscard]] virtual ProofStatus prove(const Position& after_move) const = 0;
};

/* {"責務": "compute_finish_features: 候補手を指した後の局面から寄せの特徴を求める", "引数": {"after_move": "候補手を指した後の局面（相手の手番）"}, "戻り値": {"features": "指した側から見た寄せの特徴。相手玉が無ければ盤面の特徴は0"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] FinishFeatures compute_finish_features(const Position& after_move);

/* {"責務": "score_finish_features: 特徴の加重和を求める", "引数": {"features": "寄せの特徴", "weights": "重み"}, "戻り値": {"score": "大きいほど寄せに近い評価値"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] double score_finish_features(const FinishFeatures& features, const FinishWeights& weights) noexcept;

/* {"責務": "HeuristicFinishEvaluator: 短手数の証明と寄せの特徴で合法手を評価する", "処理": ["1: 即詰みと3手以内の必勝を ProvenWin にする（手数が短いほど高い評価値）", "2: 相手に即詰まされる手を ProvenLoss にする", "3: 残りは接続された FinishProver に問い合わせ、評価値は特徴の加重和にする"], "フィールド": {"weights_": "特徴の重み", "prover_": "深い証明の接続口（所有しない。未接続なら nullptr）", "use_short_proof_": "短手数の証明を行うか（重みの比較実験では無効にする）"}} */
class HeuristicFinishEvaluator final : public FinishEvaluator {
  public:
    /* {"責務": "HeuristicFinishEvaluator: 重みと証明の接続を受け取る", "引数": {"weights": "特徴の重み", "prover": "深い証明器（所有しない。nullptr は未接続）", "use_short_proof": "3手以内の証明と即詰まされの判定を行うか"}, "副作用": "なし", "エラー": "なし"} */
    explicit HeuristicFinishEvaluator(FinishWeights weights = {}, const FinishProver* prover = nullptr,
                                      bool use_short_proof = true)
        : weights_(weights), prover_(prover), use_short_proof_(use_short_proof) {}

    /* {"責務": "name: 評価器の表示名を返す", "戻り値": {"name": "heuristic_finish_v1"}} */
    [[nodiscard]] std::string name() const override {
        return "heuristic_finish_v1";
    }

    /* {"責務": "evaluate: 合法手ごとの証明状態と評価値を求める", "引数": {"position": "現在の局面（変更しない）", "legal_moves": "評価する合法手の列"}, "戻り値": {"scores": "legal_moves と同じ順・同じ件数の寄せ評価"}, "副作用": "なし（prover の定義に従う）", "エラー": "prover の定義に従う"} */
    [[nodiscard]] std::vector<FinishScore> evaluate(const Position& position,
                                                    std::span<const Move> legal_moves) const override;

  private:
    FinishWeights weights_;
    const FinishProver* prover_;
    bool use_short_proof_;
};

} /* namespace kadoka::finish_evaluator */
