#include "mohny/genome.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace mohny {

const std::vector<std::pair<std::string, std::string>>& gene_variables() {
  static const std::vector<std::pair<std::string, std::string>> v = {
      {"dist_ratio", "與對手距離 ÷ 我的射程(上限 1)"},
      {"my_hp_pct", "我的血量比"},
      {"opp_hp_pct", "對手血量比"},
      {"in_opp_range", "是否在對手射程內(1/0)"},
  };
  return v;
}

const std::vector<std::pair<std::string, std::string>>& gene_actions() {
  static const std::vector<std::pair<std::string, std::string>> v = {
      {"approach", "靠近"},
      {"retreat", "遠離"},
      {"attack", "普攻"},
      {"defend", "防禦"},
  };
  return v;
}

namespace {

bool known(const std::vector<std::pair<std::string, std::string>>& list, const std::string& n) {
  return std::any_of(list.begin(), list.end(), [&](const auto& p) { return p.first == n; });
}

const std::string& pick(const std::vector<std::pair<std::string, std::string>>& list, Rng& rng) {
  return list[static_cast<std::size_t>(rng.uniform_int(static_cast<int>(list.size())))].first;
}

}  // namespace

Policy behavior_policy(const Behavior& b) {
  Policy p;
  for (const auto& g : b.rules) {
    PolicyRule r;
    r.all.push_back(Condition{g.var, g.greater ? ">" : "<", g.thr, {}});
    r.action = g.action;
    p.rules.push_back(r);
  }
  PolicyRule def;
  def.action = kDefaultGeneAction;
  p.rules.push_back(def);
  return p;
}

GeneRule random_gene_rule(Rng& rng) {
  GeneRule g;
  g.var = pick(gene_variables(), rng);
  g.greater = rng.uniform() < 0.5;
  g.thr = rng.uniform();
  g.action = pick(gene_actions(), rng);
  return g;
}

Behavior random_behavior(Rng& rng, int max_rules) {
  Behavior b;
  int n = rng.range(0, std::max(0, max_rules));
  for (int i = 0; i < n; ++i) b.rules.push_back(random_gene_rule(rng));
  return b;
}

Behavior mutate_behavior(const Behavior& b, Rng& rng, int max_rules, std::string* op_name) {
  Behavior out = b;
  const int n = static_cast<int>(out.rules.size());
  std::vector<std::string> ops;
  if (n > 0) ops.insert(ops.end(), {"threshold", "flip", "var", "action", "rerandom", "remove"});
  if (n > 1) ops.push_back("swap");
  if (n < max_rules) ops.push_back("add");
  if (ops.empty()) return out;
  const std::string op = ops[static_cast<std::size_t>(rng.uniform_int(static_cast<int>(ops.size())))];
  if (op_name) *op_name = op;
  auto idx = [&] { return static_cast<std::size_t>(rng.uniform_int(n)); };
  if (op == "threshold") {
    GeneRule& g = out.rules[idx()];
    g.thr = std::clamp(g.thr + 0.1 * rng.normal(), 0.0, 1.0);
  } else if (op == "flip") {
    GeneRule& g = out.rules[idx()];
    g.greater = !g.greater;
  } else if (op == "var") {
    GeneRule& g = out.rules[idx()];
    g.var = pick(gene_variables(), rng);
  } else if (op == "action") {
    GeneRule& g = out.rules[idx()];
    g.action = pick(gene_actions(), rng);
  } else if (op == "rerandom") {
    out.rules[idx()] = random_gene_rule(rng);
  } else if (op == "remove") {
    out.rules.erase(out.rules.begin() + static_cast<std::ptrdiff_t>(idx()));
  } else if (op == "swap") {
    std::size_t a = idx();
    std::size_t c = static_cast<std::size_t>(rng.uniform_int(n - 1));
    if (c >= a) ++c;
    std::swap(out.rules[a], out.rules[c]);
  } else if (op == "add") {
    std::size_t pos = static_cast<std::size_t>(rng.uniform_int(n + 1));
    out.rules.insert(out.rules.begin() + static_cast<std::ptrdiff_t>(pos), random_gene_rule(rng));
  }
  return out;
}

json::Value behavior_to_json(const Behavior& b) {
  json::Value rules = json::Value::array();
  for (const auto& g : b.rules) {
    json::Value r = json::Value::object();
    r["var"] = g.var;
    r["greater"] = g.greater;
    r["thr"] = g.thr;
    r["do"] = g.action;
    rules.push_back(r);
  }
  json::Value v = json::Value::object();
  v["rules"] = rules;
  v["default"] = kDefaultGeneAction;
  return v;
}

Behavior behavior_from_json(const json::Value& v, int max_rules) {
  Behavior b;
  if (v.is_null()) return b;
  const json::Value& rules = v.is_array() ? v : (v.find("rules") ? v.at("rules") : json::Value::array());
  if (static_cast<int>(rules.size()) > max_rules)
    throw json::Error("行為模式最多 " + std::to_string(max_rules) + " 條規則");
  for (const auto& rj : rules.as_array()) {
    GeneRule g;
    g.var = rj.at("var").as_string();
    if (!known(gene_variables(), g.var)) throw json::Error("行為模式不支援的條件變數:" + g.var);
    g.greater = rj.get_bool("greater", true);
    g.thr = rj.at("thr").as_number();
    if (g.thr < 0 || g.thr > 1) throw json::Error("行為模式門檻需在 [0,1]");
    g.action = rj.at("do").as_string();
    if (!known(gene_actions(), g.action)) throw json::Error("行為模式不支援的動作:" + g.action);
    b.rules.push_back(g);
  }
  return b;
}

std::string behavior_summary(const Behavior& b) {
  std::string out;
  char buf[96];
  for (const auto& g : b.rules) {
    std::snprintf(buf, sizeof buf, "%s%s%.2f→%s; ", g.var.c_str(), g.greater ? ">" : "<", g.thr, g.action.c_str());
    out += buf;
  }
  return out + "預設→" + kDefaultGeneAction;
}

}  // namespace mohny
