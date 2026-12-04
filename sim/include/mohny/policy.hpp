// 規則式行為(bot DSL):玩家 bot、使用者設計的 bot 與敵人行為模式都用同一套描述。
//
// 一個 Policy 是有序規則表:由上往下掃描,第一條「條件全部成立且動作可用」的規則被執行。
// 動作不可用(例如攻擊但對手不在射程內)就跳過,往下一條走(規則書 v0.2 §3)。
//   { "rules": [ { "if": [ {"var":"in_my_range","op":"==","value":1} ], "do":"attack" },
//                { "do":"approach" } ] }
// 條件的 value 可為數字,或另一個變數名稱(例如 "opp_range")。
#pragma once

#include <string>
#include <vector>

#include "mohny/game.hpp"
#include "mohny/json.hpp"
#include "mohny/rng.hpp"

namespace mohny {

struct Condition {
  std::string var;
  std::string op;  // < <= > >= == !=
  double value = 0;
  std::string value_var;  // 非空時以此變數為右值
};

struct PolicyRule {
  std::vector<Condition> all;  // 全部成立(AND);空 = 永遠成立
  std::string action;
  double param = 0;
  bool has_param = false;
};

struct Policy {
  std::vector<PolicyRule> rules;
};

// 玩家 bot:名稱 + 配點 + 行為
struct BotSpec {
  std::string id;
  std::string name;
  std::string description;
  Allocation allocation{};
  Policy policy;
};

struct Decision {
  Action action;
  int rule = -1;  // 觸發的規則編號;-1 = 沒有規則成立(原地不動)
};

// 變數與行動清單(供驗證與 UI 顯示)
const std::vector<std::pair<std::string, std::string>>& policy_variables();
const std::vector<std::pair<std::string, std::string>>& policy_actions();

Policy policy_from_json(const json::Value& v);  // v 為含 "rules" 的物件或規則陣列
json::Value policy_to_json(const Policy& p);
BotSpec bot_from_json(const json::Value& v, const RuleConfig& rules);
json::Value bot_to_json(const BotSpec& b);

double eval_variable(const std::string& name, const GameState& s, int side, const RuleConfig& rules, Rng& rng);

// 動作在目前狀態下是否可用(攻擊需對手在射程內;其餘皆可用)
bool action_available(const std::string& action, const GameState& s, int side);

// side 依 policy 決定本回合行動。rng 用於 random 變數與移動目標同分時的選擇。
Decision decide(const Policy& p, const GameState& s, int side, const RuleConfig& rules, Rng& rng);
// 每回合決策用的亂數(與 resolve_turn 的亂數流分開)
Rng decision_rng(const GameState& s, int side);

// 內建玩家 bot 群(規則書 v0.2 §3:戰士、弓手、坦克、玻璃大砲、刺客、新手)
std::vector<BotSpec> builtin_bots(const RuleConfig& rules);

}  // namespace mohny
