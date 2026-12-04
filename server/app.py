"""mohny 後端:儲存演化結果、bot、戰鬥紀錄與試玩對局,並呼叫 C++ 的 mohny CLI。

只用 Python 標準函式庫。啟動:
    python3 server/app.py [--host 127.0.0.1] [--port 8000] [--data data] [--bin build/mohny]
"""

from __future__ import annotations

import argparse
import json
import mimetypes
import os
import queue
import re
import secrets
import shutil
import signal
import sqlite3
import subprocess
import threading
import time
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any
from urllib.parse import parse_qs, urlparse

ROOT = Path(__file__).resolve().parent.parent
WEB_DIR = ROOT / "web"
BUILTIN_BOT_IDS = ("warrior", "archer", "tank", "glass_cannon", "assassin", "novice")
MAX_BODY = 4 * 1024 * 1024


class ApiError(Exception):
    def __init__(self, status: int, message: str):
        super().__init__(message)
        self.status = status
        self.message = message


def now() -> float:
    return time.time()


def new_id(prefix: str) -> str:
    return f"{prefix}{time.strftime('%Y%m%d%H%M%S')}_{secrets.token_hex(3)}"


class Store:
    """SQLite 儲存:bot、執行紀錄、戰鬥紀錄、試玩對局。大型輸出(archive 等)放在 runs/<id>/。"""

    def __init__(self, data_dir: Path):
        self.data_dir = data_dir
        self.runs_dir = data_dir / "runs"
        self.runs_dir.mkdir(parents=True, exist_ok=True)
        self._lock = threading.Lock()
        self.db = sqlite3.connect(data_dir / "mohny.db", check_same_thread=False)
        self.db.row_factory = sqlite3.Row
        self.db.executescript(
            """
            CREATE TABLE IF NOT EXISTS bots (
              id TEXT PRIMARY KEY, name TEXT NOT NULL, description TEXT, spec TEXT NOT NULL,
              created_at REAL, updated_at REAL);
            CREATE TABLE IF NOT EXISTS runs (
              id TEXT PRIMARY KEY, kind TEXT NOT NULL, name TEXT, status TEXT NOT NULL,
              config TEXT NOT NULL, error TEXT, created_at REAL, started_at REAL, finished_at REAL);
            CREATE TABLE IF NOT EXISTS battles (
              id TEXT PRIMARY KEY, source TEXT, title TEXT, summary TEXT, data TEXT NOT NULL, created_at REAL);
            CREATE TABLE IF NOT EXISTS settings (key TEXT PRIMARY KEY, value TEXT NOT NULL, updated_at REAL);
            CREATE TABLE IF NOT EXISTS play_sessions (
              id TEXT PRIMARY KEY, setup TEXT NOT NULL, state TEXT NOT NULL, turns TEXT NOT NULL,
              reachable TEXT NOT NULL DEFAULT '[]', over INTEGER NOT NULL DEFAULT 0, battle_id TEXT,
              created_at REAL, updated_at REAL);
            """
        )
        self.db.commit()

    def execute(self, sql: str, args: tuple = ()) -> list[sqlite3.Row]:
        with self._lock:
            cur = self.db.execute(sql, args)
            rows = cur.fetchall()
            self.db.commit()
            return rows

    def one(self, sql: str, args: tuple = ()) -> sqlite3.Row | None:
        rows = self.execute(sql, args)
        return rows[0] if rows else None


class Cli:
    """呼叫 mohny 執行檔。"""

    def __init__(self, binary: Path):
        self.binary = binary
        self._info: dict[str, dict] = {}

    def check(self) -> None:
        if not self.binary.exists():
            raise SystemExit(
                f"找不到 mohny 執行檔:{self.binary}\n請先建置:cmake -S . -B build -G Ninja && cmake --build build"
            )

    def call(self, command: str, payload: Any = None, timeout: float = 120, args: tuple = ()) -> Any:
        proc = subprocess.run(
            [str(self.binary), command, *args],
            input=json.dumps(payload, ensure_ascii=False) if payload is not None else "",
            capture_output=True,
            text=True,
            timeout=timeout,
        )
        if proc.returncode != 0:
            msg = proc.stderr.strip().removeprefix("錯誤:") or f"mohny {command} 失敗"
            raise ApiError(400, msg)
        return json.loads(proc.stdout)

    def info(self, rules: dict | None = None) -> dict:
        """內建 bot、DSL、預設設定;rules 不為 None 時以該規則產生(例如目前套用的換算)。"""
        key = json.dumps(rules, sort_keys=True) if rules else ""
        if key not in self._info:
            self._info[key] = self.call("info", {"rules": rules}, args=("--stdin",)) if rules else self.call("info")
        return self._info[key]


class RunWorker:
    """依序在背景執行演化/平衡(每次一個,各自已用上全部執行緒)。"""

    def __init__(self, store: Store, cli: Cli):
        self.store = store
        self.cli = cli
        self.queue: queue.Queue[str] = queue.Queue()
        self.current: tuple[str, subprocess.Popen] | None = None
        self.cancelled: set[str] = set()
        self._lock = threading.Lock()
        self._recover()
        threading.Thread(target=self._loop, daemon=True).start()

    def _recover(self) -> None:
        # 伺服器重啟:之前執行中的工作若已寫完結果就標為完成,否則標為中斷;排隊中的重新排入
        for row in self.store.execute("SELECT id, status FROM runs WHERE status IN ('running','queued') ORDER BY created_at"):
            if row["status"] == "queued":
                self.queue.put(row["id"])
                continue
            progress = read_json(self.store.runs_dir / row["id"] / "progress.json")
            if progress and progress.get("status") == "done":
                self.store.execute("UPDATE runs SET status='done', finished_at=? WHERE id=?", (now(), row["id"]))
            else:
                self.store.execute(
                    "UPDATE runs SET status='failed', error=?, finished_at=? WHERE id=?",
                    ("伺服器重新啟動,執行中斷", now(), row["id"]),
                )

    def submit(self, run_id: str) -> None:
        self.queue.put(run_id)

    def cancel(self, run_id: str) -> None:
        with self._lock:
            self.cancelled.add(run_id)
            if self.current and self.current[0] == run_id:
                self.current[1].send_signal(signal.SIGTERM)

    def _loop(self) -> None:
        while True:
            run_id = self.queue.get()
            with self._lock:
                if run_id in self.cancelled:
                    continue
            row = self.store.one("SELECT kind FROM runs WHERE id=?", (run_id,))
            if not row:
                continue
            run_dir = self.store.runs_dir / run_id
            cmd = [str(self.cli.binary), row["kind"], "--config", str(run_dir / "input.json"), "--out", str(run_dir), "--quiet"]
            self.store.execute("UPDATE runs SET status='running', started_at=? WHERE id=?", (now(), run_id))
            with open(run_dir / "stderr.log", "w", encoding="utf-8") as err:
                proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=err, text=True)
                with self._lock:
                    self.current = (run_id, proc)
                code = proc.wait()
            with self._lock:
                self.current = None
                cancelled = run_id in self.cancelled
            if cancelled:
                self.store.execute("UPDATE runs SET status='cancelled', finished_at=? WHERE id=?", (now(), run_id))
            elif code == 0:
                self.store.execute("UPDATE runs SET status='done', finished_at=? WHERE id=?", (now(), run_id))
            else:
                msg = (run_dir / "stderr.log").read_text(encoding="utf-8", errors="replace").strip()
                msg = msg.splitlines()[-1].removeprefix("錯誤:") if msg else f"結束碼 {code}"
                self.store.execute(
                    "UPDATE runs SET status='failed', error=?, finished_at=? WHERE id=?", (msg, now(), run_id)
                )


def read_json(path: Path) -> Any:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None


class App:
    def __init__(self, data_dir: Path, binary: Path):
        self.store = Store(data_dir)
        self.cli = Cli(binary)
        self.cli.check()
        self.worker = RunWorker(self.store, self.cli)

    # ------------------------------------------------------------ 目前換算

    def active_rules(self) -> dict | None:
        """目前套用的規則參數(每點換算等);None = 使用 C++ 預設值。"""
        row = self.store.one("SELECT value FROM settings WHERE key='rules'")
        return json.loads(row["value"])["rules"] if row else None

    def info(self) -> dict:
        return self.cli.info(self.active_rules())

    def rules_state(self) -> dict:
        row = self.store.one("SELECT value, updated_at FROM settings WHERE key='rules'")
        if not row:
            return {"rules": self.cli.info()["rules"], "custom": False, "source": None, "updated_at": None,
                    "defaults": self.cli.info()["rules"]}
        saved = json.loads(row["value"])
        return {"rules": saved["rules"], "custom": True, "source": saved.get("source"), "updated_at": row["updated_at"],
                "defaults": self.cli.info()["rules"]}

    def set_rules(self, body: dict) -> dict:
        rules = body.get("rules")
        if not isinstance(rules, dict):
            raise ApiError(400, "需要 rules 物件")
        normalized = self.cli.info(rules)["rules"]  # 由 C++ 核心檢查並補齊預設值
        source = body.get("source") if isinstance(body.get("source"), dict) else None
        value = json.dumps({"rules": normalized, "source": source}, ensure_ascii=False)
        self.store.execute(
            "INSERT INTO settings (key, value, updated_at) VALUES ('rules', ?, ?)"
            " ON CONFLICT(key) DO UPDATE SET value=excluded.value, updated_at=excluded.updated_at",
            (value, now()),
        )
        return self.rules_state()

    def reset_rules(self) -> dict:
        self.store.execute("DELETE FROM settings WHERE key='rules'")
        return self.rules_state()

    def with_rules(self, payload: dict, body: dict) -> dict:
        """請求沒指定規則時,帶入目前套用的換算。"""
        rules = body.get("rules") or self.active_rules()
        if rules:
            payload["rules"] = rules
        return payload

    def point_values(self, body: dict) -> dict:
        """每點價值:每項配點每 1 點平均換到多少勝率(以固定行為的敵人對 bot 群)。"""
        payload = {k: body[k] for k in ("samples", "matches", "seed", "behavior") if body.get(k) is not None}
        if "seed" in payload:
            payload["seed"] = str(payload["seed"])
        if body.get("bots"):
            payload["bots"] = [self.resolve_bot(b) for b in body["bots"]]
        return self.cli.call("point-values", self.with_rules(payload, body), timeout=600)

    # ------------------------------------------------------------ bots

    def builtin_bots(self) -> list[dict]:
        return [dict(b, builtin=True) for b in self.info()["bots"]]

    def user_bot(self, bot_id: str) -> dict:
        row = self.store.one("SELECT * FROM bots WHERE id=?", (bot_id,))
        if not row:
            raise ApiError(404, f"找不到 bot:{bot_id}")
        spec = json.loads(row["spec"])
        spec["id"] = row["id"]
        spec["builtin"] = False
        spec["updated_at"] = row["updated_at"]
        return spec

    def list_bots(self) -> list[dict]:
        users = [self.user_bot(r["id"]) for r in self.store.execute("SELECT id FROM bots ORDER BY created_at")]
        return self.builtin_bots() + users

    def resolve_bot(self, ref: Any) -> Any:
        """bot 參照 → CLI 可用的形式(內建 id 字串,或完整 spec)。"""
        if isinstance(ref, str):
            if ref in BUILTIN_BOT_IDS:
                return ref
            spec = self.user_bot(ref)
            spec.pop("builtin", None)
            spec.pop("updated_at", None)
            return spec
        if isinstance(ref, dict):
            spec = dict(ref)
            spec.pop("builtin", None)
            spec.pop("updated_at", None)
            return spec
        raise ApiError(400, "bot 參照需為 id 字串或 bot 物件")

    def validate_bot(self, spec: dict, rules: dict | None = None) -> dict:
        return self.cli.call("validate-bot", self.with_rules({"bot": spec}, {"rules": rules}))

    def save_bot(self, body: dict, bot_id: str | None = None) -> dict:
        spec = {k: body.get(k) for k in ("name", "description", "allocation", "rules")}
        if not spec["name"] or not str(spec["name"]).strip():
            raise ApiError(400, "bot 需要名稱")
        res = self.validate_bot(spec, body.get("rules_config"))
        if not res["ok"]:
            raise ApiError(400, res["error"])
        clean = res["bot"]
        clean.pop("id", None)
        if bot_id is None:
            bot_id = new_id("u_")
            self.store.execute(
                "INSERT INTO bots VALUES (?,?,?,?,?,?)",
                (bot_id, clean["name"], clean.get("description", ""), json.dumps(clean, ensure_ascii=False), now(), now()),
            )
        else:
            if bot_id in BUILTIN_BOT_IDS:
                raise ApiError(400, "內建 bot 不可修改,請另存新 bot")
            self.user_bot(bot_id)
            self.store.execute(
                "UPDATE bots SET name=?, description=?, spec=?, updated_at=? WHERE id=?",
                (clean["name"], clean.get("description", ""), json.dumps(clean, ensure_ascii=False), now(), bot_id),
            )
        return self.user_bot(bot_id)

    # ------------------------------------------------------------ runs

    def run_meta(self, row: sqlite3.Row) -> dict:
        run_dir = self.store.runs_dir / row["id"]
        meta = {k: row[k] for k in ("id", "kind", "name", "status", "error", "created_at", "started_at", "finished_at")}
        meta["config"] = json.loads(row["config"])
        meta["progress"] = read_json(run_dir / "progress.json")
        if row["kind"] == "evolve":
            meta["summary"] = read_json(run_dir / "summary.json")
        else:
            bal = read_json(run_dir / "balance.json")
            meta["summary"] = read_json(run_dir / "best" / "summary.json")
            if bal:
                meta["balance"] = {k: bal.get(k) for k in ("method", "best_rules", "best_score", "best_iteration",
                                                            "versions", "stop_reason", "unfixable")}
                meta["balance"]["best_gap"] = (bal.get("point_values") or {}).get("gap")
        meta["files"] = sorted(
            str(p.relative_to(run_dir)) for p in run_dir.rglob("*") if p.is_file() and not p.name.endswith(".tmp")
        ) if run_dir.exists() else []
        return meta

    def get_run(self, run_id: str) -> dict:
        row = self.store.one("SELECT * FROM runs WHERE id=?", (run_id,))
        if not row:
            raise ApiError(404, f"找不到執行紀錄:{run_id}")
        return self.run_meta(row)

    def create_run(self, body: dict) -> dict:
        kind = body.get("kind", "evolve")
        if kind not in ("evolve", "balance"):
            raise ApiError(400, "kind 需為 evolve 或 balance")
        config = body.get("config")
        if not isinstance(config, dict):
            raise ApiError(400, "需要 config 物件")
        config = json.loads(json.dumps(config))
        evo = config if kind == "evolve" else config.get("evolve")
        if not isinstance(evo, dict):
            raise ApiError(400, "balance 設定需要 evolve 物件")
        if "bots" in evo:
            evo["bots"] = [self.resolve_bot(b) for b in evo["bots"]]
        run_id = new_id("r_")
        run_dir = self.store.runs_dir / run_id
        run_dir.mkdir(parents=True)
        (run_dir / "input.json").write_text(json.dumps(config, ensure_ascii=False, indent=2), encoding="utf-8")
        name = str(body.get("name") or ("平衡" if kind == "balance" else "演化")).strip()
        self.store.execute(
            "INSERT INTO runs (id, kind, name, status, config, created_at) VALUES (?,?,?,?,?,?)",
            (run_id, kind, name, "queued", json.dumps(config, ensure_ascii=False), now()),
        )
        self.worker.submit(run_id)
        return self.get_run(run_id)

    def delete_run(self, run_id: str) -> None:
        self.get_run(run_id)
        self.worker.cancel(run_id)
        # 等背景程序結束再刪檔
        for _ in range(50):
            row = self.store.one("SELECT status FROM runs WHERE id=?", (run_id,))
            if not row or row["status"] not in ("running",):
                break
            time.sleep(0.1)
        self.store.execute("DELETE FROM runs WHERE id=?", (run_id,))
        shutil.rmtree(self.store.runs_dir / run_id, ignore_errors=True)

    def run_file(self, run_id: str, rel: str) -> Path:
        self.get_run(run_id)
        base = (self.store.runs_dir / run_id).resolve()
        path = (base / rel).resolve()
        if base not in path.parents or not path.is_file():
            raise ApiError(404, "找不到檔案")
        return path

    def run_archive(self, run_id: str, version: str | None) -> dict:
        meta = self.get_run(run_id)
        if meta["kind"] == "evolve":
            rel = "archive.json"
        elif version:
            if not re.fullmatch(r"v\d+", version):
                raise ApiError(400, "version 格式需為 vN")
            rel = f"versions/{version}/archive.json"
        else:
            rel = "best/archive.json"
        data = read_json(self.store.runs_dir / run_id / rel)
        if data is None:
            raise ApiError(404, "此執行尚未產生 archive")
        return data

    # ------------------------------------------------------------ battles

    def run_battle(self, body: dict) -> dict:
        payload = {
            "enemy": body.get("enemy"),
            "player": self.resolve_bot(body.get("player")),
            "seed": str(body.get("seed", "1")),
        }
        battle = self.cli.call("battle", self.with_rules(payload, body))
        meta = body.get("meta") or {}
        battle["meta"] = meta
        title = body.get("title") or f"{battle['setup']['player']['name']} vs 敵人"
        return self.save_battle(battle, body.get("source", "replay"), title, save=body.get("save", True))

    def save_battle(self, battle: dict, source: str, title: str, save: bool = True) -> dict:
        res = battle["result"]
        summary = {
            "winner": res["winner_name"],
            "turns": res["turns"],
            "player": battle["setup"]["player"].get("name"),
            "enemy_allocation": battle["setup"]["enemy"]["allocation"],
        }
        battle_id = new_id("b_")
        if save:
            self.store.execute(
                "INSERT INTO battles VALUES (?,?,?,?,?,?)",
                (battle_id, source, title, json.dumps(summary, ensure_ascii=False), json.dumps(battle, ensure_ascii=False), now()),
            )
        return {"id": battle_id if save else None, "source": source, "title": title, "summary": summary, "battle": battle}

    def list_battles(self, limit: int = 200) -> list[dict]:
        rows = self.store.execute(
            "SELECT id, source, title, summary, created_at FROM battles ORDER BY created_at DESC LIMIT ?", (limit,)
        )
        return [dict(id=r["id"], source=r["source"], title=r["title"], summary=json.loads(r["summary"]), created_at=r["created_at"]) for r in rows]

    def get_battle(self, battle_id: str) -> dict:
        r = self.store.one("SELECT * FROM battles WHERE id=?", (battle_id,))
        if not r:
            raise ApiError(404, f"找不到戰鬥紀錄:{battle_id}")
        return dict(id=r["id"], source=r["source"], title=r["title"], summary=json.loads(r["summary"]),
                    created_at=r["created_at"], battle=json.loads(r["data"]))

    def evaluate(self, body: dict) -> dict:
        payload = {k: body[k] for k in ("enemy", "matches", "seed") if body.get(k) is not None}
        if "seed" in payload:
            payload["seed"] = str(payload["seed"])
        if body.get("bots"):
            payload["bots"] = [self.resolve_bot(b) for b in body["bots"]]
        return self.cli.call("evaluate", self.with_rules(payload, body), timeout=600)

    def matchups(self, body: dict) -> dict:
        """bot 之間的克制矩陣(兩邊各當一次玩家方再平均)。"""
        payload = {k: body[k] for k in ("matches", "seed") if body.get(k) is not None}
        if "seed" in payload:
            payload["seed"] = str(payload["seed"])
        if body.get("bots"):
            payload["bots"] = [self.resolve_bot(b) for b in body["bots"]]
        return self.cli.call("matchups", self.with_rules(payload, body), timeout=600)

    def validate_behavior(self, behavior: Any) -> dict:
        return self.cli.call("validate-behavior", {"behavior": behavior})

    # ------------------------------------------------------------ play

    def start_play(self, body: dict) -> dict:
        enemy = body.get("enemy") or {}
        setup = {
            "rules": body.get("rules") or self.active_rules(),
            "enemy": enemy,
            "player_allocation": body.get("player_allocation"),
            "player_name": body.get("player_name") or "玩家",
            "seed": str(body.get("seed") or secrets.randbelow(2**53)),
            "title": body.get("title"),
        }
        payload = {k: setup[k] for k in ("enemy", "player_allocation", "seed")}
        if setup["rules"]:
            payload["rules"] = setup["rules"]
        res = self.cli.call("play-start", payload)
        setup["rules"] = res["rules"]
        setup["enemy"] = res["enemy"]  # CLI 正規化後的 {allocation, behavior}
        setup["initial"] = res["state"]
        session_id = new_id("p_")
        self.store.execute(
            "INSERT INTO play_sessions (id, setup, state, turns, reachable, over, battle_id, created_at, updated_at)"
            " VALUES (?,?,?,?,?,?,?,?,?)",
            (session_id, json.dumps(setup, ensure_ascii=False), json.dumps(res["state"]), "[]",
             json.dumps(res["reachable"]), 0, None, now(), now()),
        )
        return self.get_play(session_id)

    def get_play(self, session_id: str) -> dict:
        r = self.store.one("SELECT * FROM play_sessions WHERE id=?", (session_id,))
        if not r:
            raise ApiError(404, f"找不到對局:{session_id}")
        # 可移動格由 C++ 核心計算後保存,後端不重複實作遊戲規則
        return dict(id=r["id"], setup=json.loads(r["setup"]), state=json.loads(r["state"]),
                    turns=json.loads(r["turns"]), reachable=[] if r["over"] else json.loads(r["reachable"]),
                    over=bool(r["over"]), battle_id=r["battle_id"])

    def play_action(self, session_id: str, body: dict) -> dict:
        session = self.get_play(session_id)
        if session["over"]:
            raise ApiError(400, "對局已結束")
        setup = session["setup"]
        payload = {"rules": setup["rules"], "state": session["state"], "action": body.get("action"), "enemy": setup["enemy"]}
        res = self.cli.call("step", payload)
        turns = session["turns"] + [res["turn"]]
        over = bool(res["over"])
        battle_id = None
        if over:
            battle_id = self._save_play_battle(setup, turns, res["state"])
        self.store.execute(
            "UPDATE play_sessions SET state=?, turns=?, reachable=?, over=?, battle_id=?, updated_at=? WHERE id=?",
            (json.dumps(res["state"]), json.dumps(turns), json.dumps(res["reachable"]), int(over), battle_id, now(),
             session_id),
        )
        out = self.get_play(session_id)
        out["last_turn"] = res["turn"]
        return out

    def _save_play_battle(self, setup: dict, turns: list, final_state: dict) -> str:
        rules = setup["rules"]
        winner = final_state["winner"]
        n = len(turns)
        max_dmg = [max((t["damage_dealt"][i] for t in turns), default=0) for i in range(2)]
        total = [sum(t["damage_dealt"][i] for t in turns) for i in range(2)]
        avg_dist = sum(t["distance"] for t in turns) / n if n else 0
        initial = setup["initial"]
        names = {0: "player", 1: "enemy", 2: "draw"}
        enemy = setup["enemy"]
        # 彙整已記錄的回合資料(行動類別、規則觸發),不重新結算任何規則
        kinds = {"attack": 0, "defend": 0}
        for t in turns:
            a = t["actions"][1]["type"]
            if a in kinds:
                kinds[a] += 1
        n_rules = len((enemy.get("behavior") or {}).get("rules") or []) + 1
        enemy_fires = [0] * n_rules
        for t in turns:
            r = t.get("rule", [-1, -1])[1]
            if 0 <= r < n_rules:
                enemy_fires[r] += 1
        denom = max(1, n)
        battle = {
            "rules": rules,
            "initial": initial,
            "turns": turns,
            "result": {
                "winner": winner,
                "winner_name": names.get(winner, "draw"),
                "turns": n,
                "avg_distance": avg_dist,
                "max_turn_damage": max_dmg,
                "total_damage": total,
                "enemy_score": 1 if winner == 1 else (rules["draw_score"] if winner == 2 else 0),
                "rule_fires": [[], enemy_fires],
                "descriptors": {
                    "turns": n,
                    "avg_distance": avg_dist,
                    "max_turn_damage": max_dmg[1],
                    "attack_ratio": kinds["attack"] / denom,
                    "move_ratio": (n - kinds["attack"] - kinds["defend"]) / denom,
                    "defend_ratio": kinds["defend"] / denom,
                },
            },
            "setup": {
                "player": {"name": setup["player_name"], "allocation": initial["units"][0]["allocation"], "rules": [], "human": True},
                "enemy": {"allocation": enemy["allocation"], "behavior": enemy.get("behavior") or {"rules": []}},
                "seed": setup["seed"],
            },
            "meta": {"play_session": True},
        }
        saved = self.save_battle(battle, "play", setup.get("title") or f"試玩:{setup['player_name']} vs 敵人")
        return saved["id"]


# ---------------------------------------------------------------- HTTP

ROUTES: list[tuple[str, re.Pattern, str]] = []


def route(method: str, pattern: str):
    def deco(fn):
        ROUTES.append((method, re.compile("^" + pattern + "$"), fn.__name__))
        return fn

    return deco


class Handler(BaseHTTPRequestHandler):
    app: App
    server_version = "mohny/0.1"

    def log_message(self, fmt: str, *args) -> None:  # 精簡日誌
        if os.environ.get("MOHNY_QUIET"):
            return
        super().log_message(fmt, *args)

    # ---- 通用

    def _send(self, status: int, body: bytes, content_type: str) -> None:
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def _json(self, data: Any, status: int = 200) -> None:
        self._send(status, json.dumps(data, ensure_ascii=False).encode("utf-8"), "application/json; charset=utf-8")

    def _body(self) -> dict:
        length = int(self.headers.get("Content-Length") or 0)
        if length > MAX_BODY:
            raise ApiError(413, "請求過大")
        raw = self.rfile.read(length) if length else b"{}"
        try:
            data = json.loads(raw or b"{}")
        except json.JSONDecodeError as e:
            raise ApiError(400, f"JSON 格式錯誤:{e}") from e
        if not isinstance(data, dict):
            raise ApiError(400, "請求內容需為 JSON 物件")
        return data

    def _dispatch(self, method: str) -> None:
        url = urlparse(self.path)
        self.query = {k: v[-1] for k, v in parse_qs(url.query).items()}
        try:
            if url.path.startswith("/api/"):
                for m, pat, name in ROUTES:
                    match = pat.match(url.path)
                    if m == method and match:
                        result = getattr(self, name)(*match.groups())
                        if result is not None:
                            self._json(result)
                        return
                raise ApiError(404, f"沒有這個 API:{method} {url.path}")
            if method in ("GET", "HEAD"):
                self._static(url.path)
                return
            raise ApiError(405, "不支援的方法")
        except ApiError as e:
            self._json({"error": e.message}, e.status)
        except subprocess.TimeoutExpired:
            self._json({"error": "模擬逾時"}, 504)
        except Exception as e:  # noqa: BLE001
            self._json({"error": f"伺服器錯誤:{e}"}, 500)

    def do_GET(self):  # noqa: N802
        self._dispatch("GET")

    def do_HEAD(self):  # noqa: N802
        self._dispatch("HEAD")

    def do_POST(self):  # noqa: N802
        self._dispatch("POST")

    def do_PUT(self):  # noqa: N802
        self._dispatch("PUT")

    def do_DELETE(self):  # noqa: N802
        self._dispatch("DELETE")

    def _static(self, path: str) -> None:
        rel = "index.html" if path in ("", "/") else path.lstrip("/")
        target = (WEB_DIR / rel).resolve()
        if WEB_DIR.resolve() not in target.parents or not target.is_file():
            raise ApiError(404, "找不到頁面")
        self._file(target)

    def _file(self, path: Path) -> None:
        ctype = mimetypes.guess_type(path.name)[0] or "application/octet-stream"
        if ctype.startswith("text/") or ctype in ("application/javascript", "application/json", "image/svg+xml"):
            ctype += "; charset=utf-8"
        self._send(200, path.read_bytes(), ctype)

    # ---- API

    @route("GET", r"/api/info")
    def api_info(self):
        return self.app.info()

    @route("GET", r"/api/rules")
    def api_rules(self):
        return self.app.rules_state()

    @route("PUT", r"/api/rules")
    def api_rules_set(self):
        return self.app.set_rules(self._body())

    @route("DELETE", r"/api/rules")
    def api_rules_reset(self):
        return self.app.reset_rules()

    @route("POST", r"/api/point-values")
    def api_point_values(self):
        return self.app.point_values(self._body())

    @route("GET", r"/api/bots")
    def api_bots(self):
        return self.app.list_bots()

    @route("POST", r"/api/bots")
    def api_bot_create(self):
        return self.app.save_bot(self._body())

    @route("POST", r"/api/bots/validate")
    def api_bot_validate(self):
        body = self._body()
        return self.app.validate_bot(body.get("bot") or {}, body.get("rules"))

    @route("GET", r"/api/bots/([\w-]+)")
    def api_bot_get(self, bot_id):
        if bot_id in BUILTIN_BOT_IDS:
            return next(b for b in self.app.builtin_bots() if b["id"] == bot_id)
        return self.app.user_bot(bot_id)

    @route("PUT", r"/api/bots/([\w-]+)")
    def api_bot_update(self, bot_id):
        return self.app.save_bot(self._body(), bot_id)

    @route("DELETE", r"/api/bots/([\w-]+)")
    def api_bot_delete(self, bot_id):
        if bot_id in BUILTIN_BOT_IDS:
            raise ApiError(400, "內建 bot 不可刪除")
        self.app.user_bot(bot_id)
        self.app.store.execute("DELETE FROM bots WHERE id=?", (bot_id,))
        return {"ok": True}

    @route("GET", r"/api/runs")
    def api_runs(self):
        rows = self.app.store.execute("SELECT * FROM runs ORDER BY created_at DESC")
        out = []
        for r in rows:
            meta = self.app.run_meta(r)
            meta.pop("files", None)
            out.append(meta)
        return out

    @route("POST", r"/api/runs")
    def api_run_create(self):
        return self.app.create_run(self._body())

    @route("GET", r"/api/runs/([\w-]+)")
    def api_run_get(self, run_id):
        return self.app.get_run(run_id)

    @route("DELETE", r"/api/runs/([\w-]+)")
    def api_run_delete(self, run_id):
        self.app.delete_run(run_id)
        return {"ok": True}

    @route("GET", r"/api/runs/([\w-]+)/archive")
    def api_run_archive(self, run_id):
        return self.app.run_archive(run_id, self.query.get("version"))

    @route("GET", r"/api/runs/([\w-]+)/balance")
    def api_run_balance(self, run_id):
        data = read_json(self.app.store.runs_dir / run_id / "balance.json")
        if data is None:
            raise ApiError(404, "此執行沒有平衡紀錄")
        return data

    @route("GET", r"/api/runs/([\w-]+)/files/(.+)")
    def api_run_file(self, run_id, rel):
        self._file(self.app.run_file(run_id, rel))

    @route("POST", r"/api/battles")
    def api_battle_create(self):
        return self.app.run_battle(self._body())

    @route("GET", r"/api/battles")
    def api_battles(self):
        return self.app.list_battles()

    @route("GET", r"/api/battles/([\w-]+)")
    def api_battle_get(self, battle_id):
        return self.app.get_battle(battle_id)

    @route("DELETE", r"/api/battles/([\w-]+)")
    def api_battle_delete(self, battle_id):
        self.app.get_battle(battle_id)
        self.app.store.execute("DELETE FROM battles WHERE id=?", (battle_id,))
        return {"ok": True}

    @route("POST", r"/api/evaluate")
    def api_evaluate(self):
        return self.app.evaluate(self._body())

    @route("POST", r"/api/matchups")
    def api_matchups(self):
        return self.app.matchups(self._body())

    @route("POST", r"/api/behavior/validate")
    def api_behavior_validate(self):
        return self.app.validate_behavior(self._body().get("behavior"))

    @route("POST", r"/api/play")
    def api_play_start(self):
        return self.app.start_play(self._body())

    @route("GET", r"/api/play/([\w-]+)")
    def api_play_get(self, session_id):
        return self.app.get_play(session_id)

    @route("POST", r"/api/play/([\w-]+)/action")
    def api_play_action(self, session_id):
        return self.app.play_action(session_id, self._body())


def make_server(host: str, port: int, data_dir: Path, binary: Path) -> ThreadingHTTPServer:
    app = App(data_dir, binary)
    handler = type("BoundHandler", (Handler,), {"app": app})
    server = ThreadingHTTPServer((host, port), handler)
    server.app = app  # type: ignore[attr-defined]
    return server


def main() -> None:
    p = argparse.ArgumentParser(description="mohny 後端")
    p.add_argument("--host", default="127.0.0.1")
    p.add_argument("--port", type=int, default=8000)
    p.add_argument("--data", default=str(ROOT / "data"))
    p.add_argument("--bin", default=str(ROOT / "build" / "mohny"))
    a = p.parse_args()
    server = make_server(a.host, a.port, Path(a.data), Path(a.bin))
    print(f"mohny 伺服器:http://{a.host}:{a.port}/  (資料:{a.data})")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
