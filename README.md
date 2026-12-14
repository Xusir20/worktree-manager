# Worktree Manager

面向多项目并行开发、习惯在 IDE 中写代码与提交的 **Qt 6 (C++20 Widgets)** 桌面端 Git Worktree 管理工具。

完全基于原生 `git worktree` 命令实现，**零侵入业务仓库与 IDE 原生 Git 流程**，专注于解决“项目太多、单项目并行开发、工作树散落、记不住哪个功能在哪个目录”的核心痛点。

---

## 核心特性

### 1. 跨项目自动发现与按活跃度排序
- 配置一个或多个代码扫描根目录，后台通过 `QtConcurrent` 并发扫描所有 Git 仓库与关联 worktree（历史散落的工作树也会自动纳管）。
- 左侧项目列表按**最近修改时间降序**排列（同时结合未提交文件的 mtime 与最近 commit 时间，刚改完未提交的项目自动置顶）。

### 2. 手动添加项目与组合工作区二级树
- 支持通过左侧 **`+ 添加项目`** 手动添加任意单个 Git 仓库，或包含多个散落工作树/子仓库的**组合文件夹**。
- 组合文件夹会自动把内部散落的工作树归拢到该文件夹名下并严格去重，支持**二级树展开**：
  - 点击一级文件夹节点：展示该文件夹下全部工作树，并可一键在 IDE 打开整个父目录；
  - 点击二级工作树节点：聚焦查看并操作单个工作树。

### 3. 文件夹与工作树双层备注（防遗忘）
- **工作树备注 & 任务状态**：卡片支持行内编辑中文功能备注与状态标签（开发中 / 待测试 / 已提PR / 暂搁置 / 待清理），并可选同步写入 `git config branch.<分支>.description`。
- **文件夹/项目备注**：左侧树右键任意文件夹、项目或二级工作树均可直接编辑备注；选中项目/文件夹时在右侧顶部展示醒目备注横幅，支持 `Cmd + K` 全局搜索匹配。
- 所有元数据统一存储在本地 SQLite（`~/.config/worktree-manager/data.db`），不向业务仓库写入任何额外文件。

### 4. 精准 Git 状态、基底分支与合入识别
- **本地 / 远端分支标注**：严格区分 `仅本地` 与 `本地+远端`（以及领先/落后提交数），避免把从 `origin/develop` 切出时自动继承的基线 `upstream` 误判为已推送。
- **基底分支识别**：依次结合新建记录、`reflog` 创建来源、基线 `upstream` 及提交图最近分叉点，自动标注每个特性分支的基底（如 `基于 origin/develop`、`基于 release/v1.0`）。
- **已合入目标分支标注**：基于 `--first-parent` 与分支 `reflog` 精确识别是否真正合入主干/集成分支（`main`、`master`、`develop`、`release/*` 及对应 `origin/*`），明确区分本地与远端（如 `已合入 develop (本地+远端)`），杜绝未提交兄弟分支误报。

### 5. IDE 智能联动与顶部菜单栏常驻
- 自动探测本机已安装的 PyCharm、IntelliJ IDEA、Zed、VS Code、Kiro、Cursor、WebStorm、GoLand、CLion、Qt Creator、Xcode 等 IDE 并加载原生图标。
- 按项目特征自动推断默认 IDE（支持按项目单独覆写），卡片支持一键打开默认 IDE 或下拉菜单随时切换其他 IDE，并附带终端、Finder、复制路径快捷操作。
- 支持 macOS 顶部菜单栏常驻，提供最近/活跃工作树直达菜单与极速搜索弹窗，关闭主窗口自动退居菜单栏。

### 6. 统一落盘新建 & 非破坏性回收站清理
- **新建 Worktree**：统一落盘至 `~/worktrees/<项目>/<分支名>`，自动按项目规则复制或软链 `.env`、`.env.local` 等忽略文件，创建后可选自动打开 IDE。
- **移入回收目录（不真删文件）**：清理前实时检查主工作树及子模块内部是否存在未提交改动或未推送提交；确认后将目录整体移入可配置的回收目录（默认 `~/worktrees/_recycle`）并执行 `git worktree prune` 解除登记（兼容含 Git 子模块的工作树），后续可在左侧点击「打开回收目录」手动删除。

---

## 环境依赖

- macOS 13+（支持 Apple Silicon 与 Intel）
- Qt 6（`Widgets`、`Concurrent`、`Sql`、`Network`、`Test`）
- CMake 3.21+、Ninja、C++20 编译器、Git

macOS 通过 Homebrew 安装依赖：

```bash
brew install qt cmake ninja
```

---

## 编译、测试与运行

项目内置一键构建与测试脚本：

```bash
chmod +x scripts/build_app.sh
./scripts/build_app.sh
```

脚本会自动执行 Release 编译（生成 `build-release/WorktreeManager.app`）并运行全套 Qt Test 单元测试。

启动应用：

```bash
open build-release/WorktreeManager.app
```

如需长期使用，可将 `build-release/WorktreeManager.app` 拖入 `/Applications`。

---

## 常用快捷键

| 快捷键 | 功能 |
| :--- | :--- |
| `Cmd + K` | 聚焦顶部全局搜索框（搜项目、分支、备注、路径） |
| `Cmd + N` | 打开新建 Worktree 向导 |
| `Cmd + R` | 立即并发刷新全部项目与工作树状态 |

---

## 项目结构

```text
worktree-manager/
├── CMakeLists.txt
├── scripts/
│   └── build_app.sh                 # Release 一键编译与单测脚本
├── resources/
│   ├── Info.plist.in
│   ├── resources.qrc
│   └── styles/                      # 浅色 / 深色 QSS 主题
├── src/
│   ├── main.cpp                     # 入口与单实例保护 (QLocalServer)
│   ├── model/
│   │   └── Types.h                  # 核心数据结构
│   ├── core/
│   │   ├── GitRunner.*              # Git 命令封装 (GIT_OPTIONAL_LOCKS=0)
│   │   ├── MetadataStore.*          # SQLite 本地配置与备注持久化
│   │   ├── IdeLauncher.*            # 本机 IDE 自动探测与唤起
│   │   ├── RepoScanner.*            # 并发扫描、组合文件夹归拢与分支图分析
│   │   └── WorktreeService.*        # 新建、忽略文件同步、安全校验与回收站迁移
│   └── ui/
│       ├── MainWindow.*             # 主窗口与可展开二级项目树
│       ├── WorktreeCard.*           # 工作树状态卡片与行内备注编辑
│       ├── TrayManager.*            # 顶部菜单栏常驻与快捷列表
│       ├── QuickSwitcherPopup.*     # 极速搜索弹窗
│       ├── CreateWorktreeDialog.*   # 新建 Worktree 向导
│       ├── CleanConfirmDialog.*     # 移入回收目录安全确认框
│       └── SettingsDialog.*         # 偏好设置与项目级同步规则
└── tests/
    └── test_worktree_core.cpp       # 基于真实临时 Git 仓库的核心测试集
```
