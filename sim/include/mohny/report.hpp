// 輸出:archive(CSV/JSON)、heat cube(可旋轉三維立方體 + 二維切片)、歷史紀錄、進度檔
#pragma once

#include <string>

#include "mohny/evolution.hpp"

namespace mohny {

void write_text_file(const std::string& path, const std::string& content);  // 先寫暫存檔再 rename
std::string read_text_file(const std::string& path);
void ensure_dir(const std::string& path);

json::Value elite_to_json(const Elite& e, const EvoConfig& c, const std::vector<BotSpec>& bots);
json::Value run_to_json(const EvoConfig& c, const RunResult& r);
std::string archive_csv(const RunResult& r, const EvoConfig& c);
std::string history_csv(const RunResult& r);

// 獨立的 heat cube 網頁(資料內嵌,無外部相依)
std::string heatcube_html(const Archive& a, const EvoConfig& c, const std::string& title, int best_id);

// 寫出一次執行的完整結果到 dir
void write_run_outputs(const std::string& dir, const EvoConfig& c, const RunResult& r);

}  // namespace mohny
