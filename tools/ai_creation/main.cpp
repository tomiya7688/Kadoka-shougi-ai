// {
//   責務: [kadoka_ai_create: AI作成UIが呼ぶ入口。info・scan・create を実行し、結果をJSONで標準出力へ書く],
//   依存: [kadoka_shogi_ai_creation]
// }

#include "kadoka/ai_creation/ai_creation.hpp"

#include <cstdio>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace {

using namespace kadoka::ai_creation;

// {
//   責務: [esc: 文字列をJSON文字列リテラルにする],
//   引数: [text: 元の文字列],
//   戻り値: [json: 引用符つきのJSON文字列]
// }
std::string esc(const std::string& text) {
    std::string out = "\"";
    for (const unsigned char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else {
                out += static_cast<char>(c);
            }
        }
    }
    return out + "\"";
}

// {
//   責務: [str_array: 文字列の配列をJSON配列にする],
//   引数: [items: 文字列の列],
//   戻り値: [json: JSON配列]
// }
std::string str_array(const std::vector<std::string>& items) {
    std::string out = "[";
    for (std::size_t i = 0; i < items.size(); ++i) {
        out += (i ? "," : "") + esc(items[i]);
    }
    return out + "]";
}

// {
//   責務: [scan_json: 走査結果をJSONにする],
//   引数: [report: 走査結果],
//   戻り値: [json: JSONオブジェクト]
// }
std::string scan_json(const FolderScanReport& report) {
    return "{\"folder\":" + esc(report.folder) + ",\"format\":" + esc(report.format) +
           ",\"games\":" + std::to_string(report.games) +
           ",\"trainable_positions\":" + std::to_string(report.trainable_positions) +
           ",\"usable\":" + (report.usable ? "true" : "false") + ",\"warnings\":" + str_array(report.warnings) +
           ",\"errors\":" + str_array(report.errors) + "}";
}

// {
//   責務: [info_json: プリセットとテンプレートの一覧をJSONにする],
//   戻り値: [json: JSONオブジェクト]
// }
std::string info_json() {
    std::string out = "{\"type\":\"info\",\"presets\":[";
    bool first = true;
    for (const CreationPreset& p : recommended_presets()) {
        out += std::string(first ? "" : ",") + "{\"id\":" + esc(p.id) + ",\"display_name\":" + esc(p.display_name) +
               ",\"description\":" + esc(p.description) + ",\"recommended\":" + (p.recommended ? "true" : "false") +
               ",\"epochs\":" + std::to_string(p.epochs) + "}";
        first = false;
    }
    out += "],\"templates\":[";
    first = true;
    for (const CreationTemplate& t : available_templates()) {
        out += std::string(first ? "" : ",") + "{\"id\":" + esc(t.id) + ",\"display_name\":" + esc(t.display_name) +
               ",\"available\":" + (t.available ? "true" : "false") +
               ",\"unavailable_reason\":" + esc(t.unavailable_reason) + "}";
        first = false;
    }
    return out + "]}";
}

// {
//   責務: [result_json: 作成結果をJSONにする],
//   引数: [result: 作成結果],
//   戻り値: [json: type=result のJSONオブジェクト]
// }
std::string result_json(const CreationResult& result) {
    return std::string("{\"type\":\"result\",\"success\":") + (result.success ? "true" : "false") +
           ",\"failed_stage\":" + esc(result.success ? "" : stage_name(result.failed_stage)) +
           ",\"failure_reason\":" + esc(result.failure_reason) + ",\"scan\":" + scan_json(result.scan) +
           ",\"model_id\":" + esc(result.manifest.model_id) +
           ",\"model_version\":" + esc(result.manifest.model_version) +
           ",\"checkpoint\":" + esc(result.checkpoint.string()) +
           ",\"first_loss\":" + std::to_string(result.first_loss) +
           ",\"last_loss\":" + std::to_string(result.last_loss) + ",\"match_hint\":" + esc(result.match_hint) + "}";
}

} // namespace

// {
//   責務: [main: 引数に応じて info・scan・create を実行する],
//   引数: [argc: 引数の数] [argv: 引数],
//   戻り値: [code: 0は成功、1は作成失敗、2は使い方の誤り]
// }
int main(int argc, char** argv) {
    const std::vector<std::string> args(argv + 1, argv + argc);
    if (args.empty()) {
        std::cerr << "usage: kadoka_ai_create info | scan <folder> | create <folder> --preset P --template T "
                     "--registry DIR --work DIR [--model-id ID]\n";
        return 2;
    }
    if (args[0] == "info") {
        std::cout << info_json() << "\n";
        return 0;
    }
    if (args[0] == "scan" && args.size() == 2) {
        std::cout << "{\"type\":\"scan\",\"scan\":" << scan_json(scan_training_folder(args[1])) << "}\n";
        return 0;
    }
    if (args[0] == "create" && args.size() >= 2) {
        std::map<std::string, std::string> options;
        for (std::size_t i = 2; i + 1 < args.size(); i += 2) {
            options[args[i]] = args[i + 1];
        }
        CreationRequest request;
        request.folder = args[1];
        request.preset_id = options["--preset"];
        request.template_id = options["--template"];
        request.model_id = options["--model-id"];
        request.registry_dir = options["--registry"];
        request.work_dir = options["--work"];
        const CreationResult result = create_model(request, [](const CreationProgress& p) {
            std::cout << "{\"type\":\"progress\",\"stage\":" << esc(stage_name(p.stage)) << ",\"percent\":" << p.percent
                      << ",\"message\":" << esc(p.message) << "}" << std::endl;
        });
        std::cout << result_json(result) << std::endl;
        return result.success ? 0 : 1;
    }
    std::cerr << "unknown command\n";
    return 2;
}
