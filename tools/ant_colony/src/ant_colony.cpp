#include "kadoka/ant_colony/ant_colony.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::ant_colony {

namespace {

constexpr double kPi = 3.14159265358979323846;
// フェロモン格子の 1 辺のセル数（暫定値、#324）
constexpr std::size_t kGridSize = 16;
// フェロモンを感じる左右の探りの角度（rad、暫定値、#324）
constexpr double kProbeAngle = 0.5;
// 同じ移動先の餌を並べる輪の半径（世界単位、暫定値、#324）
constexpr double kFoodRing = 0.03;
// 餌の座標を収める範囲（世界の端から離す、暫定値、#324）
constexpr double kFoodMin = 0.01;
constexpr double kFoodMax = 0.99;
// 巣の位置（世界の中央）
constexpr double kNestX = 0.5;
constexpr double kNestY = 0.5;

/*
{
  "責務": { "FieldSpec": "遺伝子の 1 項目について、名前・対象フィールド・範囲を保持する" },
  "フィールド": {
    "name": "key=value 形式の項目名",
    "member": "ColonyGenome 内の対象フィールドへのポインタ",
    "lo": "下限（含む）",
    "hi": "上限（含む）"
  }
}
*/
struct FieldSpec {
    const char* name;
    double ColonyGenome::*member;
    double lo;
    double hi;
};

/*
{
  "責務": { "field_specs": "遺伝子の全項目の定義表を返す。書き出し、読込、丸め、突然変異で同じ順序を使う" },
  "戻り値": { "specs": "項目順が固定された定義表" }
}
*/
const std::array<FieldSpec, 8>& field_specs() {
    static const std::array<FieldSpec, 8> specs{{
        {"speed", &ColonyGenome::speed, 0.001, 0.05},
        {"turn_rate", &ColonyGenome::turn_rate, 0.01, 1.0},
        {"sensing_radius", &ColonyGenome::sensing_radius, 0.05, 0.6},
        {"food_attraction", &ColonyGenome::food_attraction, 0.0, 1.0},
        {"pheromone_deposit", &ColonyGenome::pheromone_deposit, 0.0, 1.0},
        {"pheromone_evaporation", &ColonyGenome::pheromone_evaporation, 0.0, 1.0},
        {"pheromone_sensitivity", &ColonyGenome::pheromone_sensitivity, 0.0, 1.0},
        {"exploration", &ColonyGenome::exploration, 0.0, 1.5},
    }};
    return specs;
}

/*
{
  "責務": { "ColonyRng": "seed から決まる乱数列を、処理系に依らない式で [0,1) の実数にして返す" },
  "処理": ["std::mt19937_64 の上位 53 bit を 2^53 で割る（std::uniform_real_distribution は使わない）"],
  "フィールド": { "engine_": "乱数の状態。同じ seed なら同じ列を返す" }
}
*/
class ColonyRng {
  public:
    /*
    {
      "責務": { "ColonyRng": "seed を受けて乱数列を初期化する" },
      "引数": { "seed": "乱数の種" }
    }
    */
    explicit ColonyRng(std::uint64_t seed) : engine_(seed) {}

    /*
    {
      "責務": { "next_unit": "[0,1) の一様な実数を返す" },
      "戻り値": { "value": "0 以上 1 未満の実数" },
      "副作用": { "engine_": "乱数列を 1 つ進める" }
    }
    */
    [[nodiscard]] double next_unit() {
        return static_cast<double>(engine_() >> 11) * (1.0 / 9007199254740992.0);
    }

  private:
    std::mt19937_64 engine_;
};

/*
{
  "責務": { "wrap_angle": "角度を [-π, π] の範囲へ折り返す" },
  "引数": { "angle": "折り返す角度（rad）" },
  "戻り値": { "wrapped": "[-π, π] の角度" }
}
*/
double wrap_angle(double angle) {
    return std::remainder(angle, 2.0 * kPi);
}

/*
{
  "責務": { "angle_diff": "目標角から現在角へ向かう最短の差を返す" },
  "引数": {
    "target": "目標の角度（rad）",
    "current": "現在の角度（rad）"
  },
  "戻り値": { "diff": "[-π, π] の差分（rad）" }
}
*/
double angle_diff(double target, double current) {
    return wrap_angle(target - current);
}

/*
{
  "責務": { "Ant": "1 匹のアリの位置と向きを保持する" },
  "フィールド": {
    "x": "世界座標の x",
    "y": "世界座標の y",
    "heading": "向き（rad）"
  }
}
*/
struct Ant {
    double x{kNestX};
    double y{kNestY};
    double heading{0.0};
};

/*
{
  "責務": { "pheromone_cell": "世界座標をフェロモン格子の添字へ写す" },
  "処理": ["各軸をセル幅で割って切り捨て、範囲外は端のセルへ丸める"],
  "引数": {
    "x": "世界座標の x",
    "y": "世界座標の y"
  },
  "戻り値": { "index": "格子の添字（行優先）" }
}
*/
std::size_t pheromone_cell(double x, double y) {
    const auto to_cell = [](double value) {
        const auto cell = static_cast<long>(std::floor(value * static_cast<double>(kGridSize)));
        return static_cast<std::size_t>(std::clamp<long>(cell, 0L, static_cast<long>(kGridSize) - 1));
    };
    return to_cell(y) * kGridSize + to_cell(x);
}

/*
{
  "責務": { "reflect_at_walls": "アリを世界の内側へ戻し、壁に当たった向きを反射させる" },
  "処理": [
    "x が 0 未満・1 超なら境界で折り返し、向きを π - heading にする",
    "y が 0 未満・1 超なら境界で折り返し、向きを -heading にする"
  ],
  "引数": { "ant": "位置と向きを直すアリ" },
  "副作用": { "ant": "位置と向きを変える" }
}
*/
void reflect_at_walls(Ant& ant) {
    if (ant.x < 0.0) {
        ant.x = -ant.x;
        ant.heading = kPi - ant.heading;
    } else if (ant.x > 1.0) {
        ant.x = 2.0 - ant.x;
        ant.heading = kPi - ant.heading;
    }
    if (ant.y < 0.0) {
        ant.y = -ant.y;
        ant.heading = -ant.heading;
    } else if (ant.y > 1.0) {
        ant.y = 2.0 - ant.y;
        ant.heading = -ant.heading;
    }
    ant.x = std::clamp(ant.x, 0.0, 1.0);
    ant.y = std::clamp(ant.y, 0.0, 1.0);
    ant.heading = wrap_angle(ant.heading);
}

/*
{
  "責務": { "nearest_food": "位置から最も近い餌の添字と距離の二乗を返す" },
  "処理": ["全餌を走査し、距離の二乗が最小の餌を選ぶ（同点は添字の小さい方）"],
  "引数": {
    "sites": "餌の配置",
    "x": "位置の x",
    "y": "位置の y"
  },
  "戻り値": { "nearest": "最も近い餌の添字と距離の二乗。餌が無ければ空" }
}
*/
std::optional<std::pair<std::size_t, double>> nearest_food(const std::vector<FoodSite>& sites, double x, double y) {
    std::optional<std::pair<std::size_t, double>> best;
    for (std::size_t index = 0; index < sites.size(); ++index) {
        const double dx = sites[index].x - x;
        const double dy = sites[index].y - y;
        const double distance2 = dx * dx + dy * dy;
        if (!best || distance2 < best->second) {
            best = std::make_pair(index, distance2);
        }
    }
    return best;
}

/*
{
  "責務": { "step_ant": "1 匹のアリを 1 tick 動かす（感覚、旋回、移動、反射、フェロモン付与）" },
  "処理": [
    "感覚範囲内の最も近い餌があれば、その方向へ food_attraction の割合で向く",
    "餌が無く、左右の探りのどちらかが中央より濃ければ、その方向へ pheromone_sensitivity の割合で向く",
    "探索用のランダム旋回を加え、1 tick の最大旋回量で丸めて向きを変える",
    "speed だけ進み、壁で反射させ、通ったセルへフェロモンを置く"
  ],
  "引数": {
    "ant": "動かすアリ",
    "sites": "餌の配置",
    "pheromone": "フェロモン格子（行優先）",
    "genome": "巣の遺伝子",
    "rng": "乱数列"
  },
  "副作用": { "ant": "位置と向きを変える", "pheromone": "通ったセルの値を増やす", "rng": "乱数列を進める" }
}
*/
void step_ant(Ant& ant, const std::vector<FoodSite>& sites, std::vector<double>& pheromone, const ColonyGenome& genome,
              ColonyRng& rng) {
    double desired = 0.0;
    const auto food = nearest_food(sites, ant.x, ant.y);
    if (food && food->second <= genome.sensing_radius * genome.sensing_radius) {
        const FoodSite& site = sites[food->first];
        const double food_angle = std::atan2(site.y - ant.y, site.x - ant.x);
        desired = genome.food_attraction * angle_diff(food_angle, ant.heading);
    } else {
        // フェロモンの探り（左、中央、右）。餌が無いときだけ勾配へ向く
        const double probe_distance = genome.sensing_radius * 0.5;
        const std::array<double, 3> offsets{-kProbeAngle, 0.0, kProbeAngle};
        std::array<double, 3> values{};
        for (std::size_t index = 0; index < offsets.size(); ++index) {
            const double angle = ant.heading + offsets[index];
            const double px = std::clamp(ant.x + probe_distance * std::cos(angle), 0.0, 1.0);
            const double py = std::clamp(ant.y + probe_distance * std::sin(angle), 0.0, 1.0);
            values[index] = pheromone[pheromone_cell(px, py)];
        }
        const double center = values[1];
        if (values[0] > center || values[2] > center) {
            const double offset = values[0] >= values[2] ? offsets[0] : offsets[2];
            desired = genome.pheromone_sensitivity * offset;
        }
    }
    // 探索用のランダム旋回を加え、1 tick の最大旋回量で丸める
    const double noise = (rng.next_unit() * 2.0 - 1.0) * genome.exploration;
    const double turn = std::clamp(desired + noise, -genome.turn_rate, genome.turn_rate);
    ant.heading = wrap_angle(ant.heading + turn);
    ant.x += genome.speed * std::cos(ant.heading);
    ant.y += genome.speed * std::sin(ant.heading);
    reflect_at_walls(ant);
    double& cell = pheromone[pheromone_cell(ant.x, ant.y)];
    cell = std::min(1.0, cell + genome.pheromone_deposit);
}

/*
{
  "責務": { "count_ants": "最後の tick の各アリを最も近い餌へ 1 回だけ割り当て、count_radius 未満の餌の件数を数える" },
  "処理": [
    "各アリの最も近い餌を 1 つ選ぶ（同じアリを複数の餌に数えない）",
    "距離が count_radius 未満なら、その餌の件数を 1 増やす"
  ],
  "引数": {
    "ants": "アリの列",
    "sites": "餌の配置",
    "count_radius": "集まったとみなす半径"
  },
  "戻り値": { "counts": "餌ごとの件数。food_id 順" }
}
*/
std::vector<std::uint32_t> count_ants(const std::vector<Ant>& ants, const std::vector<FoodSite>& sites,
                                      double count_radius) {
    std::vector<std::uint32_t> counts(sites.size(), 0);
    for (const Ant& ant : ants) {
        const auto food = nearest_food(sites, ant.x, ant.y);
        if (food && std::sqrt(food->second) < count_radius) {
            counts[food->first] += 1;
        }
    }
    return counts;
}

/*
{
  "責務": { "validate_config": "探索設定の範囲を確かめる" },
  "引数": { "config": "確かめる設定" },
  "エラー": { "std::invalid_argument": "ant_count・ticks が 1 未満、count_radius が正でない、score_scale_cp が 1 未満" }
}
*/
void validate_config(const AntColonyConfig& config) {
    if (config.ant_count < 1) {
        throw std::invalid_argument("ant colony ant_count must be at least 1");
    }
    if (config.ticks < 1) {
        throw std::invalid_argument("ant colony ticks must be at least 1");
    }
    if (!(config.count_radius > 0.0)) {
        throw std::invalid_argument("ant colony count_radius must be positive");
    }
    if (config.score_scale_cp < 1) {
        throw std::invalid_argument("ant colony score_scale_cp must be at least 1");
    }
}

/*
{
  "責務": { "elapsed_over": "開始から時間上限を超えたかを判定する" },
  "引数": {
    "start": "開始時刻",
    "limit": "時間上限。空なら上限なし"
  },
  "戻り値": { "over": "上限があり、経過が上限以上なら true" }
}
*/
bool elapsed_over(std::chrono::steady_clock::time_point start, const std::optional<std::chrono::milliseconds>& limit) {
    if (!limit) {
        return false;
    }
    return std::chrono::steady_clock::now() - start >= *limit;
}

/*
{
  "責務": { "fnv1a64": "文字列から 64bit の FNV-1a hash を作る" },
  "引数": { "text": "hash の元になる文字列" },
  "戻り値": { "hash": "64bit の hash 値" }
}
*/
std::uint64_t fnv1a64(const std::string& text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char byte : text) {
        hash ^= static_cast<std::uint64_t>(byte);
        hash *= 1099511628211ULL;
    }
    return hash;
}

} // namespace

/*
{
  "責務": { "clamp_genome": "遺伝子の各数値を仕様の範囲へ丸める" },
  "引数": { "genome": "丸める前の遺伝子" },
  "戻り値": { "clamped": "範囲内に収まった遺伝子" }
}
*/
ColonyGenome clamp_genome(const ColonyGenome& genome) {
    ColonyGenome clamped = genome;
    for (const FieldSpec& spec : field_specs()) {
        clamped.*(spec.member) = std::clamp(genome.*(spec.member), spec.lo, spec.hi);
    }
    return clamped;
}

/*
{
  "責務": { "serialize_genome": "遺伝子を 1 行 1 項目の key=value 形式の文字列にする" },
  "引数": { "genome": "書き出す遺伝子" },
  "戻り値": { "text": "項目順が固定された文字列。数値は 17 桁で書き、往復で同じ値に戻る" }
}
*/
std::string serialize_genome(const ColonyGenome& genome) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(17);
    for (const FieldSpec& spec : field_specs()) {
        out << spec.name << '=' << genome.*(spec.member) << '\n';
    }
    return out.str();
}

/*
{
  "責務": { "parse_genome": "serialize_genome の形式を読み、範囲内に丸めた遺伝子を作る" },
  "処理": [
    "空行を読み飛ばし、key=value を分ける",
    "未知の項目、重複、数値として読めない値、欠けた項目は拒否する",
    "読み終えたら clamp_genome で範囲へ丸める"
  ],
  "引数": { "text": "key=value の行の並び。全項目が必要" },
  "戻り値": { "genome": "範囲内に丸めた遺伝子" },
  "エラー": { "std::invalid_argument": "未知の項目、重複、欠けた項目、数値として読めない値がある" }
}
*/
ColonyGenome parse_genome(const std::string& text) {
    ColonyGenome genome{};
    std::array<bool, 8> seen{};
    const auto& specs = field_specs();
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.empty()) {
            continue;
        }
        const std::size_t equal = line.find('=');
        if (equal == std::string::npos) {
            throw std::invalid_argument("ant colony genome line must be key=value");
        }
        const std::string key = line.substr(0, equal);
        const std::string value = line.substr(equal + 1);
        std::size_t index = 0;
        while (index < specs.size() && key != specs[index].name) {
            ++index;
        }
        if (index == specs.size()) {
            throw std::invalid_argument("ant colony genome has an unknown key: " + key);
        }
        if (seen[index]) {
            throw std::invalid_argument("ant colony genome has a duplicate key: " + key);
        }
        seen[index] = true;
        std::istringstream number(value);
        number.imbue(std::locale::classic());
        double parsed = 0.0;
        number >> parsed;
        // 読取の成否を先に確かめ、そのあと残りが無いことを確かめる（末尾の空白も拒否する）
        const bool read_ok = !number.fail();
        const bool consumed = number.eof() || number.peek() == std::istringstream::traits_type::eof();
        if (!read_ok || !consumed || !std::isfinite(parsed)) {
            throw std::invalid_argument("ant colony genome value is not a number: " + key);
        }
        genome.*(specs[index].member) = parsed;
    }
    for (const bool present : seen) {
        if (!present) {
            throw std::invalid_argument("ant colony genome is missing a key");
        }
    }
    return clamp_genome(genome);
}

/*
{
  "責務": { "genome_hash": "遺伝子の正規化された文字列から 64bit の FNV-1a hash を 16 進 16 桁で作る" },
  "引数": { "genome": "hash を作る遺伝子" },
  "戻り値": { "hash": "16 進 16 桁の文字列" }
}
*/
std::string genome_hash(const ColonyGenome& genome) {
    std::ostringstream out;
    out << std::hex << std::setw(16) << std::setfill('0') << fnv1a64(serialize_genome(clamp_genome(genome)));
    return out.str();
}

/*
{
  "責務": { "layout_foods": "合法手の列を餌の配置へ写す（food_id と手は 1 対 1）" },
  "処理": [
    "合法手の列挙順に food_id を振る",
    "移動先の升の中心を基準に、同じ移動先の n 番目の手を半径 0.03 の輪に並べる（0 番目は中心）",
    "座標は [0.01, 0.99] の範囲へ丸める"
  ],
  "引数": { "moves": "Core が列挙した合法手の列" },
  "戻り値": { "sites": "food_id 順の餌の配置" },
  "補足": ["手の良し悪しは符号化しない。移動先の位置だけを使う（Issue #324 の原則）"]
}
*/
std::vector<FoodSite> layout_foods(const std::vector<Move>& moves) {
    std::vector<FoodSite> sites;
    sites.reserve(moves.size());
    // 同じ移動先の手が何個目かを数える（升の添字は rank・file の 0 始まり）
    std::array<std::size_t, 81> slots{};
    for (std::size_t index = 0; index < moves.size(); ++index) {
        const Move& move = moves[index];
        const std::size_t cell = static_cast<std::size_t>((move.to.rank - 1) * 9 + (move.to.file - 1));
        const std::size_t slot = slots[cell]++;
        double offset_x = 0.0;
        double offset_y = 0.0;
        if (slot > 0) {
            const std::size_t ring = (slot - 1) / 6 + 1;
            const double radius = kFoodRing * static_cast<double>(ring);
            const double angle = 2.0 * kPi * static_cast<double>((slot - 1) % 6) / 6.0;
            offset_x = radius * std::cos(angle);
            offset_y = radius * std::sin(angle);
        }
        FoodSite site;
        site.food_id = index;
        site.move = move;
        site.x = std::clamp((static_cast<double>(move.to.file) - 0.5) / 9.0 + offset_x, kFoodMin, kFoodMax);
        site.y = std::clamp((static_cast<double>(move.to.rank) - 0.5) / 9.0 + offset_y, kFoodMin, kFoodMax);
        sites.push_back(site);
    }
    return sites;
}

/*
{
  "責務": { "select_food": "餌ごとの集計から最も多くのアリが集まった餌の food_id を選ぶ" },
  "処理": ["最大の件数を持つ最初の添字を返す（同点は添字が小さい方）"],
  "引数": { "food_counts": "餌ごとのアリ数。food_id 順" },
  "戻り値": { "food_id": "選ばれた餌の番号。空なら 0" }
}
*/
std::size_t select_food(const std::vector<std::uint32_t>& food_counts) {
    std::size_t best = 0;
    for (std::size_t index = 1; index < food_counts.size(); ++index) {
        if (food_counts[index] > food_counts[best]) {
            best = index;
        }
    }
    return best;
}

/*
{
  "責務": { "run_ant_colony": "合法手を餌に写し、物理世界で固定 tick だけアリを動かし、最も多く集まった餌の手を選ぶ探索本体" },
  "処理": [
    "根が終端、または合法手が無ければ指さずに理由を返す",
    "合法手が 1 つなら物理を動かさずに返す",
    "アリを巣から seed に基づく向きで出し、各 tick で step_ant を全アリへ行う",
    "各 tick の前に中断旗と時間上限を確かめ、立っていれば完了した最後の tick の集計で止める",
    "最後に count_ants で餌ごとの件数を数え、select_food で選ぶ",
    "tick が 0 回なら全件数 0 となり、先頭の手を返す"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "time_limit は時間上限、node_limit は最大 tick 数（無ければ config.ticks）。depth_limit は使わない",
    "config": "予算、個体数、遺伝子、乱数の設定",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "探索結果、餌ごとの件数、停止理由" },
  "副作用": { "なし": "局面は変更しない。乱数と物理状態は呼び出しごとに seed から作り直す" },
  "エラー": { "std::invalid_argument": "config の ant_count・ticks が 1 未満、count_radius が正でない、score_scale_cp が 1 未満" },
  "補足": ["浮動小数の計算は同じ実行環境では再現するが、別の数学ライブラリ間の完全一致は保証しない"]
}
*/
AntColonyOutcome run_ant_colony(const Position& position, const SearchLimits& limits, const AntColonyConfig& config,
                                const std::atomic<bool>& cancel) {
    validate_config(config);
    const ColonyGenome genome = clamp_genome(config.genome);
    AntColonyOutcome outcome;
    const auto started = std::chrono::steady_clock::now();

    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        outcome.stop = "terminal";
        outcome.result.info = "pure_ant_colony stop=terminal";
        return outcome;
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        outcome.stop = "no_legal_moves";
        outcome.result.info = "pure_ant_colony stop=no_legal_moves";
        return outcome;
    }
    const std::vector<FoodSite> sites = layout_foods(moves);
    outcome.food_counts.assign(sites.size(), 0);
    outcome.result.best_move = moves[0];
    if (moves.size() == 1) {
        outcome.stop = "single_move";
        outcome.result.info = "pure_ant_colony stop=single_move";
        return outcome;
    }

    ColonyRng rng(config.seed);
    std::vector<Ant> ants(config.ant_count);
    for (Ant& ant : ants) {
        ant.heading = wrap_angle(rng.next_unit() * 2.0 * kPi - kPi);
    }
    std::vector<double> pheromone(kGridSize * kGridSize, 0.0);
    const std::uint64_t budget = limits.node_limit.value_or(config.ticks);
    std::string stop = "node_limit";
    std::uint32_t ticks_run = 0;
    while (ticks_run < budget) {
        if (cancel.load(std::memory_order_relaxed)) {
            stop = "cancel";
            break;
        }
        if (elapsed_over(started, limits.time_limit)) {
            stop = "time_limit";
            break;
        }
        for (Ant& ant : ants) {
            step_ant(ant, sites, pheromone, genome, rng);
        }
        for (double& value : pheromone) {
            value *= 1.0 - genome.pheromone_evaporation;
        }
        ++ticks_run;
    }

    outcome.food_counts = count_ants(ants, sites, config.count_radius);
    const std::size_t selected = select_food(outcome.food_counts);
    const std::uint32_t selected_count = outcome.food_counts[selected];
    const double share = static_cast<double>(selected_count) / static_cast<double>(config.ant_count);
    outcome.result.best_move = sites[selected].move;
    outcome.result.score_cp =
        static_cast<std::int32_t>(std::lround(share * static_cast<double>(config.score_scale_cp)));
    outcome.result.nodes = ticks_run;
    outcome.result.depth = 0;
    outcome.ticks_run = ticks_run;
    outcome.stop = stop;
    outcome.result.info = "pure_ant_colony stop=" + stop + " ticks=" + std::to_string(ticks_run) +
                          " ants=" + std::to_string(config.ant_count) + " arms=" + std::to_string(sites.size()) +
                          " selected_count=" + std::to_string(selected_count) + " seed=" + std::to_string(config.seed);
    return outcome;
}

/*
{
  "責務": { "measure_seed_robustness": "同じ局面と設定で seed だけを変えて探索し、選択の一致度と件数の散らばりを求める" },
  "処理": [
    "seeds の各 seed で config.seed を差し替えて run_ant_colony を 1 回ずつ実行する",
    "各 seed の選択は select_food で決め、選ばれた餌のアリ数を記録する",
    "最も多く選ばれた餌を majority_food_id とし、同数なら food_id の小さい方を採る",
    "件数の平均と母分散を求める"
  ],
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限（run_ant_colony と同じ）",
    "config": "予算・個体数・遺伝子の設定。config.seed は使わず seeds で置き換える",
    "seeds": "実行する乱数の種の並び",
    "cancel": "中断旗。立っている間の各実行は途中で止まる"
  },
  "戻り値": { "robustness": "一致度と件数の散らばり" },
  "副作用": { "なし": "局面と config は変更しない" },
  "エラー": { "std::invalid_argument": "seeds が空、または config の値が範囲外" },
  "補足": ["合法手が 1 つ・終端などで餌の件数が無い場合は、選択の food_id は 0、件数は 0 として扱う"]
}
*/
SeedRobustness measure_seed_robustness(const Position& position, const SearchLimits& limits,
                                       const AntColonyConfig& config, const std::vector<std::uint64_t>& seeds,
                                       const std::atomic<bool>& cancel) {
    if (seeds.empty()) {
        throw std::invalid_argument("ant colony seed robustness needs at least one seed");
    }
    validate_config(config);

    // 各 seed の選択と勝ち餌の件数を集める
    std::vector<std::size_t> chosen;
    std::vector<double> winning_counts;
    chosen.reserve(seeds.size());
    winning_counts.reserve(seeds.size());
    for (const std::uint64_t seed : seeds) {
        AntColonyConfig per_seed = config;
        per_seed.seed = seed;
        const AntColonyOutcome outcome = run_ant_colony(position, limits, per_seed, cancel);
        const std::size_t food_id = select_food(outcome.food_counts);
        const double count =
            food_id < outcome.food_counts.size() ? static_cast<double>(outcome.food_counts[food_id]) : 0.0;
        chosen.push_back(food_id);
        winning_counts.push_back(count);
    }

    // 最も多く選ばれた餌を求める（同数は food_id の小さい方）
    std::vector<std::size_t> tally;
    for (const std::size_t food_id : chosen) {
        if (tally.size() <= food_id) {
            tally.resize(food_id + 1, 0);
        }
        ++tally[food_id];
    }
    SeedRobustness robustness;
    robustness.seed_count = seeds.size();
    for (std::size_t food_id = 0; food_id < tally.size(); ++food_id) {
        if (tally[food_id] > robustness.majority_count) {
            robustness.majority_count = tally[food_id];
            robustness.majority_food_id = food_id;
        }
    }
    robustness.agreement = static_cast<double>(robustness.majority_count) / static_cast<double>(seeds.size());

    // 勝ち餌の件数の平均と母分散
    double sum = 0.0;
    for (const double count : winning_counts) {
        sum += count;
    }
    const double mean = sum / static_cast<double>(winning_counts.size());
    double squared = 0.0;
    for (const double count : winning_counts) {
        squared += (count - mean) * (count - mean);
    }
    robustness.winning_count_mean = mean;
    robustness.winning_count_variance = squared / static_cast<double>(winning_counts.size());
    return robustness;
}

/*
{
  "責務": { "AntColonyEngine": "設定を受けて Engine を作る" },
  "引数": { "config": "個体の設定" },
  "エラー": { "std::invalid_argument": "config の値が範囲外" }
}
*/
AntColonyEngine::AntColonyEngine(AntColonyConfig config) : config_(config) {
    validate_config(config_);
}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_ant_colony" }
}
*/
std::string AntColonyEngine::name() const {
    return "pure_ant_colony";
}

/*
{
  "責務": { "search": "局面と上限から探索し、結果を返す" },
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限"
  },
  "戻り値": { "result": "探索結果。info に停止理由を書く" }
}
*/
SearchResult AntColonyEngine::search(const Position& position, const SearchLimits& limits) {
    return run_ant_colony(position, limits, config_, cancel_).result;
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
}
*/
void AntColonyEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void AntColonyEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool AntColonyEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "reproduce_child": "2 つの親の遺伝子を交叉と突然変異で組み合わせ、次世代の記録を作る（明示的な世代交代の 1 回分）" },
  "処理": [
    "各項目を seed 付きで親 a か親 b のどちらかから取る（交叉）",
    "各項目に一様な乱数で strength 倍の範囲の変化を加える（突然変異）",
    "clamp_genome で範囲へ丸め、hash を付けて記録する"
  ],
  "引数": {
    "parent_a": "親 a の記録",
    "parent_b": "親 b の記録",
    "generation": "子の世代番号",
    "seed": "交叉と突然変異の乱数の種",
    "strength": "突然変異の幅（範囲幅に対する割合、0 以上 1 以下）"
  },
  "戻り値": { "child": "子の記録" },
  "エラー": { "std::invalid_argument": "strength が [0,1] の外" }
}
*/
ColonySnapshot reproduce_child(const ColonySnapshot& parent_a, const ColonySnapshot& parent_b, unsigned generation,
                               std::uint64_t seed, double strength) {
    if (!(strength >= 0.0 && strength <= 1.0)) {
        throw std::invalid_argument("ant colony mutation strength must be in [0, 1]");
    }
    ColonyRng rng(seed);
    ColonyGenome child{};
    for (const FieldSpec& spec : field_specs()) {
        const double from_a = parent_a.genome.*(spec.member);
        const double from_b = parent_b.genome.*(spec.member);
        const double base = rng.next_unit() < 0.5 ? from_a : from_b;
        const double shift = (rng.next_unit() * 2.0 - 1.0) * strength * (spec.hi - spec.lo);
        child.*(spec.member) = base + shift;
    }
    ColonySnapshot snapshot;
    snapshot.generation = generation;
    snapshot.parent_hashes = {genome_hash(parent_a.genome), genome_hash(parent_b.genome)};
    snapshot.genome = clamp_genome(child);
    snapshot.genome_hash = genome_hash(snapshot.genome);
    return snapshot;
}

} // namespace kadoka::shogi::ant_colony
