#undef NDEBUG
// {
//   責務: [AI作成UIの裏側（Issue #98）の走査・プリセット・失敗理由・学習・Registry登録・登録モデルの読込を確かめる],
//   依存: [kadoka_shogi_ai_creation]
// }
#include "kadoka/ai_creation/ai_creation.hpp"
#include "kadoka/user_model_e2e/pipeline.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace kadoka;
namespace fs = std::filesystem;

namespace {

constexpr const char* kStart = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
constexpr const char* kAfter = "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2";
constexpr const char* kClock =
    R"("clock":{"black_main_ms":60000,"white_main_ms":59000,"black_byoyomi_ms":30000,"white_byoyomi_ms":30000,"black_increment_ms":0,"white_increment_ms":0,"per_move_limit_ms":null})";

// {
//   責務: [make_id: 26桁の対局IDを作る],
//   引数: [n: 連番],
//   戻り値: [id: 0埋めの対局ID]
// }
std::string make_id(const int n) {
    std::string id(26, '0');
    const std::string tail = std::to_string(n);
    id.replace(id.size() - tail.size(), tail.size(), tail);
    return id;
}

// {
//   責務: [write_game: 1対局ぶんのBoardState/GameAuxを指定フォルダへ書く],
//   引数: [dir: 書き込み先] [n: 対局の連番] [with_aux: GameAuxも書くか],
//   戻り値: []
// }
void write_game(const fs::path& dir, const int n, const bool with_aux) {
    fs::create_directories(dir);
    const std::string id = make_id(n);
    std::ofstream board(dir / "board_state.jsonl");
    board << R"({"schema":"kadoka.board_state","version":1,"game_id":")" << id << R"(","ply":0,"sfen":")" << kStart
          << R"(","side_to_move":"black",)" << kClock << "}\n"
          << R"({"schema":"kadoka.board_state","version":1,"game_id":")" << id << R"(","ply":1,"sfen":")" << kAfter
          << R"(","side_to_move":"white",)" << kClock << "}\n";
    if (!with_aux) {
        return;
    }
    std::ofstream aux(dir / "game_aux.jsonl");
    aux << R"({"schema":"kadoka.game_aux","version":1,"game_id":")" << id
        << R"(","ply":0,"event_index":0,"event_type":"action","actor":"black","action":{"type":"move","move":"7g7f"},"result":{"status":"accepted","reason":null},"terminal":null})"
        << "\n"
        << R"({"schema":"kadoka.game_aux","version":1,"game_id":")" << id
        << R"(","ply":1,"event_index":1,"event_type":"action","actor":"white","action":{"type":"resign"},"result":{"status":"accepted","reason":null},"terminal":null})"
        << "\n"
        << R"({"schema":"kadoka.game_aux","version":1,"game_id":")" << id
        << R"(","ply":1,"event_index":2,"event_type":"terminal","actor":null,"action":null,"result":null,"terminal":{"result":"black_win","reason":"resignation"}})"
        << "\n";
}

// {
//   責務: [TempDir: テスト用の一時フォルダを作り、終了時に消す],
//   フィールド: [root: 一時フォルダ]
// }
struct TempDir {
    TempDir() {
        root = fs::temp_directory_path() /
               ("kadoka_ai_creation_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(root);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    fs::path root;
};

} // namespace

// {
//   責務: [main: 各検査を順に実行する],
//   戻り値: [code: 0は全検査に合格]
// }
int main() {
    using namespace kadoka::ai_creation;

    // プリセットは軽量と標準で、標準だけが推奨。
    const auto presets = recommended_presets();
    assert(presets.size() == 2 && presets[0].id == "light" && !presets[0].recommended);
    assert(presets[1].id == "standard" && presets[1].recommended && presets[1].epochs > presets[0].epochs);
    // 未対応テンプレートは Issue #302 を理由に示す。
    const auto templates = available_templates();
    assert(templates[0].available && !templates[1].available);
    assert(templates[1].unavailable_reason.find("#302") != std::string::npos);

    TempDir tmp;
    // 親フォルダ配下に複数の対局サブフォルダがある。
    const fs::path data = tmp.root / "data";
    write_game(data / "game-001", 1, true);
    write_game(data / "tournament" / "game-002", 2, true);
    write_game(data / "broken-003", 3, false); // GameAux無しの対局は警告で読み飛ばす。

    const FolderScanReport scan = scan_training_folder(data);
    assert(scan.usable && scan.format == "kadoka_core");
    assert(scan.games == 2 && scan.trainable_positions == 2);
    assert(!scan.warnings.empty());

    // 存在しない・空のフォルダは失敗理由を返す。
    const FolderScanReport missing = scan_training_folder(tmp.root / "nothing");
    assert(!missing.usable && !missing.errors.empty());
    fs::create_directories(tmp.root / "empty");
    const FolderScanReport empty = scan_training_folder(tmp.root / "empty");
    assert(!empty.usable && !empty.errors.empty());

    // 基本フロー: 作成して登録できる。進捗は段階順に通知される。
    CreationRequest request;
    request.folder = data;
    request.preset_id = "light";
    request.template_id = "linear_move_scorer_v1";
    request.registry_dir = tmp.root / "registry";
    request.work_dir = tmp.root / "work";
    std::vector<int> percents;
    const CreationResult result =
        create_model(request, [&](const CreationProgress& p) { percents.push_back(p.percent); });
    assert(result.success && result.failure_reason.empty());
    assert(result.manifest.model_id == "kadoka.user.model" && result.manifest.model_version == "1.0.0");
    assert(result.last_loss <= result.first_loss);
    assert(!percents.empty() && percents.back() == 100);
    for (std::size_t i = 1; i < percents.size(); ++i) {
        assert(percents[i - 1] <= percents[i]);
    }
    // Model Registryに登録され、対局用に読み込める。
    model_registry::LocalModelRegistry registry(request.registry_dir);
    assert(registry.get("kadoka.user.model", "1.0.0").has_value());
    const auto engine =
        user_model_e2e::load_registered_engine(registry, "kadoka.user.model", "1.0.0", result.checkpoint);
    assert(engine != nullptr);
    assert(result.match_hint == "kadoka.user.model@1.0.0");
    // 2回目は版が上がる。
    const CreationResult second = create_model(request, nullptr);
    assert(second.success && second.manifest.model_version == "1.0.1");

    // 失敗理由: 不正なプリセット・未対応テンプレート・不正ID・データ無し。
    CreationRequest bad = request;
    bad.preset_id = "huge";
    assert(!create_model(bad, nullptr).success);
    bad = request;
    bad.template_id = "supervised_policy";
    const CreationResult unsupported = create_model(bad, nullptr);
    assert(!unsupported.success && unsupported.failure_reason.find("#302") != std::string::npos);
    bad = request;
    bad.model_id = "../evil";
    assert(!create_model(bad, nullptr).success);
    bad = request;
    bad.folder = tmp.root / "empty";
    const CreationResult nodata = create_model(bad, nullptr);
    assert(!nodata.success && nodata.failed_stage == CreationStage::Scan && !nodata.failure_reason.empty());

    std::cout << "ai_creation_test: ok\n";
    return 0;
}
