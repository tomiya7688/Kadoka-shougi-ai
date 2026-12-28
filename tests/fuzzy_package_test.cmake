# { 責務: [model manifest の artifact_sha256 が知識ファイルの SHA-256 と一致しなければ失敗する], 引数: [PACKAGE_DIR: パッケージのディレクトリ] }
file(SHA256 "${PACKAGE_DIR}/knowledge.tsv" actual)
file(READ "${PACKAGE_DIR}/model_manifest.json" manifest)
string(FIND "${manifest}" "\"artifact_sha256\": \"${actual}\"" found)
if(found EQUAL -1)
  message(FATAL_ERROR "artifact_sha256 mismatch: ${actual}")
endif()
