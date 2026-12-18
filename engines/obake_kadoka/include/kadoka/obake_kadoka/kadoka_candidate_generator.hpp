#pragma once

#include "kadoka/obake_kadoka/kadoka_config.hpp"
#include "kadoka/obake_kadoka/kadoka_perception.hpp"
#include "kadoka/obake_kadoka/kadoka_random.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <vector>

namespace kadoka::shogi::obake_kadoka {

/* {
  "責務": { "KadokaCandidate": "かどかが提案しうる1手と、それを選ぶ根拠になる知覚の特徴を保持する" },
  "フィールド": {
    "move": "提案する指し手（Core が合法かどうかは決めない）",
    "piece": "動かす駒、または打つ駒の種類",
    "drop": "打つ手なら true",
    "capture": "移動先に相手駒が見えたか（知覚上の取れる手）",
    "promote_attempt": "成りを付けた手か",
    "file_delta": "移動の筋の差（打つ時は0）",
    "forward_delta": "手番から見た段の差（前進が正、打つ時は0）",
    "distance": "移動距離（打つ時は0）",
    "mobility": "同じ駒の知覚上の到達マス数（打つ手は0）",
    "gives_check": "指すと相手玉に知覚上で届くか（王手の候補）",
    "exposes_king": "指した後に自分の玉が取られうると見えるか（知覚上の違法の目安）",
    "drop_mate": "歩打ちで相手玉を詰ませる打ち歩詰めか（KadokaEngine が Core の合法手判定で付ける）",
    "captured_value": "移動先に見えた相手駒の駒の価値（material_value。見えなければ 0）",
    "king_guards": "指した後、玉の隣に見える自分の駒の数（玉以外。玉が知覚上に無ければ 0）"
  },
  "補足": [ "同じ駒でも成り・不成は別候補になり、成りの条件の誤認を表す", "打ち歩詰め・連続王手は見ない" ]
} */
struct KadokaCandidate {
    Move move{};
    PieceType piece{PieceType::None};
    bool drop{false};
    bool capture{false};
    bool promote_attempt{false};
    int file_delta{0};
    int forward_delta{0};
    int distance{0};
    std::size_t mobility{0};
    bool gives_check{false};
    bool exposes_king{false};
    bool drop_mate{false};
    int captured_value{0};
    int king_guards{0};
};

/* {
  "責務": { "KadokaCandidateGenerator": "知覚した局面から候補手の一覧を作る。Core の合法手生成は使わない" },
  "処理": [
    "自分の駒ごとに知覚上の到達マスを求め、移動候補にする",
    "成れる駒は、敵陣に関係する時に成りを付けた候補を加え、成らない候補も残す",
    "持ち駒は空きマスに打つ候補を作る。行き所のない段と二歩だけは作らない",
    "王手の候補と玉の露出を、指した後の知覚で付ける（設定で切り替え）"
  ],
  "補足": [
    "候補の順序は盤面順と方向表の順で決まり、同じ入力なら同じ列になる",
    "候補数の上限は KadokaBrain が設定の candidate_limit で絞る"
  ]
} */
class KadokaCandidateGenerator {
  public:
    /* {
      "責務": { "generate": "知覚から候補手の列を作る" },
      "処理": [
        "自分の駒の到達マスを順に候補にする",
        "成りの候補を追加する",
        "持ち駒ごとに空きマスへの打つ候補を作る"
      ],
      "引数": {
        "perception": "知覚した局面",
        "rng": "遮蔽の見落としに使う乱数",
        "config": "見落とし確率を含む設定"
      },
      "戻り値": { "candidates": "候補手の列（順序は決定的）" },
      "副作用": { "rng": "遮蔽の見落としの抽選で乱数を消費する" }
    } */
    [[nodiscard]] std::vector<KadokaCandidate> generate(const KadokaPerception& perception, KadokaRandom& rng,
                                                        const KadokaConfig& config) const;
};

} // namespace kadoka::shogi::obake_kadoka
