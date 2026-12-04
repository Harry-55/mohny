#include "mohny/describe.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>

namespace mohny {

namespace {

const char* kStatLabel[kMaxStats] = {"攻擊距離", "血量", "攻擊力", "敏捷", "防禦力"};
const char* kStatTag[kMaxStats] = {"長射程", "高血量", "高攻擊", "高機動", "重防禦"};

std::string fmt(const char* f, double v) {
  char buf[64];
  std::snprintf(buf, sizeof buf, f, v);
  return buf;
}
std::string pct(double v) { return fmt("%.0f%%", v * 100); }

std::string join(const std::vector<std::string>& xs, const std::string& sep) {
  std::string out;
  for (std::size_t i = 0; i < xs.size(); ++i) out += (i ? sep : "") + xs[i];
  return out;
}

// 描述子在 all_desc 中的位置
struct DescIdx {
  int turns = descriptor_index("turns");
  int dist = descriptor_index("avg_distance");
  int attack = descriptor_index("attack_ratio");
  int move = descriptor_index("move_ratio");
  int defend = descriptor_index("defend_ratio");
};

// 一組平均特徵(elite 或流派中心),用來產生標籤
struct Profile {
  std::array<double, kMaxStats> share{};  // 各項佔總點數比例
  double turns = 0, dist = 0, attack = 0, move = 0, defend = 0;
  double draw_rate = 0;
  double retreat_share = 0;  // 「遠離」規則佔的回合比例
};

std::string alloc_tag(const Profile& p, int n) {
  // 佔比 >= 均分的 1.4 倍視為重點投資;取最高的兩項
  std::vector<int> idx;
  for (int i = 0; i < n; ++i) idx.push_back(i);
  std::sort(idx.begin(), idx.end(), [&](int a, int b) { return p.share[a] > p.share[b]; });
  std::vector<std::string> tags;
  for (int k = 0; k < std::min(2, n); ++k)
    if (p.share[idx[k]] >= 1.4 / n) tags.push_back(kStatTag[idx[k]]);
  return tags.empty() ? "均衡配點" : join(tags, "");
}

std::string distance_tag(double d) {
  if (d <= 1.8) return "貼身";
  if (d <= 3.5) return "近距";
  if (d <= 6.0) return "中距";
  return "遠距";
}

// 標籤分四類:配點型、交戰距離、節奏(可無)、行動傾向(可無)
struct TagSet {
  std::string alloc, distance, tempo, action;
  std::vector<std::string> list() const {
    std::vector<std::string> out{alloc, distance};
    if (!tempo.empty()) out.push_back(tempo);
    if (!action.empty()) out.push_back(action);
    return out;
  }
};

TagSet profile_tags(const Profile& p, int n, const RuleConfig& r) {
  TagSet t;
  t.alloc = alloc_tag(p, n);
  t.distance = distance_tag(p.dist);
  const double turns = p.turns / std::max(1, r.max_turns);
  if (p.draw_rate >= 0.3) t.tempo = "拖延平手";
  else if (turns <= 0.2) t.tempo = "速戰速決";
  else if (turns >= 0.7) t.tempo = "持久戰";
  if (p.defend >= 0.25) t.action = "龜防";
  else if (p.retreat_share >= 0.2 && p.attack >= 0.2) t.action = "風箏";
  else if (p.move >= 0.6) t.action = "游走";
  else if (p.attack >= 0.6) t.action = "猛攻";
  return t;
}

// 流派名稱:成員最常見的配點型與距離;節奏、行動傾向需過半成員都有才列入
std::vector<std::string> school_tags(const std::vector<TagSet>& members) {
  auto mode = [&](auto get, bool need_majority) {
    std::map<std::string, int> cnt;
    for (const auto& m : members)
      if (!get(m).empty()) ++cnt[get(m)];
    std::string best;
    int bc = 0;
    for (const auto& [k, c] : cnt)
      if (c > bc) {
        best = k;
        bc = c;
      }
    return need_majority && bc * 2 <= static_cast<int>(members.size()) ? std::string() : best;
  };
  TagSet t;
  t.alloc = mode([](const TagSet& m) { return m.alloc; }, false);
  t.distance = mode([](const TagSet& m) { return m.distance; }, false);
  t.tempo = mode([](const TagSet& m) { return m.tempo; }, true);
  t.action = mode([](const TagSet& m) { return m.action; }, true);
  return t.list();
}

std::string condition_text(const GeneRule& g) {
  const double t = g.thr;
  if (g.var == "in_opp_range") return g.greater ? "身處對手射程內" : "不在對手射程內";
  if (g.var == "dist_ratio")
    return std::string("與對手距離") + (g.greater ? "超過" : "不到") + "自身射程的 " + pct(t);
  if (g.var == "my_hp_pct") return std::string("自身血量") + (g.greater ? "高於 " : "低於 ") + pct(t);
  if (g.var == "opp_hp_pct") return std::string("對手血量") + (g.greater ? "高於 " : "低於 ") + pct(t);
  return g.var + (g.greater ? " > " : " < ") + fmt("%.2f", t);
}

std::string action_text(const std::string& a) {
  static const std::map<std::string, std::string> m = {
      {"approach", "靠近"}, {"retreat", "遠離"}, {"attack", "攻擊"}, {"defend", "防禦"}, {"approach_attack", "靠近並攻擊"}};
  auto it = m.find(a);
  return it == m.end() ? a : it->second;
}

Profile elite_profile(const Elite& e, const EvoConfig& c, const DescIdx& di) {
  Profile p;
  const int n = c.rules.num_stats();
  for (int i = 0; i < n; ++i) p.share[i] = static_cast<double>(e.genome.alloc[i]) / c.rules.total_points;
  const auto& d = e.eval.all_desc;
  p.turns = d[static_cast<std::size_t>(di.turns)];
  p.dist = d[static_cast<std::size_t>(di.dist)];
  p.attack = d[static_cast<std::size_t>(di.attack)];
  p.move = d[static_cast<std::size_t>(di.move)];
  p.defend = d[static_cast<std::size_t>(di.defend)];
  p.draw_rate = e.eval.games ? static_cast<double>(e.eval.draws) / e.eval.games : 0;
  double total = 0, retreat = 0;
  for (std::size_t i = 0; i < e.eval.rule_fires.size(); ++i) {
    total += e.eval.rule_fires[i];
    if (i < e.genome.behavior.rules.size() && e.genome.behavior.rules[i].action == "retreat")
      retreat += e.eval.rule_fires[i];
  }
  p.retreat_share = total > 0 ? retreat / total : 0;
  return p;
}

std::string behavior_text(const Elite& e) {
  const auto& rules = e.genome.behavior.rules;
  const auto& fires = e.eval.rule_fires;
  double total = 0;
  for (int f : fires) total += f;
  if (rules.empty() || total <= 0) return "行為固定為「靠近並攻擊」";
  std::vector<std::string> parts;
  int dead = 0;
  for (std::size_t i = 0; i < rules.size(); ++i) {
    const double share = fires[i] / total;
    if (fires[i] == 0) ++dead;
    if (share >= 0.05)
      parts.push_back(condition_text(rules[i]) + " 時" + action_text(rules[i].action) + "(" + pct(share) + " 回合)");
  }
  const double def_share = fires.back() / total;
  std::string out = parts.empty() ? "" : "常用規則:" + join(parts, ";");
  if (def_share >= 0.05) out += (out.empty() ? "" : ";") + std::string("其餘時間靠近並攻擊(") + pct(def_share) + " 回合)";
  if (out.empty()) out = "各規則觸發都很分散";
  if (dead) out += ";另有 " + std::to_string(dead) + " 條規則從未觸發";
  return out;
}

std::string matchup_text(const Elite& e, const std::vector<BotSpec>& bots) {
  std::vector<std::pair<double, std::string>> strong, weak;
  for (std::size_t b = 0; b < e.eval.per_bot_win_rate.size() && b < bots.size(); ++b) {
    const double w = e.eval.per_bot_win_rate[b];
    if (w >= 0.7) strong.push_back({w, bots[b].name});
    if (w <= 0.3) weak.push_back({w, bots[b].name});
  }
  std::sort(strong.begin(), strong.end(), [](auto& a, auto& b) { return a.first > b.first; });
  std::sort(weak.begin(), weak.end(), [](auto& a, auto& b) { return a.first < b.first; });
  auto list = [](const std::vector<std::pair<double, std::string>>& xs) {
    std::vector<std::string> out;
    for (std::size_t i = 0; i < xs.size() && i < 3; ++i) out.push_back(xs[i].second + " " + pct(xs[i].first));
    return join(out, "、");
  };
  std::vector<std::string> parts;
  if (!strong.empty()) parts.push_back("擅長對付 " + list(strong));
  if (!weak.empty()) parts.push_back("苦手 " + list(weak));
  return parts.empty() ? "對各 bot 勝率差距不大" : join(parts, ";");
}

std::string elite_description(const Elite& e, const EvoConfig& c, const std::vector<BotSpec>& bots,
                              const Profile& p, const std::vector<std::string>& tags) {
  const int n = c.rules.num_stats();
  const Stats s = to_stats(e.genome.alloc, c.rules);
  std::vector<std::string> alloc;
  for (int i = 0; i < n; ++i) alloc.push_back(kStatLabel[i] + std::string(" ") + std::to_string(e.genome.alloc[i]));
  std::string out = tags[0] + "(" + join(alloc, "/") + ";實際射程 " + fmt("%.1f", s.range) + " 格、血量 " +
                    fmt("%.0f", s.max_hp) + "、攻擊 " + fmt("%.1f", s.atk) + "、移動 " + fmt("%.1f", s.agi) + " 格)。";
  out += behavior_text(e) + "。";
  out += "戰鬥平均 " + fmt("%.1f", p.turns) + " 回合、雙方平均距離 " + fmt("%.1f", p.dist) + " 格,行動比例 攻擊 " +
         pct(p.attack) + "/移動 " + pct(p.move) + "/防禦 " + pct(p.defend) + "。";
  out += "對 bot 群勝率 " + pct(e.eval.win_rate) + "(" + std::to_string(e.eval.wins) + " 勝 " +
         std::to_string(e.eval.draws) + " 平 " + std::to_string(e.eval.losses) + " 敗)," + matchup_text(e, bots) + "。";
  return out;
}

// ---------------------------------------------------------------- 分群

using Vec = std::vector<double>;

double dist2(const Vec& a, const Vec& b) {
  double s = 0;
  for (std::size_t i = 0; i < a.size(); ++i) s += (a[i] - b[i]) * (a[i] - b[i]);
  return s;
}

struct KMeans {
  std::vector<int> label;
  std::vector<Vec> centers;
  double sse = 0;
};

KMeans kmeans(const std::vector<Vec>& x, int k, std::uint64_t seed) {
  const std::size_t n = x.size();
  Rng rng(seed);
  KMeans km;
  // k-means++ 初始化
  km.centers.push_back(x[static_cast<std::size_t>(rng.uniform_int(static_cast<int>(n)))]);
  std::vector<double> d(n);
  while (static_cast<int>(km.centers.size()) < k) {
    double total = 0;
    for (std::size_t i = 0; i < n; ++i) {
      d[i] = std::numeric_limits<double>::max();
      for (const auto& cc : km.centers) d[i] = std::min(d[i], dist2(x[i], cc));
      total += d[i];
    }
    if (total <= 0) break;
    double r = rng.uniform() * total;
    std::size_t pick = n - 1;
    for (std::size_t i = 0; i < n; ++i) {
      r -= d[i];
      if (r <= 0) {
        pick = i;
        break;
      }
    }
    km.centers.push_back(x[pick]);
  }
  km.label.assign(n, 0);
  for (int iter = 0; iter < 100; ++iter) {
    bool changed = false;
    for (std::size_t i = 0; i < n; ++i) {
      int best = 0;
      double bd = std::numeric_limits<double>::max();
      for (std::size_t c = 0; c < km.centers.size(); ++c) {
        double dd = dist2(x[i], km.centers[c]);
        if (dd < bd) {
          bd = dd;
          best = static_cast<int>(c);
        }
      }
      if (km.label[i] != best) changed = true;
      km.label[i] = best;
    }
    std::vector<Vec> sum(km.centers.size(), Vec(x[0].size(), 0.0));
    std::vector<int> cnt(km.centers.size(), 0);
    for (std::size_t i = 0; i < n; ++i) {
      ++cnt[static_cast<std::size_t>(km.label[i])];
      for (std::size_t j = 0; j < x[i].size(); ++j) sum[static_cast<std::size_t>(km.label[i])][j] += x[i][j];
    }
    for (std::size_t c = 0; c < km.centers.size(); ++c)
      if (cnt[c] > 0)
        for (std::size_t j = 0; j < sum[c].size(); ++j) km.centers[c][j] = sum[c][j] / cnt[c];
    if (!changed && iter > 0) break;  // 第 0 輪的標籤是初始值,至少更新一次中心
  }
  km.sse = 0;
  for (std::size_t i = 0; i < n; ++i) km.sse += dist2(x[i], km.centers[static_cast<std::size_t>(km.label[i])]);
  return km;
}

double silhouette(const std::vector<Vec>& x, const std::vector<int>& label, int k) {
  const std::size_t n = x.size();
  double total = 0;
  for (std::size_t i = 0; i < n; ++i) {
    std::vector<double> sum(static_cast<std::size_t>(k), 0.0);
    std::vector<int> cnt(static_cast<std::size_t>(k), 0);
    for (std::size_t j = 0; j < n; ++j) {
      if (i == j) continue;
      sum[static_cast<std::size_t>(label[j])] += std::sqrt(dist2(x[i], x[j]));
      ++cnt[static_cast<std::size_t>(label[j])];
    }
    const int own = label[i];
    if (cnt[static_cast<std::size_t>(own)] == 0) continue;  // 單獨成群:輪廓係數記為 0
    const double a = sum[static_cast<std::size_t>(own)] / cnt[static_cast<std::size_t>(own)];
    double b = std::numeric_limits<double>::max();
    for (int c = 0; c < k; ++c)
      if (c != own && cnt[static_cast<std::size_t>(c)] > 0) b = std::min(b, sum[static_cast<std::size_t>(c)] / cnt[static_cast<std::size_t>(c)]);
    if (b == std::numeric_limits<double>::max()) continue;
    total += (b - a) / std::max(a, b);
  }
  return total / static_cast<double>(n);
}

// 分群用的特徵:名稱、取值(原單位)、權重
struct Feature {
  std::string label;
  bool is_ratio = false;  // 顯示為百分比
  bool is_points = false;  // 配點比例 → 顯示為點數差
  double weight = 1.0;
  std::vector<double> v;  // 每個 elite 的值
};

}  // namespace

ArchiveDescription describe_archive(const Archive& archive, const EvoConfig& c, const std::vector<BotSpec>& bots) {
  ArchiveDescription out;
  const auto el = archive.elites();
  const std::size_t n = el.size();
  const int ns = c.rules.num_stats();
  const DescIdx di;
  std::vector<Profile> profiles;
  std::vector<TagSet> tagsets;
  for (const Elite* e : el) {
    Profile p = elite_profile(*e, c, di);
    EliteProfile ep;
    ep.elite_id = e->id;
    tagsets.push_back(profile_tags(p, ns, c.rules));
    ep.tags = tagsets.back().list();
    ep.description = elite_description(*e, c, bots, p, ep.tags);
    out.elites.push_back(ep);
    profiles.push_back(p);
  }
  if (n == 0) {
    out.overview = "Archive 是空的。";
    return out;
  }

  // ---- 特徵(原單位)
  std::vector<Feature> feats;
  for (int i = 0; i < ns; ++i) {
    Feature f{kStatLabel[i], false, true, 1.0, {}};
    for (const auto& p : profiles) f.v.push_back(p.share[i]);
    feats.push_back(f);
  }
  auto add_desc = [&](const std::string& label, bool ratio, auto get) {
    Feature f{label, ratio, false, 1.0, {}};
    for (const auto& p : profiles) f.v.push_back(get(p));
    feats.push_back(f);
  };
  add_desc("對戰回合數", false, [](const Profile& p) { return p.turns; });
  add_desc("平均雙方距離", false, [](const Profile& p) { return p.dist; });
  add_desc("攻擊行動比例", true, [](const Profile& p) { return p.attack; });
  add_desc("移動行動比例", true, [](const Profile& p) { return p.move; });
  add_desc("防禦行動比例", true, [](const Profile& p) { return p.defend; });
  const std::size_t nb = std::min(bots.size(), el[0]->eval.per_bot_win_rate.size());
  for (std::size_t b = 0; b < nb; ++b) {
    Feature f{"對" + bots[b].name + "勝率", true, false, 0.7, {}};
    for (const Elite* e : el) f.v.push_back(e->eval.per_bot_win_rate[b]);
    feats.push_back(f);
  }
  std::vector<double> mean(feats.size(), 0), sd(feats.size(), 0);
  for (std::size_t j = 0; j < feats.size(); ++j) {
    for (double v : feats[j].v) mean[j] += v;
    mean[j] /= static_cast<double>(n);
    for (double v : feats[j].v) sd[j] += (v - mean[j]) * (v - mean[j]);
    sd[j] = std::sqrt(sd[j] / static_cast<double>(n));
  }
  std::vector<Vec> x(n, Vec(feats.size(), 0.0));
  for (std::size_t i = 0; i < n; ++i)
    for (std::size_t j = 0; j < feats.size(); ++j)
      x[i][j] = sd[j] > 1e-9 ? feats[j].weight * (feats[j].v[i] - mean[j]) / sd[j] : 0.0;

  // ---- k 在 2~6 間取平均輪廓係數最高者;elite 太少或分群不明顯時視為單一流派
  std::vector<int> label(n, 0);
  int k_best = 1;
  if (n >= 8) {
    double best_s = 0.1;  // 低於此值視為分群不明顯
    const int k_max = std::min<int>(6, static_cast<int>(n / 4));
    for (int k = 2; k <= k_max; ++k) {
      KMeans best_km;
      best_km.sse = std::numeric_limits<double>::max();
      for (int restart = 0; restart < 4; ++restart) {
        KMeans km = kmeans(x, k, mix_seed({0x5C4001, static_cast<std::uint64_t>(k), static_cast<std::uint64_t>(restart)}));
        if (km.sse < best_km.sse) best_km = km;
      }
      const double s = silhouette(x, best_km.label, k);
      if (s > best_s) {
        best_s = s;
        k_best = k;
        label = best_km.label;
      }
    }
    if (k_best > 1) out.silhouette = best_s;
  }

  // ---- 流派:依人數排序編號
  std::vector<int> order(static_cast<std::size_t>(k_best));
  std::vector<int> size(static_cast<std::size_t>(k_best), 0);
  for (int l : label) ++size[static_cast<std::size_t>(l)];
  for (int k = 0; k < k_best; ++k) order[static_cast<std::size_t>(k)] = k;
  std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return size[static_cast<std::size_t>(a)] > size[static_cast<std::size_t>(b)]; });
  std::vector<int> rank(static_cast<std::size_t>(k_best));
  for (int r = 0; r < k_best; ++r) rank[static_cast<std::size_t>(order[static_cast<std::size_t>(r)])] = r;

  std::map<std::string, int> name_count;
  for (int r = 0; r < k_best; ++r) {
    const int k = order[static_cast<std::size_t>(r)];
    School s;
    s.id = r + 1;
    std::vector<TagSet> member_tags;
    double fit_sum = 0, wr_sum = 0, best_fit = -std::numeric_limits<double>::max();
    std::vector<double> fmean(feats.size(), 0.0);
    int cnt = 0;
    for (std::size_t i = 0; i < n; ++i) {
      if (label[i] != k) continue;
      ++cnt;
      const Elite* e = el[i];
      s.members.push_back(e->id);
      out.elites[i].school = s.id;
      fit_sum += e->fitness;
      wr_sum += e->eval.win_rate;
      s.max_win_rate = std::max(s.max_win_rate, e->eval.win_rate);
      if (e->fitness > best_fit) {
        best_fit = e->fitness;
        s.representative = e->id;
      }
      member_tags.push_back(tagsets[i]);
      for (std::size_t j = 0; j < feats.size(); ++j) fmean[j] += feats[j].v[i];
    }
    for (auto& v : fmean) v /= cnt;
    s.mean_fitness = fit_sum / cnt;
    s.mean_win_rate = wr_sum / cnt;
    s.tags = school_tags(member_tags);
    s.name = join(std::vector<std::string>(s.tags.begin(), s.tags.begin() + std::min<std::size_t>(3, s.tags.size())), "・");
    if (int dup = ++name_count[s.name]; dup > 1) s.name += "(" + std::to_string(dup) + ")";

    // 與整體相比最突出的特徵(標準化差 >= 0.5,取前 4 項)
    if (k_best > 1) {
      std::vector<std::pair<double, std::size_t>> z;
      for (std::size_t j = 0; j < feats.size(); ++j)
        if (sd[j] > 1e-9) z.push_back({(fmean[j] - mean[j]) / sd[j], j});
      std::sort(z.begin(), z.end(), [](auto& a, auto& b) { return std::fabs(a.first) > std::fabs(b.first); });
      for (std::size_t t = 0; t < z.size() && s.traits.size() < 4; ++t) {
        if (std::fabs(z[t].first) < 0.5) break;
        const Feature& f = feats[z[t].second];
        const double v = fmean[z[t].second], m = mean[z[t].second];
        if (f.is_points) {
          const double diff = (v - m) * c.rules.total_points;
          s.traits.push_back(f.label + (diff > 0 ? "多 " : "少 ") + fmt("%.1f", std::fabs(diff)) + " 點(平均 " +
                             fmt("%.1f", v * c.rules.total_points) + " 點)");
        } else if (f.is_ratio) {
          s.traits.push_back(f.label + " " + pct(v) + "(整體 " + pct(m) + ")");
        } else {
          s.traits.push_back(f.label + " " + fmt("%.1f", v) + "(整體 " + fmt("%.1f", m) + ")");
        }
      }
    }
    s.summary = std::to_string(cnt) + " 個 elite,平均勝率 " + pct(s.mean_win_rate) + "(最高 " + pct(s.max_win_rate) +
                ")。" + (s.traits.empty() ? "" : "與整體相比:" + join(s.traits, ";") + "。");
    out.schools.push_back(s);
  }

  // ---- 概況
  const School* strongest = &out.schools[0];
  for (const auto& s : out.schools)
    if (s.mean_win_rate > strongest->mean_win_rate) strongest = &s;
  out.overview = "Archive 共 " + std::to_string(n) + " 個 elite";
  if (k_best == 1) {
    out.overview += n >= 8 ? ",行為特徵沒有明顯分群,視為單一流派。" : ",數量太少,不分群。";
  } else {
    out.overview += ",自動分成 " + std::to_string(k_best) + " 個流派(輪廓係數 " + fmt("%.2f", out.silhouette) +
                    ",越接近 1 越分明)。平均勝率最高的是「" + strongest->name + "」(" + pct(strongest->mean_win_rate) +
                    ")。";
  }
  if (c.fitness == FitnessMode::Band) {
    std::vector<int> in(static_cast<std::size_t>(k_best), 0);
    int total = 0;
    for (std::size_t i = 0; i < n; ++i)
      if (el[i]->eval.win_rate >= c.band_lo && el[i]->eval.win_rate <= c.band_hi) {
        ++in[static_cast<std::size_t>(rank[static_cast<std::size_t>(label[i])])];
        ++total;
      }
    out.overview += "勝率落在 " + pct(c.band_lo) + "~" + pct(c.band_hi) + " 的 elite 有 " + std::to_string(total) + " 個";
    if (total > 0 && k_best > 1) {
      std::vector<std::string> parts;
      for (int r = 0; r < k_best; ++r)
        if (in[static_cast<std::size_t>(r)] > 0)
          parts.push_back("「" + out.schools[static_cast<std::size_t>(r)].name + "」" + std::to_string(in[static_cast<std::size_t>(r)]) + " 個");
      out.overview += ",分布在" + join(parts, "、");
    }
    out.overview += "。";
  }
  return out;
}

json::Value to_json(const ArchiveDescription& d) {
  json::Value v = json::Value::object();
  v["overview"] = d.overview;
  v["silhouette"] = d.silhouette;
  json::Value schools = json::Value::array();
  for (const auto& s : d.schools) {
    json::Value sj = json::Value::object();
    sj["id"] = s.id;
    sj["name"] = s.name;
    json::Value tags = json::Value::array(), members = json::Value::array(), traits = json::Value::array();
    for (const auto& t : s.tags) tags.push_back(t);
    for (int m : s.members) members.push_back(m);
    for (const auto& t : s.traits) traits.push_back(t);
    sj["tags"] = tags;
    sj["size"] = static_cast<int>(s.members.size());
    sj["members"] = members;
    sj["representative"] = s.representative;
    sj["mean_win_rate"] = s.mean_win_rate;
    sj["max_win_rate"] = s.max_win_rate;
    sj["mean_fitness"] = s.mean_fitness;
    sj["traits"] = traits;
    sj["summary"] = s.summary;
    schools.push_back(sj);
  }
  v["schools"] = schools;
  return v;
}

std::string description_markdown(const ArchiveDescription& d, const Archive& archive, const EvoConfig& c,
                                 const std::vector<BotSpec>& bots) {
  (void)bots;
  const auto el = archive.elites();
  std::map<int, const Elite*> by_id;
  for (const Elite* e : el) by_id[e->id] = e;
  std::map<int, const EliteProfile*> prof;
  for (const auto& p : d.elites) prof[p.elite_id] = &p;

  std::string md = "# Archive 分析報告\n\n";
  md += std::string("- 階段:") + (c.fitness == FitnessMode::Band ? "二(fitness = −|勝率 − 目標|)" : "一(fitness = 勝率)") + "\n";
  md += "- 覆蓋率:" + pct(archive.coverage()) + "(" + std::to_string(archive.filled()) + " / " +
        std::to_string(archive.space().total_cells()) + " 格)\n\n";
  md += d.overview + "\n\n## 流派\n\n";
  for (const auto& s : d.schools) {
    md += "### 流派 " + std::to_string(s.id) + ":" + s.name + "\n\n" + s.summary + "\n\n";
    if (auto it = prof.find(s.representative); it != prof.end())
      md += "代表 Elite #" + std::to_string(s.representative) + ":" + it->second->description + "\n\n";
    std::vector<std::string> ids;
    for (int m : s.members) ids.push_back("#" + std::to_string(m));
    md += "成員:" + join(ids, " ") + "\n\n";
  }
  md += "## 全部 elite(依 fitness 排序)\n\n| # | 流派 | 勝率 | fitness | 標籤 | 描述 |\n| --- | --- | --- | --- | --- | --- |\n";
  std::vector<const EliteProfile*> list;
  for (const auto& p : d.elites) list.push_back(&p);
  std::stable_sort(list.begin(), list.end(), [&](const EliteProfile* a, const EliteProfile* b) {
    return by_id[a->elite_id]->fitness > by_id[b->elite_id]->fitness;
  });
  for (const EliteProfile* p : list) {
    const Elite* e = by_id[p->elite_id];
    std::string desc = p->description;
    for (std::size_t pos = 0; (pos = desc.find('|', pos)) != std::string::npos; pos += 2) desc.replace(pos, 1, "\\|");
    md += "| " + std::to_string(e->id) + " | " + std::to_string(p->school) + " | " + pct(e->eval.win_rate) + " | " +
          fmt("%.3f", e->fitness) + " | " + join(p->tags, "、") + " | " + desc + " |\n";
  }
  return md;
}

}  // namespace mohny
