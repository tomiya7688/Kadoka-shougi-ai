#pragma once

#include <cstdint>
#include <random>
#include <vector>

namespace kadoka::diffu_search {

/*
{ "責務": { "Schedule": "一様遷移の categorical 拡散（multinomial）の雑音 schedule" },
  "フィールド": { "alpha_bar_": "時刻 t で元のtokenを保つ累積確率。t=0 は1" } }
*/
class Schedule {
  public:
    /*
    { "責務": { "Schedule": "cosine schedule を作る" }, "処理": ["t=0..steps の累積保持確率を求める。末端はほぼ0"],
      "引数": { "steps": "学習の拡散時刻数 T（1以上）" }, "戻り値": [], "エラー": { "std::invalid_argument": "steps が1未満" } }
    */
    explicit Schedule(int steps);

    /*
    { "責務": { "steps": "拡散時刻数を返す" }, "処理": ["表の長さから求める"], "引数": {}, "戻り値": { "T": "時刻数" } }
    */
    [[nodiscard]] int steps() const noexcept {
        return static_cast<int>(alpha_bar_.size()) - 1;
    }

    /*
    { "責務": { "alpha_bar": "累積保持確率を返す" }, "処理": ["表を引く"], "引数": { "t": "時刻 0..T" }, "戻り値": { "value": "確率" } }
    */
    [[nodiscard]] double alpha_bar(int t) const {
        return alpha_bar_.at(static_cast<std::size_t>(t));
    }

    /*
    { "責務": { "corrupt": "順過程 q(x_t|x0)。1 tokenを時刻 t まで破損する" },
      "処理": ["確率 alpha_bar(t) で保ち、それ以外は範囲内で一様に選ぶ"],
      "引数": { "x0": "範囲内の番号", "size": "範囲の個数", "t": "時刻", "rng": "乱数" }, "戻り値": { "xt": "破損後の番号" } }
    */
    [[nodiscard]] int corrupt(int x0, int size, int t, std::mt19937_64& rng) const;

    /*
    { "責務": { "reverse": "逆過程 p(x_s|x_t) を、予測した x0 分布で周辺化して返す（s<t、時刻の間引きに対応）" },
      "処理": ["各 x0 候補の事後分布 q(x_s|x_t,x0) を求める", "x0 の確率で重み付けして足す"],
      "引数": { "xt": "現在の番号", "x0_probability": "x0 の予測分布", "t": "現在の時刻", "s": "次の時刻（0以上 t 未満）" },
      "戻り値": { "probability": "x_s の分布（合計1）" }, "エラー": { "std::invalid_argument": "時刻か番号が不正" } }
    */
    [[nodiscard]] std::vector<double> reverse(int xt, const std::vector<double>& x0_probability, int t, int s) const;

  private:
    std::vector<double> alpha_bar_;
};

/*
{ "責務": { "sample_index": "分布から番号を1つ引く" }, "処理": ["処理系に依存しない一様乱数で累積和を走査する"],
  "引数": { "probability": "合計1の分布", "rng": "乱数" }, "戻り値": { "index": "選んだ番号" } }
*/
[[nodiscard]] int sample_index(const std::vector<double>& probability, std::mt19937_64& rng);

/*
{ "責務": { "uniform01": "[0,1) の一様乱数を処理系非依存で作る" }, "処理": ["上位53bitを使う"],
  "引数": { "rng": "乱数" }, "戻り値": { "value": "一様乱数" } }
*/
[[nodiscard]] double uniform01(std::mt19937_64& rng);

} // namespace kadoka::diffu_search
