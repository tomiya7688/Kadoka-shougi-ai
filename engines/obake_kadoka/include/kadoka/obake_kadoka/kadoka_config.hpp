#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::obake_kadoka {

// Kadoka の既定の版。provenance と trace に記録して、版の違う結果を区別する（#216）。
inline constexpr const char* kKadokaVersion = "obake-kadoka-v1";

/* {
  "責務": { "KadokaConfig": "かどかの振る舞いを決める設定値をまとめる。同じ設定と同じseedなら同じ提案列になる" },
  "フィールド": {
    "seed": "乱数の種。対局開始時にこの値から乱数列を作り直す",
    "distraction_enabled": "無駄な推論（みかん等）を発生させるか",
    "distraction_rate_per_10000": "1手あたりに無駄な推論が起きる確率（1万分率）",
    "distraction_candidate_cut": "無駄な推論が起きた手番で検討候補数を減らす量",
    "distraction_exploration_cost": "無駄な推論が起きた手番で探索予算から引く量",
    "presentation_enabled": "台詞と画像の表示を出すか。意思決定には影響しない",
    "episode_memory_enabled": "一局限定の経験記憶を候補順位へ反映するか",
    "occlusion_miss_per_10000": "遮蔽駒を見落とす確率（1万分率）。見落とすと遮蔽の先まで動けると誤認する",
    "exploration_per_10000": "既知の失敗傾向の減点を無視して試す確率（1万分率）",
    "exploration_budget": "1手で探索予算として減点を無視できる候補数の上限",
    "candidate_limit": "1手で評価に進める候補数の上限（基礎評価の上位から選ぶ）",
    "mobility_many_threshold": "知覚上の到達マス数がこの値以上なら「これ沢山動く」を立てる",
    "capture_weight": "取れそうに見える候補へ与える加点",
    "mobility_weight": "知覚上の到達マス数1つあたりの加点（上限は20マス）",
    "memory_weight": "一局限定の経験の好み（-100〜100）を候補点へ換算する係数",
    "noise_amplitude": "候補ごとに加える乱数の振れ幅（0以上の整数で、0〜この値を一様に加える）",
    "check_awareness_enabled": "王手の候補と玉の露出を見るか（false なら見ずに提案する）",
    "check_bonus": "指すと相手玉に届く候補へ与える加点（王手の好み）",
    "king_exposure_penalty": "指した後に自玉が取られうると見える候補への減点（知覚上の違法の目安）",
    "material_weight": "取れる相手駒の駒の価値（material_value）1 点あたりの加点。駒損の知覚の係数（#495 の駒損の考え方に合わせた、かどか自身の知覚による値）",
    "king_guard_weight": "指した後に、玉の隣の自分の駒 1 枚あたりの加点（玉の安全度の知覚の係数。#495 の玉の安全度の考え方に合わせた値）",
    "uchifuzume_penalty": "打ち歩詰めの候補への減点（違法手になるため。Core の合法手判定で見つけたものだけ）"
  },
  "補足": [
    "すべての確率と係数は整数で持ち、浮動小数の丸め差で提案列が変わらないようにする",
    "既定値は仕様書の初期値。精度を上げる方向を既定にする（安全側の既定にしない）"
  ]
} */
struct KadokaConfig {
    std::uint64_t seed{1};
    bool distraction_enabled{true};
    std::uint32_t distraction_rate_per_10000{1000};
    std::uint32_t distraction_candidate_cut{8};
    std::uint32_t distraction_exploration_cost{1};
    bool presentation_enabled{false};
    bool episode_memory_enabled{true};
    std::uint32_t occlusion_miss_per_10000{1500};
    std::uint32_t exploration_per_10000{1000};
    std::uint32_t exploration_budget{2};
    std::uint32_t candidate_limit{48};
    std::uint32_t mobility_many_threshold{6};
    std::int32_t capture_weight{100};
    std::int32_t mobility_weight{4};
    std::int32_t memory_weight{60};
    std::int32_t noise_amplitude{20};
    bool check_awareness_enabled{true};
    std::int32_t check_bonus{60};
    std::int32_t king_exposure_penalty{1000};
    std::int32_t uchifuzume_penalty{1000};
    std::int32_t material_weight{30};
    std::int32_t king_guard_weight{30};
};

/* {
  "責務": { "validate_kadoka_config": "設定値が範囲内かを検査し、範囲外なら例外を投げる" },
  "処理": [
    "確率の項目が10000以下かを見る",
    "candidate_limit が1以上かを見る",
    "係数と振れ幅が0以上かを見る"
  ],
  "引数": { "config": "検査する設定" },
  "戻り値": { "void": "範囲内なら何も返さない" },
  "エラー": { "std::invalid_argument": "確率が10000を超える、candidate_limit が0、係数が負のいずれか" },
  "補足": [ "KadokaEngine の構築時に呼ばれる" ]
} */
void validate_kadoka_config(const KadokaConfig& config);

/* {
  "責務": { "kadoka_provenance_entries": "データセットの provenance へ書く Kadoka の版と設定の組を作る" },
  "処理": [
    "版名を先頭に置く",
    "seed と各フラグ・係数を key=value の組にする",
    "項目の順序は固定する"
  ],
  "引数": { "config": "記録する設定" },
  "戻り値": { "entries": "(キー, 値) の列。Dataset Registry への接続は #13 #14 の担当" },
  "補足": [ "値は文字列で返す。数値の書式は10進のみ" ]
} */
std::vector<std::pair<std::string, std::string>> kadoka_provenance_entries(const KadokaConfig& config);

} // namespace kadoka::shogi::obake_kadoka
