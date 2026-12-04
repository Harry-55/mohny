# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## 專案

用 MAP-Elites 為回合制格子對戰演化出行為多樣的敵人庫的概念驗證(POC)。規格書是 `規則書 v0.2 MAP-Elites 敵人演化 POC .md`(繁體中文,檔名 `.md` 前有空格),一切以它為準;v0.1 只保留作為歷史紀錄。其中標 【待定】 的是暫定預設值。規格書沒寫、由實作補上的決定(防禦力、動作可用性、行為突變、描述子範圍、結算順序、評分方式)全部列在 `README.md`,這些決定有變動時要同步更新那份清單。介面文字與程式註解都使用繁體中文。

@docs/PROGRESS.md

## 指令

```bash
cmake -S . -B build -G Ninja && cmake --build build   # 建置 mohny_core、mohny CLI 與 mohny_tests
./build/mohny_tests                    # 執行全部 C++ 測試
./build/mohny_tests step_mode          # 只執行名稱含此字串的測試
python3 -m unittest discover -s server -v                       # 後端整合測試(需先建置 build/mohny)
python3 -m unittest server.test_app.ApiTest.test_play_session   # 單一後端測試(在專案根目錄執行)
python3 server/app.py [--port 8000] [--data data] [--bin build/mohny]
./build/mohny evolve --config configs/phase1.json --out out/p1   # 其他子指令:balance、battle、evaluate、matchups、point-values、play-start、step、validate-bot、validate-behavior、info
```

前端沒有建置步驟,也沒有 JS 測試;它是由 `web/` 直接提供的原生 ES module。

## 架構

分三層,遊戲規則只在 C++ 核心實作一份。

- **`sim/`(C++20,無外部相依)**:`mohny_core` 函式庫加上 `mohny` CLI。JSON 支援(`json.hpp`)是自行實作的,物件鍵保留插入順序。
  - `rules` → 數值換算、配點抽樣與突變。
  - `game` → 遊戲狀態與 `resolve_turn`。
  - `policy` → bot 規則語言(DSL)與內建玩家 bot。
  - `genome` → 敵人基因:行為模式(最多 6 條規則)的隨機生成、突變、JSON,以及編譯成 `Policy`。
  - `battle` → 整場戰鬥、`step_turn`、描述子登錄表(`descriptor_defs`)、規則觸發次數。
  - `evolution` → MAP-Elites(含描述子範圍校準、協同演化)。
  - `balance` → 階段一平衡外層迴圈,以及「每點價值」量測(`measure_point_values`:隨機配點對勝率做無截距迴歸)。預設方法 `equalize` 依每點價值直接調整每點換算;攻擊力固定當單位,因為血量與攻擊力只有比例有意義。
  - `describe` → elite 標籤與中文描述、k-means 流派分群、`report.md`。純後處理,只讀 archive。
  - `report` → JSON、CSV、heat cube、`report.md` 輸出;`archive.json` 每個 elite 附 `tags`/`description`/`school`,另有 `analysis`。`sim/assets/heatcube.html` 由 CMake 嵌入成產生的標頭(`build/generated/mohny/heatcube_asset.hpp`),資料在 `/*__MOHNY_DATA__*/null` 處注入;改樣板後重新建置即可。
- **`server/app.py`(只用 Python 標準函式庫)**:HTTP 伺服器加 SQLite 儲存(bot、執行紀錄、戰鬥紀錄、試玩對局,以及 `settings` 表中的「目前換算」)。請求沒指定 `rules` 時,`with_rules()` 帶入目前換算;`/api/info` 以 `mohny info --stdin` 用目前換算產生預設值(依規則快取)。以子程序呼叫 CLI:stdin 傳入 JSON、stdout 輸出 JSON,出錯時回傳非零結束碼並把訊息寫到 stderr。長時間的執行由單一背景佇列(`RunWorker`)依序處理,輸出寫到 `data/runs/<id>/`,進度從 `progress.json` 讀取。
- **`web/js/`**:`main.js` 是 hash 路由;`ctx.info()` 有快取,改了目前換算後要呼叫 `ctx.refreshInfo()`。頁面有 `runs.js`(表單、以 iframe 內嵌 heat cube、流派分析、elite 描述與行為規則檢視、平衡結果)、`balance.js`(換算平衡:目前換算、每點價值、自動平衡)、`replay.js`、`bots.js`(含克制矩陣)、`play.js`;共用元件為 `board.js`(SVG 棋盤)、`charts.js`(含每點價值圖)、`behavior.js`(行為模式編輯器)。heat cube 與頁面以 `postMessage` 互傳選取的 elite(`mohny-select-elite` / `mohny-focus-elite`)與高度(`mohny-cube-height`)。

### 跨檔案的不變條件

- **可重現性。** 每回合的亂數由 `(state.seed, turn, stream)` 衍生(`decision_rng`、`resolve_turn`),絕不使用長期存在的亂數產生器。因此 `step_turn`(試玩模式,每回合狀態都經過 JSON 來回)能與 `run_battle` 結果完全一致。評估時每場的種子是 `match_seed(run_seed, bot_index, match_index)`,所有敵人共用;`archive.json` 以 `match_seeds` 匯出,讓介面能重播任何一場評估戰鬥。MAP-Elites 每批從批次開始時的 archive 快照挑選親代,所以結果與 `threads` 無關。這兩點都有測試把關(`step_mode_matches_full_battle`、`map_elites_runs_and_is_thread_independent`),修改時務必維持成立。每點價值的抽樣配點只取決於種子與 P,換算改變時沿用同一批,平衡迭代之間才可比較(`point_values_measure_imbalance` 也檢查與執行緒數無關);流派分群的 k-means 用固定種子,同一份 archive 永遠得到相同描述。
- **所有角色共用一套規則語言。** 內建玩家 bot、使用者設計的 bot 都直接使用 `Policy` DSL:有序規則表,每條規則是一組 AND 條件加一個行動;動作不可用(攻擊時對手不在射程內)就跳到下一條。敵人的行為模式基因由 `behavior_policy()` 編譯成同一套 DSL:每條基因規則一個條件,最後補一條無條件的「靠近並攻擊」,所以 `Decision.rule` / `TurnRecord.rule` 的編號直接對應基因規則,等於規則數代表預設動作。新增 DSL 變數或行動時,擴充 `policy_variables()`/`policy_actions()` 及 `eval_variable`/`perform`;新增基因可用的變數或動作則擴充 `gene_variables()`/`gene_actions()`。介面會透過 `mohny info` 自動取得。
- **Python 與 JS 不實作遊戲規則。** 試玩模式的可移動格由 CLI 計算後隨對局保存;Python 與 JS 只負責顯示與轉送。僅有的兩個例外,改規則時要同步:`web/js/util.js` 的 `previewStats`(配點表單的即時預覽,重複了 `to_stats` 的「基礎值 + 點數 × 每點換算」)與 `server/app.py` 的 `_save_play_battle`(從已記錄的回合彙整試玩對局的描述子與敵人規則觸發次數,定義需與 `descriptor_value` 一致)。
- **描述子以敵人觀點計算**,登錄在 `descriptor_defs()`(回合數、平均距離、最大單回合傷害、攻擊/移動/防禦行動比例),archive 從中選 3 個(`descriptors.names`)。elite 另存全部 6 個的平均值。開啟 `descriptors.calibrate` 時,分格範圍由初始族群決定,實際範圍寫在輸出的 `config.descriptors`。新增描述子時要同步更新 `descriptor_value`、`default_descriptor_range` 與 `web/js/util.js` 的 `DESC_LABELS`。fitness 在階段一是勝率,在階段二是 −|勝率 − 目標|(`"phase": 2` 或 `"fitness": "band"`)。平手計為 `draw_score`。
- 配點是 `std::array<int, 5>`(`range, hp, atk, agi, def`);`rules.defense_stat` 為 false 時 `def` 必須為 0,JSON 也會省略它。內建 bot 的配點以 P=40 設計,`total_points` 改變時會等比例縮放;使用者自訂 bot 的配點總和必須剛好等於 P。

### 前端注意事項

原生 `Element.append` 不會攤平陣列,會把它印成 `[object HTMLDivElement]`。只要子元素包含 `.map(...)` 的結果,就要用 `util.js` 的 `h(tag, attrs, ...children)` 或 `add(el, ...children)`。

`main.js` 靜態 import 所有頁面模組,任一模組有語法錯誤都會讓整個介面空白且不會觸發頁面上的 `error` 事件。環境中沒有 node 可做語法檢查;要找出壞掉的模組,在瀏覽器逐一執行 `import('/js/<name>.js')` 看哪個被拒絕。

heat cube(`sim/assets/heatcube.html`)是自製的正交投影:觀察者位於 +z,所以背面剔除保留 `n.z > 0` 的面、畫家演算法依 z 由小到大繪製、「前方下緣」取 z 最大的底角。這三者必須一致,否則會變成從下方仰視。
