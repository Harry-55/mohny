#include "mohny/report.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "mohny/describe.hpp"
#include "mohny/heatcube_asset.hpp"

namespace mohny {

namespace fs = std::filesystem;

void ensure_dir(const std::string& path) { fs::create_directories(path); }

void write_text_file(const std::string& path, const std::string& content) {
  fs::path p(path);
  if (p.has_parent_path()) fs::create_directories(p.parent_path());
  fs::path tmp = p;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary);
    if (!out) throw std::runtime_error("無法寫入檔案:" + tmp.string());
    out << content;
  }
  fs::rename(tmp, p);
}

std::string read_text_file(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("無法讀取檔案:" + path);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

namespace {

json::Value dims_json(const Descriptors& d, const EvoConfig& c) {
  json::Value v = json::Value::object();
  for (int i = 0; i < kArchiveDims; ++i)
    v[descriptor_defs()[static_cast<std::size_t>(c.space.dims[i])].name] = d[i];
  return v;
}

std::string fmt(double v, int prec = 4) {
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.*f", prec, v);
  return buf;
}

std::string csv_escape(const std::string& s) {
  if (s.find_first_of(",\"\n") == std::string::npos) return s;
  std::string out = "\"";
  for (char ch : s) {
    if (ch == '"') out += '"';
    out += ch;
  }
  return out + "\"";
}

std::string bot_key(const BotSpec& b) { return b.id.empty() ? b.name : b.id; }

}  // namespace

json::Value elite_to_json(const Elite& e, const EvoConfig& c, const std::vector<BotSpec>& bots) {
  json::Value v = json::Value::object();
  v["id"] = e.id;
  v["cell"] = json::Value::Array{e.cell[0], e.cell[1], e.cell[2]};
  v["allocation"] = allocation_to_json(e.genome.alloc);
  v["stats"] = stats_to_json(to_stats(e.genome.alloc, c.rules));
  v["behavior"] = behavior_to_json(e.genome.behavior);
  v["skills"] = json::Value::array();
  // 規則觸發次數:最後一格為預設動作;從未觸發的規則為死規則
  json::Value fires = json::Value::array(), dead = json::Value::array();
  for (std::size_t i = 0; i < e.eval.rule_fires.size(); ++i) {
    fires.push_back(e.eval.rule_fires[i]);
    if (i + 1 < e.eval.rule_fires.size() && e.eval.rule_fires[i] == 0) dead.push_back(static_cast<int>(i));
  }
  v["rule_fires"] = fires;
  v["dead_rules"] = dead;
  v["fitness"] = e.fitness;
  v["win_rate"] = e.eval.win_rate;
  v["descriptors"] = dims_json(e.eval.desc, c);
  json::Value all = json::Value::object();
  for (std::size_t i = 0; i < e.eval.all_desc.size(); ++i) all[descriptor_defs()[i].name] = e.eval.all_desc[i];
  v["all_descriptors"] = all;
  json::Value per = json::Value::array();
  for (std::size_t b = 0; b < e.eval.per_bot_win_rate.size(); ++b) {
    json::Value pb = json::Value::object();
    pb["bot"] = b < bots.size() ? bot_key(bots[b]) : std::to_string(b);
    pb["win_rate"] = e.eval.per_bot_win_rate[b];
    pb["descriptors"] = dims_json(e.eval.per_bot_desc[b], c);
    per.push_back(pb);
  }
  v["per_bot"] = per;
  v["wins"] = e.eval.wins;
  v["draws"] = e.eval.draws;
  v["losses"] = e.eval.losses;
  v["games"] = e.eval.games;
  v["born"] = e.born;
  return v;
}

json::Value run_to_json(const EvoConfig& config, const RunResult& r) {
  const EvoConfig c = effective_config(config, r);
  json::Value v = json::Value::object();
  v["config"] = to_json(c);
  json::Value bots = json::Value::array();
  for (const auto& b : r.final_bots) bots.push_back(bot_to_json(b));
  v["bots"] = bots;
  // 評估時第 (bot, 場次) 場使用的種子,供重播完全相同的戰鬥
  json::Value seeds = json::Value::array();
  for (std::size_t b = 0; b < r.final_bots.size(); ++b) {
    json::Value row = json::Value::array();
    for (int m = 0; m < c.matches; ++m) row.push_back(std::to_string(match_seed(c.seed, static_cast<int>(b), m)));
    seeds.push_back(row);
  }
  v["match_seeds"] = seeds;
  // 自動描述:每個 elite 的標籤、描述與所屬流派(與 archive.elites() 順序一致)
  const ArchiveDescription desc = describe_archive(r.archive, c, r.final_bots);
  json::Value elites = json::Value::array();
  const auto list = r.archive.elites();
  for (std::size_t i = 0; i < list.size(); ++i) {
    json::Value ej = elite_to_json(*list[i], c, r.final_bots);
    const EliteProfile& p = desc.elites[i];
    json::Value tags = json::Value::array();
    for (const auto& t : p.tags) tags.push_back(t);
    ej["tags"] = tags;
    ej["description"] = p.description;
    ej["school"] = p.school;
    elites.push_back(ej);
  }
  v["elites"] = elites;
  v["analysis"] = to_json(desc);
  v["metrics"] = to_json(r.metrics, c);
  v["evaluations"] = r.evaluations;
  json::Value hist = json::Value::array();
  for (const auto& h : r.history) {
    json::Value hj = json::Value::object();
    hj["evaluations"] = h.evaluations;
    hj["filled"] = h.filled;
    hj["coverage"] = h.coverage;
    hj["max_fitness"] = h.max_fitness;
    hj["mean_fitness"] = h.mean_fitness;
    hj["max_win_rate"] = h.max_win_rate;
    hj["qd_score"] = h.qd_score;
    hj["in_band"] = h.in_band;
    hist.push_back(hj);
  }
  v["history"] = hist;
  json::Value coevo = json::Value::array();
  for (const auto& ev : r.coevolution) {
    json::Value ej = json::Value::object();
    ej["evaluations"] = ev.evaluations;
    json::Value bj = json::Value::array();
    for (std::size_t b = 0; b < ev.before.size(); ++b) {
      json::Value x = json::Value::object();
      x["bot"] = bot_key(r.final_bots[b]);
      x["before"] = allocation_to_json(ev.before[b]);
      x["after"] = allocation_to_json(ev.after[b]);
      x["win_rate_before"] = ev.bot_win_rate_before[b];
      x["win_rate_after"] = ev.bot_win_rate_after[b];
      bj.push_back(x);
    }
    ej["bots"] = bj;
    coevo.push_back(ej);
  }
  v["coevolution"] = coevo;
  return v;
}

std::string archive_csv(const RunResult& r, const EvoConfig& config) {
  const EvoConfig c = effective_config(config, r);
  std::string out = "id,i,j,k";
  for (int i = 0; i < c.rules.num_stats(); ++i) out += std::string(",") + kStatNames[i];
  out += ",fitness,win_rate";
  for (int d : c.space.dims) out += "," + descriptor_defs()[static_cast<std::size_t>(d)].name;
  out += ",wins,draws,losses,born,rules,dead_rules,behavior,school,tags,description";
  for (const auto& b : r.final_bots) out += ",win_rate_vs_" + csv_escape(bot_key(b));
  out += "\n";
  const ArchiveDescription desc = describe_archive(r.archive, c, r.final_bots);
  const auto list = r.archive.elites();
  for (std::size_t idx = 0; idx < list.size(); ++idx) {
    const Elite* e = list[idx];
    const EliteProfile& p = desc.elites[idx];
    std::string tags;
    for (std::size_t t = 0; t < p.tags.size(); ++t) tags += (t ? "、" : "") + p.tags[t];
    out += std::to_string(e->id);
    for (int x : e->cell) out += "," + std::to_string(x);
    for (int i = 0; i < c.rules.num_stats(); ++i) out += "," + std::to_string(e->genome.alloc[i]);
    out += "," + fmt(e->fitness) + "," + fmt(e->eval.win_rate);
    for (double d : e->eval.desc) out += "," + fmt(d);
    int dead = 0;
    for (std::size_t i = 0; i + 1 < e->eval.rule_fires.size(); ++i)
      if (e->eval.rule_fires[i] == 0) ++dead;
    out += "," + std::to_string(e->eval.wins) + "," + std::to_string(e->eval.draws) + "," +
           std::to_string(e->eval.losses) + "," + std::to_string(e->born) + "," +
           std::to_string(e->genome.behavior.rules.size()) + "," + std::to_string(dead) + "," +
           csv_escape(behavior_summary(e->genome.behavior)) + "," + std::to_string(p.school) + "," + csv_escape(tags) +
           "," + csv_escape(p.description);
    for (double w : e->eval.per_bot_win_rate) out += "," + fmt(w);
    out += "\n";
  }
  return out;
}

std::string history_csv(const RunResult& r) {
  std::string out = "evaluations,filled,coverage,max_fitness,mean_fitness,max_win_rate,qd_score,in_band\n";
  for (const auto& h : r.history) {
    out += std::to_string(h.evaluations) + "," + std::to_string(h.filled) + "," + fmt(h.coverage) + "," +
           fmt(h.max_fitness) + "," + fmt(h.mean_fitness) + "," + fmt(h.max_win_rate) + "," + fmt(h.qd_score) +
           "," + std::to_string(h.in_band) + "\n";
  }
  return out;
}

std::string heatcube_html(const Archive& a, const EvoConfig& c, const std::string& title, int best_id) {
  const DescriptorSpace& sp = a.space();
  json::Value d = json::Value::object();
  d["title"] = title;
  d["fitness"] = c.fitness == FitnessMode::WinRate ? "winrate" : "band";
  json::Value band = json::Value::object();
  band["target"] = c.band_target;
  band["lo"] = c.band_lo;
  band["hi"] = c.band_hi;
  d["band"] = band;
  d["bins"] = sp.bins;
  json::Value labels = json::Value::array();
  for (int i : sp.dims) labels.push_back(descriptor_defs()[static_cast<std::size_t>(i)].label);
  d["labels"] = labels;
  d["lo"] = json::Value::Array{sp.lo[0], sp.lo[1], sp.lo[2]};
  d["hi"] = json::Value::Array{sp.hi[0], sp.hi[1], sp.hi[2]};
  d["calibrated"] = sp.calibrated;
  d["best_id"] = best_id;
  json::Value elites = json::Value::array();
  for (const Elite* e : a.elites()) {
    json::Value x = json::Value::object();
    x["id"] = e->id;
    x["cell"] = json::Value::Array{e->cell[0], e->cell[1], e->cell[2]};
    x["fitness"] = e->fitness;
    x["win_rate"] = e->eval.win_rate;
    x["desc"] = json::Value::Array{e->eval.desc[0], e->eval.desc[1], e->eval.desc[2]};
    x["allocation"] = allocation_to_json(e->genome.alloc);
    if (c.evolve_behavior || !e->genome.behavior.rules.empty()) x["rules"] = behavior_to_json(e->genome.behavior).at("rules");
    elites.push_back(x);
  }
  d["elites"] = elites;
  // 避免資料中的 "</" 提前結束 <script>
  std::string data = d.dump();
  for (std::size_t pos = 0; (pos = data.find("</", pos)) != std::string::npos; pos += 3) data.replace(pos, 2, "<\\/");
  std::string html = kHeatcubeHtml;
  const std::string token = "/*__MOHNY_DATA__*/null";
  std::size_t at = html.find(token);
  if (at == std::string::npos) throw std::runtime_error("heat cube 樣板缺少資料標記");
  html.replace(at, token.size(), data);
  return html;
}

void write_run_outputs(const std::string& dir, const EvoConfig& config, const RunResult& r) {
  const EvoConfig c = effective_config(config, r);
  ensure_dir(dir);
  json::Value run = run_to_json(c, r);
  write_text_file(dir + "/archive.json", run.dump(1));
  write_text_file(dir + "/archive.csv", archive_csv(r, c));
  write_text_file(dir + "/history.csv", history_csv(r));
  write_text_file(dir + "/config.json", to_json(c).dump(2));
  json::Value summary = json::Value::object();
  summary["metrics"] = to_json(r.metrics, c);
  summary["evaluations"] = r.evaluations;
  for (const Elite* e : r.archive.elites())
    if (e->id == r.metrics.best_elite_id) summary["best"] = elite_to_json(*e, c, r.final_bots);
  write_text_file(dir + "/summary.json", summary.dump(2));
  write_text_file(dir + "/heatcube.html", heatcube_html(r.archive, c, "Heat cube", r.metrics.best_elite_id));
  write_text_file(dir + "/report.md",
                  description_markdown(describe_archive(r.archive, c, r.final_bots), r.archive, c, r.final_bots));
}

}  // namespace mohny
