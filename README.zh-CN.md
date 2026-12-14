<div align="center">

<img src="resources/icons/app_icon.png" alt="Worktree Manager 图标" width="112" height="112" />

# Worktree Manager

**基于 Qt 6 (C++20 Widgets) 打造的 macOS 原生多项目 Git Worktree 桌面与菜单栏管理工具**

专为习惯在 IDE 中开发与提交的工程师设计 —— 底层 100% 使用原生 `git worktree`，零侵入业务仓库与 IDE 原生 Git 工作流。

<p>
  <img src="https://img.shields.io/badge/Qt-6%20Widgets-41CD52?style=flat-square&logo=qt&logoColor=white" alt="Qt 6 Widgets" />
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat-square&logo=cplusplus&logoColor=white" alt="C++20" />
  <img src="https://img.shields.io/badge/Platform-macOS%2013%2B%20%7C%20Windows%2010%2F11-111827?style=flat-square&logo=qt&logoColor=white" alt="macOS 与 Windows" />
  <img src="https://img.shields.io/badge/Git-Native%20Worktree-F05032?style=flat-square&logo=git&logoColor=white" alt="Native Git Worktree" />
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-Apache%202.0-2563EB?style=flat-square" alt="Apache 2.0 License" /></a>
</p>

<p>
  <a href="README.md">English</a> &nbsp;|&nbsp; <strong>简体中文</strong>
</p>

</div>

---

## 为什么做这个工具？

当手上同时维护十几个项目，单个项目又要并行开发多个需求、修 Bug 或跑多个 AI Agent 会话时，工作树目录很快就会散落各处，切窗口时根本记不住“哪个功能在哪个工作树上”。

| 日常开发痛点 | Worktree Manager 的解法 |
| :--- | :--- |
| 项目太多、工作树散落各处 | 自动扫描配置目录下的全部 Git 仓库与历史散落 worktree；新建工作树统一落盘至 `~/worktrees/<项目>/<分支>` |
| 总是忘记文件夹或工作树在做什么 | 支持「文件夹/项目备注」与「工作树备注」双层备忘，附带任务状态标签，并可选同步至 `git config branch.<分支>.description` |
| 一个组合文件夹里放了多个关联仓库/工作树 | 支持手动添加任意组合文件夹，自动把内部散落工作树归拢到可展开的**二级树**下，严格去重并支持一键用 IDE 打开父目录 |
| 看不清分支基底、远端推送和合入状态 | 自动标注基底分支（如 `基于 origin/develop`）、本地/远端状态（`仅本地` / `本地+远端`）以及精确的 `--first-parent` 合入目标 |
| 担心清理工作树时误删未提交代码或卡在子模块 | 清理采用**非破坏性移入回收目录**（默认 `~/worktrees/_recycle`）+ `git worktree prune`，先查主树与子模块风险，绝不直接 `rm -rf` |
| 同时开多个重型 IDE，不想再背一个高内存壳子 | 纯原生 C++20 + Qt 6 Widgets 实现，轻量常驻 macOS 顶部菜单栏，极速搜索直达对应 IDE |

---

## 核心特性

### 1. 跨项目并发扫描与按活跃度排序
- 支持配置多个代码扫描根目录，后台通过 `QtConcurrent` 并发扫描所有仓库与关联 worktree，执行 Git 只读命令时自动附加 `GIT_OPTIONAL_LOCKS=0`，绝不与 IDE 争抢索引锁。
- 左侧项目列表按**最近修改时间降序**排列（综合未提交文件 `mtime` 与最新 commit 时间），刚改完还没提交的项目自动排在最上面。

### 2. 手动添加项目与组合工作区二级树
- 点击左侧 **`+ 添加项目`** 可添加任意独立 Git 仓库，或包含多个散落工作树/子仓库的**组合文件夹**。
- 组合文件夹会自动收拢并去重其内部全部工作树，以**可展开二级树**呈现：
  - **点击一级文件夹节点**：展示该文件夹下全部工作树，顶部可一键在默认 IDE 中打开整个文件夹；
  - **点击二级工作树节点**：聚焦查看并操作单个工作树。

### 3. 文件夹与工作树双层备注（彻底防遗忘）
- **工作树备注与状态**：卡片支持行内编辑中文备注、切换任务状态（开发中 / 待测试 / 已提PR / 暂搁置 / 待清理），并可选同步写入 `git config branch.<分支>.description`。
- **文件夹 / 项目备注**：左侧树右键任意一级文件夹、项目或二级工作树均可直接编辑备注；选中项目/文件夹时在右侧卡片区最上方展示醒目备注横幅，支持 `Cmd + K` 全局搜索匹配。

### 4. 精准的 Git 提交图、基底与远端标注
- **本地 / 远端同步徽章**：严格区分 `仅本地` 与 `本地+远端`（附领先/落后提交数），避免把从 `origin/develop` 切出新分支时继承的基线 `upstream` 误判为已推送。
- **四级基底分支识别**：依次通过工具新建记录、`reflog` 切出记录、继承基线 `upstream` 与提交图最近分叉点，自动标注如 `基于 origin/develop`、`基于 release/v1.0`。
- **零误报合入目标标注**：基于 `--first-parent` 与分支 `reflog` 仅检测主干/集成分支（`main`、`master`、`develop`、`dev`、`release/*` 及对应 `origin/*`），明确区分本地与远端（如 `已合入 develop (本地+远端)`），杜绝刚切出未提交的兄弟特性分支误报。

### 5. IDE 智能联动与 macOS 顶部菜单栏常驻
- 自动扫描并识别本机已安装的 `PyCharm`、`IntelliJ IDEA`、`Zed`、`VS Code`、`Kiro`、`Cursor`、`WebStorm`、`GoLand`、`CLion`、`Qt Creator`、`Xcode` 等编辑器并提取原生应用图标。
- 按仓库类型自动推断默认 IDE（可按项目单独覆写），卡片一键直开默认 IDE，下拉菜单随时切换其他 IDE，并附带终端、Finder、复制路径按钮。
- 常驻 macOS 顶部菜单栏，提供最近/活跃工作树直达列表与键盘驱动的**极速搜索弹窗**；关闭主窗口默认退居菜单栏。

### 6. 规范化新建与非破坏性回收站
- **新建 Worktree 向导**：基准分支清晰区分 `[远端] origin/develop` 与 `[本地] develop`，支持**创建前自动 `git fetch` 拉取远端最新代码**，基于远端分支切新分支时自动启用 `--no-track` 防止误绑上游；按项目规则自动复制或软链 `.env`、`.env.local` 等忽略文件，建完可选自动打开 IDE。
- **移入回收目录（不真删文件）**：回收前实时检查主工作树和已初始化 **Git 子模块**是否存在未提交改动或未推送提交；确认后将目录完整移至可配置回收目录（默认 `~/worktrees/_recycle`）并执行 `git worktree prune` 解除登记（天然兼容含子模块的工作树），左侧底部可一键打开回收目录供你随时手动删除。

---

## 架构总览

```mermaid
flowchart LR
    subgraph UI["Qt 6 Widgets 界面层"]
        MW["MainWindow\n二级项目树 + 卡片看板"]
        TM["TrayManager\n顶部菜单栏 + 极速搜索弹窗"]
        DLG["交互向导\n新建 / 回收确认 / 偏好设置"]
    end

    subgraph Core["C++20 核心引擎 (wt_core)"]
        RS["RepoScanner\nQtConcurrent 并发扫描与分支图分析"]
        WS["WorktreeService\n新建 / 忽略文件同步 / 回收站迁移"]
        IL["IdeLauncher\n本机 IDE 探测与原生唤起"]
        MS["MetadataStore\n本地 SQLite 持久化"]
    end

    subgraph External["零侵入本地底层"]
        GIT["原生 git CLI\nGIT_OPTIONAL_LOCKS=0"]
        DB["~/.config/worktree-manager/data.db"]
        IDES["PyCharm / IDEA / Zed / VS Code / Kiro"]
        REC["~/worktrees/_recycle"]
    end

    MW --> RS & WS & IL & MS
    TM --> IL
    DLG --> WS & MS
    RS --> GIT & MS
    WS --> GIT & REC & MS
    IL --> IDES
    MS --> DB
```

---

## 快速开始

### 环境依赖

- **macOS 13+**（支持 Apple Silicon 与 Intel）
- **Qt 6**（`Widgets`、`Concurrent`、`Sql`、`Network`、`Test`）
- **CMake 3.21+**、**Ninja**、**C++20 编译器**、**Git**

通过 Homebrew 安装依赖：

```bash
brew install qt cmake ninja
```

### 编译、测试与运行

```bash
git clone https://github.com/Xusir20/worktree-manager.git
cd worktree-manager

chmod +x scripts/build_app.sh
./scripts/build_app.sh
```

脚本会自动完成 Release 编译（生成 `build-release/WorktreeManager.app`）并运行基于临时真实 Git 仓库的全套 Qt Test 核心单元测试。

启动应用：

```bash
open build-release/WorktreeManager.app
```

> 提示：可将 `build-release/WorktreeManager.app` 复制到 `/Applications`，方便通过聚焦搜索启动或配置登录自启。

### Windows 编译与使用

**方式一：直接下载 GitHub Actions 自动构建包（最省事）**

在仓库顶部的 **Actions -> Build Windows Release** 中打开最新成功记录，下载 `WorktreeManager-Windows-x64` 压缩包，解压后直接运行 `WorktreeManager.exe`。

**方式二：Windows 本地自行编译**

环境依赖：Qt 6（MSVC 2022 64-bit）、Visual Studio Build Tools、CMake 3.21+、Ninja、Git。

在 **Developer PowerShell for VS** 中运行：

```powershell
.\scripts\build_win.ps1
```

脚本会自动编译、运行单元测试并调用 `windeployqt` 打包到 `dist-win\WorktreeManager.exe`。

---

## 常用快捷键

| 快捷键 | 功能 |
| :--- | :--- |
| `Cmd + K` | 聚焦顶部全局搜索框（支持搜索项目、分支、备注、提交与路径） |
| `Cmd + N` | 打开新建 Worktree 向导 |
| `Cmd + R` | 立即并发刷新全部项目与工作树状态 |

---

## 隐私与安全约定

- **零仓库污染**：所有备注、状态标签、手动组合文件夹、项目默认 IDE 与 `.env` 同步规则均保存在本地 `~/.config/worktree-manager/data.db`，不会往你的任何业务仓库写入额外文件。
- **绝不静默删文件**：工作树清理动作仅把目录完整移至 `~/worktrees/_recycle` 并解除 Git worktree 关联，彻底删除权完全交由你手动掌控。
- **不抢占 IDE 锁**：后台只读状态扫描统一设置 `GIT_OPTIONAL_LOCKS=0`。

---

## 目录结构

```text
worktree-manager/
├── CMakeLists.txt
├── LICENSE
├── README.md                        # 英文版说明文档
├── README.zh-CN.md                  # 简体中文说明文档
├── scripts/
│   └── build_app.sh                 # Release 一键编译与单测脚本
├── resources/
│   ├── AppIcon.icns                 # macOS 应用图标包
│   ├── Info.plist.in
│   ├── resources.qrc
│   ├── icons/app_icon.png
│   └── styles/                      # 浅色 / 深色 QSS 主题
├── src/
│   ├── main.cpp                     # 入口与单实例保护 (QLocalServer)
│   ├── model/Types.h                # 核心数据结构定义
│   ├── core/                        # GitRunner / RepoScanner / WorktreeService / IdeLauncher / MetadataStore
│   └── ui/                          # MainWindow / WorktreeCard / TrayManager / QuickSwitcherPopup / Dialogs
└── tests/
    └── test_worktree_core.cpp       # 基于真实临时 Git 仓库的核心测试集
```

---

## 开源协议

本项目基于 [Apache License 2.0](LICENSE) 开源。
