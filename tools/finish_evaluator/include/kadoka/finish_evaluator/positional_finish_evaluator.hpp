#pragma once

/* {"責務": "局面の特徴（玉の逃走先・退路封鎖・攻め駒の利きと距離・受けの数）から寄せ評価を返す評価器と、証明探索を繋ぐ口を提供する", "依存": ["kadoka_shogi_core", "finish_evaluator.hpp"], "補足": "1手詰めと1手で詰まされる形だけを自前で判定する。それより深い詰み証明は Issue #191、必至・詰めろ判定は Issue #192 の実装を ProofProvider として接続する（未接続）。駒得と王手そのものは評価しない"} */

#include "kadoka/finish_evaluator/finish_evaluator.hpp"

#include <span>
#include <string>
#include <vector>

namespace kadoka::finish_evaluator {

/* {"責務": "FinishFeatures: 候補手を指した後の局面の寄せ特徴を保持する", "フィールド": {"king_escapes": "相手玉が移れる合法手の数", "escape_room": "相手玉が逃げた先で空いている隣接マス数の最大", "sealed_squares": "相手玉の隣接8マスのうち攻め側の利きがあるマス数", "attacker_sources": "相手玉の周囲3x3へ動ける攻め側の駒（打つ駒は種類）の数。脅威の独立性の近似", "attacker_distance": "相手玉に近い攻め側の駒（玉を除く）最大3枚のチェビシェフ距離の平均。3枚に満たない分は8とする。推定寄せ距離", "replies": "相手の合法手の数（受けの数）", "gives_check": "王手かどうか（記録用。評価には使わない）"}} */
struct FinishFeatures {
    unsigned king_escapes = 0;
    unsigned escape_room = 0;
    unsigned sealed_squares = 0;
    unsigned attacker_sources = 0;
    double attacker_distance = 8.0;
    unsigned replies = 0;
    bool gives_check = false;
};

/* {"責務": "FinishWeights: 特徴ごとの重みを保持する（大きいほど重視。0で特徴を外す）", "フィールド": {"king_escapes": "逃走先の減点", "escape_room": "逃げた先の広さの減点", "sealed_squares": "退路封鎖の加点", "attacker_sources": "独立した攻め駒の加点", "attacker_distance": "距離の減点", "replies": "受けの数の減点"}, "補足": "既定値は finish_weight_experiment の比較実験で選んだ値（doc/training/FINISH_EVALUATOR_V1.md）"} */
struct FinishWeights {
    double king_escapes = 1.0;
    double escape_room = 3.0;
    double sealed_squares = 0.0;
    double attacker_sources = 1.0;
    double attacker_distance = 0.5;
    double replies = 0.0;
};

/* {"責務": "ProofProvider: 詰み・必至の証明探索を接続する口（Issue #191、Issue #192。実装は未接続）", "フィールド": {"なし": "状態は派生クラスが持つ"}} */
class ProofProvider {
  public:
    /* {"責務": "~ProofProvider: 派生クラスを基底ポインタ経由で安全に破棄する", "副作用": "なし", "エラー": "なし"} */
    virtual ~ProofProvider() = default;

    /* {"責務": "prove: 攻め側が指した直後の局面の証明状態を返す", "引数": {"after_move": "受け側が手番の局面"}, "戻り値": {"status": "攻め側の勝ちが証明できれば ProvenWin、寄せ切れないと証明できれば ProvenLoss、他は Unknown"}, "副作用": "派生クラスの定義に従う", "エラー": "派生クラスの定義に従う"} */
    [[nodiscard]] virtual ProofStatus prove(const Position& after_move) const = 0;
};

/* {"責務": "compute_finish_features: 候補手を指した後の寄せ特徴を求める", "処理": ["1: 指した後の局面で相手の合法手を数える", "2: 玉の逃走先と逃げた先の広さを数える", "3: 玉周りの利き・攻め駒の数・距離を数える"], "引数": {"position": "指す前の局面", "move": "合法手"}, "戻り値": {"features": "寄せ特徴。相手玉が無い局面では既定値と replies と gives_check だけ"}, "副作用": "なし", "エラー": "move が適用できなければ std::invalid_argument"} */
[[nodiscard]] FinishFeatures compute_finish_features(const Position& position, const Move& move);

/* {"責務": "score_finish_features: 特徴と重みの加重和を返す", "引数": {"features": "寄せ特徴", "weights": "重み"}, "戻り値": {"score": "大きいほど寄せに近い評価値"}, "副作用": "なし", "エラー": "なし"} */
[[nodiscard]] double score_finish_features(const FinishFeatures& features, const FinishWeights& weights) noexcept;

/* {"責務": "PositionalFinishEvaluator: 局面の特徴と証明状態で合法手を評価する", "フィールド": {"weights_": "特徴の重み", "proof_": "接続した証明探索（未接続なら nullptr。所有しない）"}} */
class PositionalFinishEvaluator final : public FinishEvaluator {
  public:
    /* {"責務": "PositionalFinishEvaluator: 重みと証明探索を受け取る", "引数": {"weights": "特徴の重み", "proof": "証明探索。評価器より長く生存させる。nullptr なら未接続"}, "副作用": "なし", "エラー": "重みが非有限なら std::invalid_argument"} */
    explicit PositionalFinishEvaluator(FinishWeights weights = {}, const ProofProvider* proof = nullptr);

    /* {"責務": "name: 評価器の表示名を返す", "戻り値": {"name": "positional_finish_v1"}} */
    [[nodiscard]] std::string name() const override;

    /* {"責務": "evaluate: 合法手ごとに証明状態と評価値を返す", "処理": ["1: 相手の合法手が無ければ ProvenWin（1手詰め。評価値は他の勝ちより上）", "2: 相手に1手詰めがあれば ProvenLoss", "3: それ以外は接続した証明探索に尋ね、評価値は特徴の加重和にする"], "引数": {"position": "現在の局面（変更しない）", "legal_moves": "評価する合法手"}, "戻り値": {"scores": "legal_moves と同じ順・件数"}, "副作用": "証明探索の定義に従う", "エラー": "適用できない手は std::invalid_argument"} */
    [[nodiscard]] std::vector<FinishScore> evaluate(const Position& position,
                                                    std::span<const Move> legal_moves) const override;

  private:
    FinishWeights weights_;
    const ProofProvider* proof_;
};

} /* namespace kadoka::finish_evaluator */
