#include "kadoka/tree_training/tree_training_base.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace kadoka::shogi::tree_training {

namespace {

// 責務: チェックポイントの先頭行。形式を変えるときは版番号を上げる。
constexpr std::string_view kCheckpointHeader = "kadoka-tree-training-checkpoint 1";

/*
{
  "責務": [
    "ledger_key: game_id と dataset_id の組を一意な索引キーに変換する"
  ],
  "処理": [
    "1: game_id の長さを前置して連結し、区切りの曖昧さをなくす"
  ],
  "引数": [
    "game_id: 対局の識別子 dataset_id: データセットの識別子"
  ],
  "戻り値": [
    "1: 索引キー"
  ]
}
*/
std::string ledger_key(std::string_view game_id, std::string_view dataset_id) {
    std::string key = std::to_string(game_id.size());
    key += ':';
    key += game_id;
    key += dataset_id;
    return key;
}

/*
{
  "責務": [
    "validate_game: 対局記録の識別子・出所・訪問列を検証する"
  ],
  "処理": [
    "1: 識別子が空でないことを確認する",
    "2: 出所が定義済みの値であることを確認する",
    "3: 訪問列が空でなく、辺が重複せず、評価値が有限で -1 以上 1 以下であることを確認する"
  ],
  "引数": [
    "game: 検証する対局記録"
  ],
  "戻り値": [],
  "エラー": [
    "条件を満たさない場合は std::invalid_argument を送出する"
  ]
}
*/
void validate_game(const GameRecord& game) {
    if (game.game_id.empty()) {
        throw std::invalid_argument("game_id must not be empty");
    }
    if (game.dataset_id.empty()) {
        throw std::invalid_argument("dataset_id must not be empty");
    }
    if (static_cast<std::size_t>(game.source) >= tree::kTreeSourceCount) {
        throw std::invalid_argument("unknown tree source");
    }
    if (game.visits.empty()) {
        throw std::invalid_argument("game visits must not be empty");
    }
    std::unordered_set<std::string> seen_edges;
    for (const EdgeVisit& visit : game.visits) {
        if (visit.edge_id.empty()) {
            throw std::invalid_argument("edge_id must not be empty");
        }
        if (!seen_edges.insert(visit.edge_id).second) {
            throw std::invalid_argument("game visits must not repeat an edge");
        }
        if (!std::isfinite(visit.value) || visit.value < -1.0 || visit.value > 1.0) {
            throw std::invalid_argument("value must be finite and in [-1, 1]");
        }
    }
}

/*
{
  "責務": [
    "add_visit: 辺の統計に1回の訪問を加算する"
  ],
  "処理": [
    "1: 訪問回数と結果の件数を1増やす",
    "2: 平均評価値を増分で更新する",
    "3: 出所別の統計へ同じ訪問を加算する"
  ],
  "引数": [
    "edge: 更新する辺 visit: 加算する訪問 source: 統計の出所"
  ],
  "戻り値": []
}
*/
void add_visit(tree::PureTreeEdge& edge, const EdgeVisit& visit, tree::TreeSource source) {
    const double previous_visits = static_cast<double>(edge.visits);
    edge.visits += 1;
    edge.mean_value = (edge.mean_value * previous_visits + visit.value) / static_cast<double>(edge.visits);
    switch (visit.outcome) {
    case Outcome::win:
        edge.wins += 1;
        break;
    case Outcome::loss:
        edge.losses += 1;
        break;
    case Outcome::draw:
        edge.draws += 1;
        break;
    }

    tree::SourceStats& stats = edge.source_stats[static_cast<std::size_t>(source)];
    stats.visits += 1;
    stats.value_sum += visit.value;
    if (visit.outcome == Outcome::win) {
        stats.wins += 1;
    } else if (visit.outcome == Outcome::loss) {
        stats.losses += 1;
    }
}

/*
{
  "責務": [
    "parse_size: 10進数の文字列を非負の整数へ変換する"
  ],
  "処理": [
    "1: 空でなく数字だけからなることを確認する",
    "2: 変換し、途中で止まっていないことを確認する"
  ],
  "引数": [
    "text: 変換する文字列"
  ],
  "戻り値": [
    "1: 変換した値"
  ],
  "エラー": [
    "数字以外を含む、空、または範囲外なら std::invalid_argument を送出する"
  ]
}
*/
std::size_t parse_size(std::string_view text) {
    std::size_t value = 0;
    const char* first = text.data();
    const char* last = text.data() + text.size();
    const auto result = std::from_chars(first, last, value);
    if (text.empty() || result.ec != std::errc{} || result.ptr != last) {
        throw std::invalid_argument("checkpoint contains an invalid number");
    }
    return value;
}

/*
{
  "責務": [
    "read_line: 改行までの1行を読む"
  ],
  "処理": [
    "1: 改行まで読み、改行を取り除く",
    "2: 読めなければ例外を送出する"
  ],
  "引数": [
    "input: 読み込み元"
  ],
  "戻り値": [
    "1: 改行を除いた行"
  ],
  "エラー": [
    "行が読めない（ストリームの終端）なら std::invalid_argument を送出する"
  ]
}
*/
std::string read_line(std::istream& input) {
    std::string line;
    if (!std::getline(input, line)) {
        throw std::invalid_argument("checkpoint ended unexpectedly");
    }
    return line;
}

} // namespace

/*
{
  "責務": [
    "TreeTrainingBase::TreeTrainingBase: 既存の Pure Tree を学習対象として受け取る"
  ],
  "処理": [
    "1: 木を検証する",
    "2: 適用済みの索引を空で開始する"
  ],
  "引数": [
    "tree: 学習対象の Pure Tree（空木も可）"
  ],
  "戻り値": [],
  "エラー": [
    "木が不正なら std::invalid_argument を送出する"
  ]
}
*/
TreeTrainingBase::TreeTrainingBase(tree::PureTree tree) : tree_(std::move(tree)) {
    tree::validate_pure_tree(tree_);
}

/*
{
  "責務": [
    "TreeTrainingBase::apply: 1局分の訪問を辺統計へ出所別に加算する"
  ],
  "処理": [
    "1: 識別子・出所・訪問列を検証する",
    "2: 同じ game_id と dataset_id の組が適用済みなら duplicate を返す",
    "3: 各訪問の辺を探し、訪問回数・勝敗分・平均評価値・出所別統計を加算した新しい木を組み立てる",
    "4: 新しい木を検証し、成功した場合だけ木と索引を差し替える"
  ],
  "引数": [
    "game: 適用する1局分の記録"
  ],
  "戻り値": [
    "ApplyStatus: 加算した場合は applied、二重適用の場合は duplicate"
  ],
  "副作用": [
    "成功時のみ木と適用済み索引が変わる"
  ],
  "エラー": [
    "識別子が空、出所が不正、訪問列が空または辺が重複、評価値が範囲外、未知の辺の場合は std::invalid_argument を送出し、状態は変えない"
  ]
}
*/
ApplyStatus TreeTrainingBase::apply(const GameRecord& game) {
    validate_game(game);
    const std::string key = ledger_key(game.game_id, game.dataset_id);
    if (ledger_.count(key) != 0) {
        return ApplyStatus::duplicate;
    }

    std::unordered_map<std::string, const EdgeVisit*> visits_by_edge;
    for (const EdgeVisit& visit : game.visits) {
        visits_by_edge.emplace(visit.edge_id, &visit);
    }

    tree::PureTree next = tree::PureTree::empty();
    for (const tree::PureTreeNode& node : tree_.nodes()) {
        next.add_node(node);
    }
    if (tree_.root_node_id().has_value()) {
        next.set_root(*tree_.root_node_id());
    }

    std::size_t matched = 0;
    for (tree::PureTreeEdge edge : tree_.edges()) {
        const auto found = visits_by_edge.find(edge.id);
        if (found != visits_by_edge.end()) {
            add_visit(edge, *found->second, game.source);
            ++matched;
        }
        next.add_edge(std::move(edge));
    }
    if (matched != visits_by_edge.size()) {
        throw std::invalid_argument("game visit references an unknown edge");
    }

    tree::validate_pure_tree(next);
    tree_ = std::move(next);
    ledger_.emplace(key, LedgerEntry{game.game_id, game.dataset_id});
    return ApplyStatus::applied;
}

/*
{
  "責務": [
    "TreeTrainingBase::contains: 指定の game_id と dataset_id の組が適用済みかを返す"
  ],
  "処理": [
    "1: 組の索引キーを作る",
    "2: 索引に存在するかを返す"
  ],
  "引数": [
    "game_id: 対局の識別子 dataset_id: データセットの識別子"
  ],
  "戻り値": [
    "1: 適用済みなら true"
  ]
}
*/
bool TreeTrainingBase::contains(std::string_view game_id, std::string_view dataset_id) const {
    return ledger_.count(ledger_key(game_id, dataset_id)) != 0;
}

/*
{
  "責務": [
    "make_edge_view: 辺の出所別統計へ出所の重みを掛けて合算した view を作る"
  ],
  "処理": [
    "1: 重みが0以上の有限値であることを検証する",
    "2: 出所ごとの訪問数と評価値の合計に重みを掛けて足す",
    "3: 重み付き訪問数が正なら平均を計算する"
  ],
  "引数": [
    "edge: 参照する辺 weights: 出所別の重み"
  ],
  "戻り値": [
    "1: 重み付き view"
  ],
  "エラー": [
    "重みが負または非有限なら std::invalid_argument を送出する"
  ]
}
*/
EdgeView make_edge_view(const tree::PureTreeEdge& edge, const SourceWeights& weights) {
    for (const double weight : weights.weights) {
        if (!std::isfinite(weight) || weight < 0.0) {
            throw std::invalid_argument("source weight must be finite and non-negative");
        }
    }
    EdgeView view{};
    for (std::size_t index = 0; index < tree::kTreeSourceCount; ++index) {
        const tree::SourceStats& stats = edge.source_stats[index];
        view.weighted_visits += weights.weights[index] * static_cast<double>(stats.visits);
        view.weighted_value_sum += weights.weights[index] * stats.value_sum;
    }
    if (view.weighted_visits > 0.0) {
        view.mean_value = view.weighted_value_sum / view.weighted_visits;
    }
    return view;
}

/*
{
  "責務": [
    "TreeTrainingBase::write_checkpoint: 現在の木と適用済みの索引をテキストとして出力ストリームへ書く"
  ],
  "処理": [
    "1: ヘッダ行と適用済みの件数を書く",
    "2: 索引を game_id と dataset_id の順に、識別子を長さ付きで書く（索引キー順で決定的）",
    "3: tree 行の後に Pure Tree の形式で木を書く（木は最後に置く）"
  ],
  "引数": [
    "output: 書き込み先"
  ],
  "戻り値": [],
  "副作用": [
    "出力ストリームへ書き込む。木と索引は変えない"
  ],
  "エラー": [
    "書き込みに失敗したら std::runtime_error を送出する"
  ]
}
*/
void TreeTrainingBase::write_checkpoint(std::ostream& output) const {
    output << kCheckpointHeader << '\n';
    output << "applied " << ledger_.size() << '\n';
    for (const auto& [key, entry] : ledger_) {
        output << entry.game_id.size() << ' ' << entry.dataset_id.size() << '\n';
        output << entry.game_id << entry.dataset_id << '\n';
    }
    output << "tree\n";
    tree::write_pure_tree(output, tree_);
    if (!output) {
        throw std::runtime_error("failed to write checkpoint");
    }
}

/*
{
  "責務": [
    "TreeTrainingBase::read_checkpoint: write_checkpoint の出力から木と適用済みの索引を復元する"
  ],
  "処理": [
    "1: ヘッダと件数を読み、件数の分だけ識別子を長さ付きで読む",
    "2: 同じ組の重複と空の識別子を拒否する",
    "3: 木を読み、TreeTrainingBase として検証する"
  ],
  "引数": [
    "input: 読み込み元（チェックポイントの全体）"
  ],
  "戻り値": [
    "1: 復元した学習基盤"
  ],
  "エラー": [
    "形式が不正・件数や長さが合わない・組が重複・木が不正なら std::invalid_argument を送出する"
  ]
}
*/
TreeTrainingBase TreeTrainingBase::read_checkpoint(std::istream& input) {
    if (read_line(input) != kCheckpointHeader) {
        throw std::invalid_argument("unknown checkpoint header");
    }
    const std::string applied_line = read_line(input);
    constexpr std::string_view kAppliedPrefix = "applied ";
    if (applied_line.compare(0, kAppliedPrefix.size(), kAppliedPrefix) != 0) {
        throw std::invalid_argument("checkpoint must declare applied count");
    }
    const std::size_t count = parse_size(std::string_view(applied_line).substr(kAppliedPrefix.size()));

    std::vector<LedgerEntry> entries;
    for (std::size_t index = 0; index < count; ++index) {
        const std::string lengths = read_line(input);
        const std::size_t space = lengths.find(' ');
        if (space == std::string::npos) {
            throw std::invalid_argument("checkpoint entry must declare lengths");
        }
        const std::size_t game_size = parse_size(std::string_view(lengths).substr(0, space));
        const std::size_t dataset_size = parse_size(std::string_view(lengths).substr(space + 1));
        std::string body(game_size + dataset_size, '\0');
        if (!input.read(body.data(), static_cast<std::streamsize>(body.size()))) {
            throw std::invalid_argument("checkpoint entry is shorter than declared");
        }
        if (input.get() != '\n') {
            throw std::invalid_argument("checkpoint entry must end with a newline");
        }
        LedgerEntry entry{body.substr(0, game_size), body.substr(game_size)};
        if (entry.game_id.empty() || entry.dataset_id.empty()) {
            throw std::invalid_argument("checkpoint identifiers must not be empty");
        }
        entries.push_back(std::move(entry));
    }

    if (read_line(input) != "tree") {
        throw std::invalid_argument("checkpoint must contain a tree section");
    }
    TreeTrainingBase base(tree::read_pure_tree(input));
    for (LedgerEntry& entry : entries) {
        const std::string key = ledger_key(entry.game_id, entry.dataset_id);
        if (!base.ledger_.emplace(key, std::move(entry)).second) {
            throw std::invalid_argument("checkpoint contains a duplicate game and dataset");
        }
    }
    return base;
}

/*
{
  "責務": [
    "update_source_weights: リーグ対局から得た出所ごとの利得で、出所の重みを1回分更新する"
  ],
  "処理": [
    "1: 設定と利得を検証する",
    "2: 利得がある出所だけ、重みへ exp(learning_rate × 利得) を掛ける",
    "3: 下限と上限の範囲に収める。利得がない出所の重みは変えない"
  ],
  "引数": [
    "current: 現在の重み gains: 出所ごとの利得（-1以上1以下の有限値。データがない出所は nullopt） config: 調整値"
  ],
  "戻り値": [
    "1: 更新後の重み"
  ],
  "副作用": [
    "なし。入力の重みは変えない"
  ],
  "エラー": [
    "調整値・利得・現在の重みが範囲外または非有限なら std::invalid_argument を送出する"
  ]
}
*/
SourceWeights update_source_weights(const SourceWeights& current,
                                    const std::array<std::optional<double>, tree::kTreeSourceCount>& gains,
                                    const WeightUpdateConfig& config) {
    if (!std::isfinite(config.learning_rate) || config.learning_rate < 0.0) {
        throw std::invalid_argument("learning_rate must be finite and non-negative");
    }
    if (!std::isfinite(config.min_weight) || !std::isfinite(config.max_weight) || config.min_weight < 0.0 ||
        config.max_weight < config.min_weight) {
        throw std::invalid_argument("weight bounds must be finite, non-negative, and ordered");
    }
    SourceWeights next = current;
    for (std::size_t index = 0; index < tree::kTreeSourceCount; ++index) {
        const double weight = current.weights[index];
        if (!std::isfinite(weight) || weight < 0.0) {
            throw std::invalid_argument("current source weight must be finite and non-negative");
        }
        const std::optional<double>& gain = gains[index];
        if (!gain.has_value()) {
            continue;
        }
        if (!std::isfinite(*gain) || *gain < -1.0 || *gain > 1.0) {
            throw std::invalid_argument("gain must be finite and in [-1, 1]");
        }
        const double updated = weight * std::exp(config.learning_rate * *gain);
        next.weights[index] = std::clamp(updated, config.min_weight, config.max_weight);
    }
    return next;
}

/*
{
  "責務": [
    "run_weight_tuning: リーグ対局の回ごとの利得を順に与えて、出所の重みを繰り返し自動調整する"
  ],
  "処理": [
    "1: 初期の重みを履歴の先頭に積む",
    "2: 各回について update_source_weights を1回ずつ適用し、更新後の重みを履歴へ積む"
  ],
  "引数": [
    "initial: 初期の重み rounds: 回ごとの出所別利得 config: 調整値"
  ],
  "戻り値": [
    "1: 長さ rounds.size() + 1 の重みの履歴"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "update_source_weights が送出する std::invalid_argument をそのまま送出する"
  ]
}
*/
std::vector<SourceWeights>
run_weight_tuning(const SourceWeights& initial,
                  const std::vector<std::array<std::optional<double>, tree::kTreeSourceCount>>& rounds,
                  const WeightUpdateConfig& config) {
    std::vector<SourceWeights> history;
    history.reserve(rounds.size() + 1);
    history.push_back(initial);
    for (const auto& gains : rounds) {
        history.push_back(update_source_weights(history.back(), gains, config));
    }
    return history;
}

/*
{
  "責務": [
    "make_child_stats: 辺の出所の重み付き view を、探索戦略が読む子統計へ変換する"
  ],
  "処理": [
    "1: make_edge_view で重み付き訪問数と平均評価値を求める",
    "2: 重み付き訪問数を四捨五入して整数の訪問回数にする（0なら評価値の合計も0）",
    "3: 平均評価値を訪問回数で掛けて評価値の合計にする（平均を保つ）",
    "4: 事前確率を設定する"
  ],
  "引数": [
    "edge: 参照する辺 weights: 出所別の重み prior: 事前確率（0以上の有限値。PUCTで使う）"
  ],
  "戻り値": [
    "1: 探索戦略へ渡す子統計"
  ],
  "副作用": [
    "なし。辺の統計は変えない"
  ],
  "エラー": [
    "重みまたは事前確率が負・非有限なら std::invalid_argument を送出する"
  ]
}
*/
tree_strategy::ChildStats make_child_stats(const tree::PureTreeEdge& edge, const SourceWeights& weights, double prior) {
    if (!std::isfinite(prior) || prior < 0.0) {
        throw std::invalid_argument("prior must be finite and non-negative");
    }
    const EdgeView view = make_edge_view(edge, weights);
    tree_strategy::ChildStats child{};
    child.visits = static_cast<std::uint32_t>(std::llround(view.weighted_visits));
    if (child.visits > 0) {
        child.value_sum = view.mean_value * static_cast<double>(child.visits);
    }
    child.prior = prior;
    return child;
}

/*
{
  "責務": [
    "save_checkpoint: 学習基盤のチェックポイントをファイルへ保存する"
  ],
  "処理": [
    "1: 同じ場所の一時ファイルへ書き出す",
    "2: 一時ファイルを目的のパスへ置き換える（途中で失敗しても既存のファイルを壊さない）"
  ],
  "引数": [
    "path: 保存先 base: 保存する学習基盤"
  ],
  "戻り値": [],
  "副作用": [
    "ファイルを作成・置換する"
  ],
  "エラー": [
    "書き込みや置換に失敗したら std::runtime_error を送出する"
  ]
}
*/
void save_checkpoint(const std::filesystem::path& path, const TreeTrainingBase& base) {
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) {
            throw std::runtime_error("failed to open checkpoint file for writing");
        }
        base.write_checkpoint(output);
        output.flush();
        if (!output) {
            throw std::runtime_error("failed to write checkpoint file");
        }
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    if (error) {
        throw std::runtime_error("failed to replace checkpoint file");
    }
}

/*
{
  "責務": [
    "load_checkpoint: save_checkpoint で保存したファイルから学習基盤を復元する"
  ],
  "処理": [
    "1: ファイルを開く",
    "2: TreeTrainingBase::read_checkpoint で復元する"
  ],
  "引数": [
    "path: 読み込み元"
  ],
  "戻り値": [
    "1: 復元した学習基盤"
  ],
  "エラー": [
    "開けない場合は std::runtime_error、形式が不正なら std::invalid_argument を送出する"
  ]
}
*/
TreeTrainingBase load_checkpoint(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("failed to open checkpoint file for reading");
    }
    return TreeTrainingBase::read_checkpoint(input);
}

/*
{
  "責務": [
    "make_weight_tuning_space: 出所の重みの調整値の範囲から、auto_tuning の探索空間を作る"
  ],
  "処理": [
    "1: 各範囲の名前を learning_rate・min_weight・max_weight に揃える",
    "2: tuning::validate_space で名前・範囲・分割数を検査する",
    "3: 学習率、下限、上限の順で探索空間にまとめる"
  ],
  "引数": [
    "ranges: 3つの調整値の範囲"
  ],
  "戻り値": [
    "1: 探索空間"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "範囲が不正なら std::invalid_argument を送出する"
  ]
}
*/
tuning::ParameterSpace make_weight_tuning_space(const WeightTuningRanges& ranges) {
    tuning::ParameterSpec learning_rate = ranges.learning_rate;
    learning_rate.name = "learning_rate";
    tuning::ParameterSpec min_weight = ranges.min_weight;
    min_weight.name = "min_weight";
    tuning::ParameterSpec max_weight = ranges.max_weight;
    max_weight.name = "max_weight";

    tuning::ParameterSpace space;
    space.parameters = {learning_rate, min_weight, max_weight};
    tuning::validate_space(space);
    return space;
}

/*
{
  "責務": [
    "to_weight_update_config: 探索で得た候補設定を、出所の重みの調整値へ変換する"
  ],
  "処理": [
    "1: 候補の値を名前で振り分け、未知の名前と重複を拒否する",
    "2: 学習率・下限・上限の範囲を検査する",
    "3: WeightUpdateConfig にまとめる"
  ],
  "引数": [
    "candidate: TuningStrategy が生成した候補設定"
  ],
  "戻り値": [
    "1: 出所の重みの調整値"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "名前の欠落・重複・未知の名前、または範囲外の値なら std::invalid_argument を送出する"
  ]
}
*/
WeightUpdateConfig to_weight_update_config(const tuning::CandidateConfig& candidate) {
    if (candidate.values.size() != 3) {
        throw std::invalid_argument("候補の値は learning_rate・min_weight・max_weight の3つでなければなりません");
    }
    std::array<std::optional<double>, 3> slots{};
    for (const auto& value : candidate.values) {
        std::size_t slot = 0;
        if (value.name == "learning_rate") {
            slot = 0;
        } else if (value.name == "min_weight") {
            slot = 1;
        } else if (value.name == "max_weight") {
            slot = 2;
        } else {
            throw std::invalid_argument("未知のパラメータ名は使えません: " + value.name);
        }
        if (slots[slot].has_value()) {
            throw std::invalid_argument("同じパラメータ名が重複しています: " + value.name);
        }
        slots[slot] = value.value;
    }

    WeightUpdateConfig config;
    config.learning_rate = *slots[0];
    config.min_weight = *slots[1];
    config.max_weight = *slots[2];
    if (!std::isfinite(config.learning_rate) || config.learning_rate < 0.0) {
        throw std::invalid_argument("学習率は0以上の有限値でなければなりません");
    }
    if (!std::isfinite(config.min_weight) || config.min_weight < 0.0) {
        throw std::invalid_argument("重みの下限は0以上の有限値でなければなりません");
    }
    if (!std::isfinite(config.max_weight) || config.max_weight < config.min_weight) {
        throw std::invalid_argument("重みの上限は下限以上の有限値でなければなりません");
    }
    return config;
}

} // namespace kadoka::shogi::tree_training
