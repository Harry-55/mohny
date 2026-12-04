// Elite 行為描述與流派分群(實作補充:規則書 §6 階段二「檢查 archive 是否分離出不同流派」)
//
// 全部以規則式模板產生,不用外部服務,結果只取決於 archive(可重現)。
// - 每個 elite:標籤(配點型、交戰距離、節奏、行動傾向)與一段中文描述
//   (配點重點、實際常用的規則、戰鬥特徵、擅長/苦手的 bot)。
// - 流派:以配點比例、行為描述子、對各 bot 勝率標準化後做 k-means(k-means++ 固定種子),
//   k 在 2~6 間取平均輪廓係數最高者;流派以成員最常見的標籤命名,並列出與整體相比最突出的特徵。
#pragma once

#include <string>
#include <vector>

#include "mohny/evolution.hpp"

namespace mohny {

struct EliteProfile {
  int elite_id = 0;
  std::vector<std::string> tags;
  std::string description;
  int school = -1;
};

struct School {
  int id = 0;
  std::string name;
  std::vector<std::string> tags;
  std::vector<int> members;  // elite id
  int representative = -1;   // 流派內 fitness 最高者
  double mean_win_rate = 0;
  double max_win_rate = 0;
  double mean_fitness = 0;
  std::vector<std::string> traits;  // 與整體相比最突出的特徵
  std::string summary;
};

struct ArchiveDescription {
  std::vector<EliteProfile> elites;  // 與 archive.elites() 順序一致
  std::vector<School> schools;
  double silhouette = 0;  // 分群品質(-1~1,越高越分明);只有一個流派時為 0
  std::string overview;
};

ArchiveDescription describe_archive(const Archive& archive, const EvoConfig& c, const std::vector<BotSpec>& bots);

json::Value to_json(const ArchiveDescription& d);
// 中文 Markdown 報告:概況、各流派、全部 elite
std::string description_markdown(const ArchiveDescription& d, const Archive& archive, const EvoConfig& c,
                                 const std::vector<BotSpec>& bots);

}  // namespace mohny
