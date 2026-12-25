#pragma once

/* {"責務": "Deep CFR の方策取り出しに使う regret matching を提供する。advantage の正の部分を合法手の上で正規化する", "依存": ["標準ライブラリのみ"]} */

#include <span>
#include <vector>

namespace kadoka::deep_cfr {

/* {"責務": "regret_matching: 行動ごとの advantage（後悔の近似値）から混合戦略を作る", "処理": ["advantages と legal の長さが一致するかを確かめる", "合法な行動の advantage の正の部分を取り、その総和を求める", "総和が正なら正の部分を総和で割り、総和が0なら合法な行動へ一様に割り振る", "非合法な行動の確率は0にする"], "引数": {"advantages": "行動ごとの advantage（有限値であること）", "legal": "行動ごとの合法性。trueの行動だけが確率を持つ"}, "戻り値": {"strategy": "行動ごとの確率。合計は1、非合法の行動は0"}, "エラー": {"invalid_argument": "長さが一致しない、合法な行動が1つも無い、advantage が有限値でない"}, "補足": ["advantage が全て0以下の時は一様な混合戦略を返す。CFR の標準的な既定値"]} */
std::vector<double> regret_matching(std::span<const double> advantages, const std::vector<bool>& legal);

}
