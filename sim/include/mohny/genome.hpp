// 敵人基因(規則書 v0.2 §3「基因結構」「行為模式編碼」)
//
// 基因 = 配點 + 技能組 + 行為模式。技能尚未設計(§9),技能組目前固定為空。
// 行為模式最多 6 條規則,每條 = (條件變數, 比較方向, 門檻, 動作):
//   greater = true 時條件為 var > thr,否則 var < thr;門檻正規化到 [0,1]。
// 由上到下掃描,第一條成立且動作可用的規則被執行;全部不成立則執行預設動作「靠近並攻擊」。
// 執行時把行為模式編譯成 Policy(每條規則一個條件,最後一條為預設動作),
// 因此規則編號與 Policy 規則編號一致,觸發次數可直接對應回基因。
#pragma once

#include <string>
#include <vector>

#include "mohny/json.hpp"
#include "mohny/policy.hpp"
#include "mohny/rng.hpp"
#include "mohny/rules.hpp"

namespace mohny {

constexpr int kMaxGeneRules = 6;
inline constexpr const char* kDefaultGeneAction = "approach_attack";

struct GeneRule {
  std::string var;
  bool greater = true;
  double thr = 0.5;
  std::string action;
  bool operator==(const GeneRule&) const = default;
};

struct Behavior {
  std::vector<GeneRule> rules;
  bool operator==(const Behavior&) const = default;
};

struct Genome {
  Allocation alloc{};
  Behavior behavior;
  std::vector<std::string> skills;  // 技能暫不設計,固定為空
};

// 行為模式可用的條件變數(皆正規化到 0~1)與動作
const std::vector<std::pair<std::string, std::string>>& gene_variables();
const std::vector<std::pair<std::string, std::string>>& gene_actions();

Policy behavior_policy(const Behavior& b);

Behavior random_behavior(Rng& rng, int max_rules);
GeneRule random_gene_rule(Rng& rng);

// 突變(擇一):門檻加 N(0, 0.1) 並限制在 [0,1];翻轉比較方向;換條件變數;換動作;
// 交換兩條規則的順序;整條重新隨機;新增一條(未達上限);刪除一條。
Behavior mutate_behavior(const Behavior& b, Rng& rng, int max_rules, std::string* op_name = nullptr);

json::Value behavior_to_json(const Behavior& b);
// 接受 {"rules":[...]} 或規則陣列;每條 {"var":..,"greater":true,"thr":0.5,"do":..}
Behavior behavior_from_json(const json::Value& v, int max_rules = kMaxGeneRules);

// 一行文字描述(CSV、log 用)
std::string behavior_summary(const Behavior& b);

}  // namespace mohny
