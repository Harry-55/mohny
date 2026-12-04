"""後端整合測試:啟動真實伺服器(暫存資料夾),透過 HTTP 呼叫 API。
需要先建置 build/mohny。執行:python3 -m unittest discover -s server -v
"""

import json
import tempfile
import threading
import time
import unittest
import urllib.error
import urllib.request
from pathlib import Path

import os
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
os.environ.setdefault("MOHNY_QUIET", "1")

import app as mohny_app  # noqa: E402

BIN = mohny_app.ROOT / "build" / "mohny"


@unittest.skipUnless(BIN.exists(), "需要先建置 build/mohny")
class ApiTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.server = mohny_app.make_server("127.0.0.1", 0, Path(cls.tmp.name), BIN)
        cls.base = f"http://127.0.0.1:{cls.server.server_address[1]}"
        threading.Thread(target=cls.server.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()
        cls.server.server_close()
        cls.tmp.cleanup()

    def req(self, method, path, body=None, expect=200):
        data = json.dumps(body).encode() if body is not None else None
        r = urllib.request.Request(self.base + path, data=data, method=method,
                                   headers={"Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(r) as resp:
                status, raw = resp.status, resp.read()
        except urllib.error.HTTPError as e:
            with e:
                status, raw = e.code, e.read()
        self.assertEqual(status, expect, raw[:500])
        ctype = resp.headers.get("Content-Type", "") if status == 200 else "application/json"
        return json.loads(raw) if "json" in ctype else raw

    def wait_run(self, run_id, timeout=60):
        end = time.time() + timeout
        while time.time() < end:
            run = self.req("GET", f"/api/runs/{run_id}")
            if run["status"] in ("done", "failed", "cancelled"):
                return run
            time.sleep(0.1)
        self.fail("執行逾時")

    def test_info_and_static(self):
        info = self.req("GET", "/api/info")
        self.assertEqual([b["id"] for b in info["bots"]],
                         ["warrior", "archer", "tank", "glass_cannon", "assassin", "novice"])
        self.assertEqual(info["gene"]["max_rules"], 6)
        self.assertEqual(len(info["descriptors"]), 6)
        html = self.req("GET", "/")
        self.assertIn(b"<html", html)
        self.req("GET", "/../server/app.py", expect=404)

    def test_bot_crud_and_validation(self):
        bad = self.req("POST", "/api/bots", {"name": "x", "allocation": [10, 10, 10, 11], "rules": [{"do": "attack"}]}, 400)
        self.assertIn("40", bad["error"])
        bad = self.req("POST", "/api/bots", {"name": "x", "allocation": [10, 10, 10, 10], "rules": [{"do": "fly"}]}, 400)
        self.assertIn("fly", bad["error"])
        bot = self.req("POST", "/api/bots", {
            "name": "測試貼臉", "description": "d", "allocation": {"range": 3, "hp": 15, "atk": 12, "agi": 10},
            "rules": [{"if": [{"var": "in_my_range", "op": "==", "value": 1}], "do": "attack"}, {"do": "approach"}]})
        self.assertTrue(bot["id"].startswith("u_"))
        self.assertEqual(bot["name"], "測試貼臉")
        bots = self.req("GET", "/api/bots")
        self.assertIn(bot["id"], [b["id"] for b in bots])
        upd = self.req("PUT", f"/api/bots/{bot['id']}", dict(bot, name="改名"))
        self.assertEqual(upd["name"], "改名")
        self.req("PUT", "/api/bots/warrior", dict(bot), 400)
        self.req("DELETE", f"/api/bots/{bot['id']}")
        self.req("GET", f"/api/bots/{bot['id']}", expect=404)

    BEHAVIOR = {"rules": [{"var": "my_hp_pct", "greater": False, "thr": 0.3, "do": "retreat"},
                          {"var": "in_opp_range", "greater": True, "thr": 0.5, "do": "attack"}]}

    def test_battle_replay_and_evaluate(self):
        enemy = {"allocation": [8, 12, 12, 8], "behavior": self.BEHAVIOR}
        res = self.req("POST", "/api/battles", {"enemy": enemy, "player": "archer", "seed": "123"})
        battle = res["battle"]
        self.assertGreater(len(battle["turns"]), 0)
        self.assertEqual(battle["result"]["turns"], len(battle["turns"]))
        self.assertEqual(len(battle["setup"]["enemy"]["behavior"]["rules"]), 2)
        self.assertEqual(sum(battle["result"]["rule_fires"][1]), battle["result"]["turns"])
        self.assertTrue(all(t["rule"][1] >= 0 for t in battle["turns"]))
        again = self.req("POST", "/api/battles", {"enemy": enemy, "player": "archer", "seed": "123", "save": False})
        self.assertEqual(again["battle"]["turns"], battle["turns"])  # 同種子可重現
        self.assertIsNone(again["id"])
        got = self.req("GET", f"/api/battles/{res['id']}")
        self.assertEqual(got["battle"]["result"], battle["result"])
        self.assertIn(res["id"], [b["id"] for b in self.req("GET", "/api/battles")])
        ev = self.req("POST", "/api/evaluate", {"enemy": {"allocation": [8, 12, 12, 8]}, "matches": 3, "seed": 1})
        self.assertEqual(ev["games"], 18)
        self.assertEqual(ev["rule_fires"][0], ev["descriptors"]["turns"] * 18)  # 無規則:每回合都是預設動作
        self.req("POST", "/api/battles", {"enemy": {"allocation": [1, 1, 1, 1]}, "player": "archer"}, 400)
        self.req("POST", "/api/battles", {"enemy": {"allocation": [10, 10, 10, 10], "behavior": {"rules": [
            {"var": "turn", "thr": 0.5, "do": "attack"}]}}, "player": "archer"}, 400)

    def test_matchups_and_behavior_validation(self):
        m = self.req("POST", "/api/matchups", {"bots": ["warrior", "archer", "tank"], "matches": 4})
        self.assertEqual(m["ids"], ["warrior", "archer", "tank"])
        self.assertEqual(len(m["matrix"]), 3)
        for a in range(3):
            for b in range(3):
                self.assertAlmostEqual(m["matrix"][a][b] + m["matrix"][b][a], 1.0, places=9)
        ok = self.req("POST", "/api/behavior/validate", {"behavior": self.BEHAVIOR})
        self.assertTrue(ok["ok"])
        bad = self.req("POST", "/api/behavior/validate", {"behavior": {"rules": [{"var": "x", "thr": 0.1, "do": "attack"}]}})
        self.assertFalse(bad["ok"])

    def test_play_session(self):
        s = self.req("POST", "/api/play", {"enemy": {"allocation": [10, 10, 10, 10], "behavior": self.BEHAVIOR},
                                           "player_allocation": [3, 20, 10, 7], "seed": "9"})
        self.assertFalse(s["over"])
        self.assertTrue(s["reachable"])
        turns = 0
        while not s["over"] and turns < 60:
            dist = s["state"]["distance"]
            if dist <= s["state"]["units"][0]["stats"]["range"]:
                action = {"type": "attack"}
            else:
                ox, oy = s["state"]["units"][1]["pos"]
                best = min(s["reachable"], key=lambda c: (c[0] - ox) ** 2 + (c[1] - oy) ** 2)
                action = {"type": "move", "to": best}
            s = self.req("POST", f"/api/play/{s['id']}/action", {"action": action})
            turns += 1
        self.assertTrue(s["over"])
        self.assertIsNotNone(s["battle_id"])
        saved = self.req("GET", f"/api/battles/{s['battle_id']}")
        self.assertEqual(saved["source"], "play")
        self.assertEqual(len(saved["battle"]["turns"]), turns)
        self.assertEqual(saved["battle"]["setup"]["enemy"]["behavior"]["rules"], s["setup"]["enemy"]["behavior"]["rules"])
        self.assertEqual(sum(saved["battle"]["result"]["rule_fires"][1]), turns)
        self.req("POST", f"/api/play/{s['id']}/action", {"action": {"type": "defend"}}, 400)

    def test_evolve_run(self):
        bot = self.req("POST", "/api/bots", {"name": "自訂", "allocation": [10, 10, 10, 10], "rules": [{"do": "approach"}]})
        run = self.req("POST", "/api/runs", {"kind": "evolve", "name": "小測試", "config": {
            "phase": 2, "genes": ["allocation", "behavior"], "bots": ["warrior", bot["id"]],
            "init_size": 10, "iterations": 20, "matches": 2, "seed": 3}})
        run = self.wait_run(run["id"])
        self.assertEqual(run["status"], "done", run.get("error"))
        self.assertIn("archive.json", run["files"])
        archive = self.req("GET", f"/api/runs/{run['id']}/archive")
        self.assertGreater(len(archive["elites"]), 0)
        self.assertEqual(archive["bots"][1]["name"], "自訂")
        self.assertIn("behavior", archive["elites"][0])
        self.assertTrue(archive["elites"][0]["description"])
        self.assertGreaterEqual(len(archive["analysis"]["schools"]), 1)
        self.assertIn("report.md", run["files"])
        cube = self.req("GET", f"/api/runs/{run['id']}/files/heatcube.html")
        self.assertIn(b"const DATA = {", cube)
        self.req("GET", f"/api/runs/{run['id']}/files/../../mohny.db", expect=404)
        self.req("DELETE", f"/api/runs/{run['id']}")
        self.req("GET", f"/api/runs/{run['id']}", expect=404)

    def test_balance_run_and_failure(self):
        run = self.req("POST", "/api/runs", {"kind": "balance", "config": {
            "evolve": {"init_size": 5, "iterations": 5, "matches": 1}, "outer_iterations": 2,
            "tune": {"hp": [2, 10]}}})
        run = self.wait_run(run["id"])
        self.assertEqual(run["status"], "done", run.get("error"))
        self.assertIn("balance", run)
        self.req("GET", f"/api/runs/{run['id']}/archive?version=v1")
        bal = self.req("GET", f"/api/runs/{run['id']}/balance")
        self.assertEqual(len(bal["steps"]), 2)
        self.assertEqual(bal["method"], "equalize")
        self.assertIn("point_values", bal["steps"][0])
        self.assertIn("unfixable", bal)
        bad = self.req("POST", "/api/runs", {"kind": "evolve", "config": {"bots": ["warrior"], "matches": 0}})
        bad = self.wait_run(bad["id"])
        self.assertEqual(bad["status"], "failed")
        self.assertIn("matches", bad["error"])

    def test_rules_and_point_values(self):
        state = self.req("GET", "/api/rules")
        self.assertFalse(state["custom"])
        self.assertEqual(state["rules"]["per_point"]["hp"], 5)
        try:
            self.req("PUT", "/api/rules", {"rules": {"total_points": "x"}}, 400)
            state = self.req("PUT", "/api/rules", {"rules": {"per_point": {"hp": 2.5, "agi": 1.2}},
                                                     "source": {"run": "r_x", "label": "測試"}})
            self.assertTrue(state["custom"])
            self.assertEqual(state["rules"]["per_point"]["hp"], 2.5)
            self.assertEqual(state["rules"]["per_point"]["range"], 0.5)  # 未指定的項目補預設值
            self.assertEqual(state["source"]["label"], "測試")
            # 套用後:預設設定、戰鬥、試玩都改用目前換算
            info = self.req("GET", "/api/info")
            self.assertEqual(info["rules"]["per_point"]["hp"], 2.5)
            self.assertEqual(info["default_evolve"]["rules"]["per_point"]["agi"], 1.2)
            b = self.req("POST", "/api/battles", {"enemy": {"allocation": [10, 10, 10, 10]}, "player": "warrior",
                                                  "seed": "1", "save": False})
            self.assertEqual(b["battle"]["rules"]["per_point"]["hp"], 2.5)
            pv = self.req("POST", "/api/point-values", {"samples": 40, "matches": 1})
            self.assertEqual(pv["rules"]["per_point"]["hp"], 2.5)
            self.assertEqual(set(pv["values"]), {"range", "hp", "atk", "agi"})
            self.req("POST", "/api/point-values", {"samples": 2}, 400)
        finally:
            state = self.req("DELETE", "/api/rules")
        self.assertFalse(state["custom"])
        self.assertEqual(self.req("GET", "/api/info")["rules"]["per_point"]["hp"], 5)


if __name__ == "__main__":
    unittest.main()
