<div align="center">

<img src="resources/icons/app_icon.png" alt="Worktree Manager Icon" width="112" height="112" />

# Worktree Manager

**A native Qt 6 (C++20) macOS desktop & menu bar manager for Git worktrees across multiple projects.**

Built for IDE-first developers who juggle many repositories and parallel feature branches — zero intrusion into your repositories, 100% compatible with native Git and IDE workflows.

<p>
  <img src="https://img.shields.io/badge/Qt-6%20Widgets-41CD52?style=flat-square&logo=qt&logoColor=white" alt="Qt 6 Widgets" />
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat-square&logo=cplusplus&logoColor=white" alt="C++20" />
  <img src="https://img.shields.io/badge/Platform-macOS%2013%2B%20%7C%20Windows%2010%2F11-111827?style=flat-square&logo=qt&logoColor=white" alt="macOS and Windows" />
  <img src="https://img.shields.io/badge/Git-Native%20Worktree-F05032?style=flat-square&logo=git&logoColor=white" alt="Native Git Worktree" />
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-Apache%202.0-2563EB?style=flat-square" alt="Apache 2.0 License" /></a>
</p>

<p>
  <strong>English</strong> &nbsp;|&nbsp; <a href="README.zh-CN.md">简体中文</a>
</p>

</div>

---

## Why Worktree Manager?

When you work across a dozen repositories and run parallel features, bugfixes, reviews, or AI coding sessions inside Git worktrees, directories scatter quickly and mental context evaporates.

| Everyday Pain Point | How Worktree Manager Solves It |
| :--- | :--- |
| Worktrees scattered across disks and temp folders | Automatically discovers all repositories & linked worktrees under configured roots; new worktrees land cleanly in `~/worktrees/<repo>/<branch>` |
| Forgetting what each folder or worktree is for | Two-level notes (folder/project notes + worktree notes) and task status tags stored in local SQLite, with optional sync to `git config branch.<name>.description` |
| Multi-repo folders opened together in one IDE | Manually add any composite workspace folder; scattered worktrees inside are grouped under an expandable two-level tree with zero duplication |
| Unsure which base branch or merge state a branch has | Automatically identifies base branch (`Based on origin/develop`), local vs. remote sync (`Local Only` / `Local+Remote`), and accurate `--first-parent` merge targets |
| Fear of accidentally deleting uncommitted work | Non-destructive recycling: inspects main tree and Git submodules first, moves the folder to `~/worktrees/_recycle`, and runs `git worktree prune` |
| Heavy Electron memory overhead alongside multiple IDEs | Lightweight native C++20 + Qt 6 Widgets app with macOS menu bar quick switcher and instant IDE launch |

---

## Key Features

### 1. Multi-Project Auto-Discovery & Activity Sorting
- Scans one or more configured code roots concurrently via `QtConcurrent` with `GIT_OPTIONAL_LOCKS=0` so background scans never contend with your IDE's Git index locks.
- Sorts the sidebar by **most recently modified time** (combining uncommitted file `mtime` and latest commit timestamp) so active repositories stay at the top even before you commit.

### 2. Composite Workspace Folders & Two-Level Sidebar Tree
- Click **`+ Add Project`** in the sidebar to add any standalone Git repository or a **composite workspace folder** holding multiple repositories or scattered linked worktrees.
- Composite folders automatically absorb and deduplicate inner worktrees into an **expandable two-level tree**:
  - Click the **top-level folder** to view all contained worktrees and launch the entire folder in your IDE with one click.
  - Click a **second-level worktree** to focus on that single worktree card.

### 3. Two-Level Notes & Task Status Tracking
- **Worktree Notes & Status**: Edit task descriptions inline on every card or via sidebar right-click, assign status tags (`Active`, `Testing`, `PR Open`, `Paused`, `Cleanup`), and optionally mirror notes to `git config branch.<branch>.description`.
- **Project / Folder Notes**: Right-click any project or composite folder in the sidebar to record what that workspace is for; displays a prominent banner at the top of the card area and participates in global search (`Cmd + K`).

### 4. Accurate Git Graph & Remote Status Analysis
- **Local vs. Remote Badges**: Clearly distinguishes `Local Only` vs. `Local+Remote` (with ahead/behind counts) without being fooled by inherited upstream refs when branching off `origin/develop`.
- **Four-Tier Base Branch Detection**: Identifies each feature branch's origin (`Based on origin/develop`, `Based on release/v1.0`) via creation metadata, earliest branch `reflog`, inherited base upstream, and nearest integration-branch divergence in the commit graph.
- **False-Positive-Free Merge Badges**: Uses `--first-parent` history and branch `reflog` to detect genuine merges into integration branches (`main`, `master`, `develop`, `dev`, `release/*` and `origin/*`), distinguishing local vs. remote (`Merged into develop (Local+Remote)`) without misreporting newly branched or sibling feature branches.

### 5. IDE Integration & macOS Menu Bar Companion
- Automatically detects installed macOS IDEs (`PyCharm`, `IntelliJ IDEA`, `Zed`, `VS Code`, `Kiro`, `Cursor`, `WebStorm`, `GoLand`, `CLion`, `Qt Creator`, `Xcode`, etc.) with native app icons.
- Infers the default IDE per repository type (overridable per project), opens worktrees in one click, and provides a dropdown to switch to any other IDE, Terminal, or Finder.
- Stays resident in the macOS menu bar with a recent worktrees menu and keyboard-driven **Quick Switcher Popup**.

### 6. Clean Worktree Creation & Non-Destructive Recycle Bin
- **Smart Creation Wizard**: Clearly separates `[Remote] origin/develop` from `[Local] develop`, supports optional **`git fetch` before creation**, automatically passes `--no-track` when branching from remote refs, copies or symlinks ignored files (`.env`, `.env.local`), and optionally launches your IDE immediately.
- **Safe Recycle Workflow**: Checks both the worktree and initialized **Git submodules** for uncommitted changes or unpushed commits; moves the directory intact into a configurable recycle folder (default `~/worktrees/_recycle`) and runs `git worktree prune` — bypassing Git's submodule removal restriction and keeping files recoverable until you delete them manually.

---

## Architecture

```mermaid
flowchart LR
    subgraph UI["Qt 6 Widgets UI"]
        MW["MainWindow\nTwo-Level Tree + Cards"]
        TM["TrayManager\nMenu Bar + Quick Switcher"]
        DLG["Dialogs\nCreate / Recycle / Settings"]
    end

    subgraph Core["C++20 Core Engine (wt_core)"]
        RS["RepoScanner\nQtConcurrent + Git Graph"]
        WS["WorktreeService\nCreate / Sync / Recycle"]
        IL["IdeLauncher\nmacOS App Detection"]
        MS["MetadataStore\nLocal SQLite"]
    end

    subgraph External["Zero-Intrusion Native Layer"]
        GIT["Native git CLI\nGIT_OPTIONAL_LOCKS=0"]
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

## Quick Start

### Prerequisites

- **macOS 13+** (Apple Silicon or Intel)
- **Qt 6** (`Widgets`, `Concurrent`, `Sql`, `Network`, `Test`)
- **CMake 3.21+**, **Ninja**, **C++20 compiler**, **Git**

Install dependencies via Homebrew:

```bash
brew install qt cmake ninja
```

### Build, Test & Run

```bash
git clone https://github.com/Xusir20/worktree-manager.git
cd worktree-manager

chmod +x scripts/build_app.sh
./scripts/build_app.sh
```

The script compiles the Release bundle (`build-release/WorktreeManager.app`) and runs the full Qt Test core suite against temporary Git repositories.

Launch the app:

```bash
open build-release/WorktreeManager.app
```

> Tip: Copy `build-release/WorktreeManager.app` into `/Applications` to launch it from Spotlight or configure Login Items.

### Build, Test & Run (Windows)

**Option 1: Download Prebuilt Portable Package (Recommended)**

Open the repository's **Actions -> Build Windows Release** workflow, download the `WorktreeManager-Windows-x64` artifact, unzip it, and run `WorktreeManager.exe`.

**Option 2: Build Locally on Windows 10/11**

Prerequisites: Qt 6 (MSVC 2022 64-bit), Visual Studio Build Tools, CMake 3.21+, Ninja, Git.

Run inside a **Developer PowerShell for VS**:

```powershell
.\scripts\build_win.ps1
```

The portable output is generated under `dist-win\WorktreeManager.exe`.

---

## Keyboard Shortcuts

| Shortcut | Action |
| :--- | :--- |
| `Cmd + K` | Focus global search (matches project, branch, notes, commit, path) |
| `Cmd + N` | Open New Worktree wizard |
| `Cmd + R` | Refresh all repositories and worktrees concurrently |

---

## Privacy & Repository Safety

- **Zero files added to your business repos**: All notes, labels, manual workspace folders, and per-project IDE/sync rules are stored locally in `~/.config/worktree-manager/data.db`.
- **No silent destructive deletes**: Cleaning a worktree moves its folder to `~/worktrees/_recycle` rather than running `rm -rf`, leaving final disk cleanup under your explicit control.
- **No IDE lock contention**: Read-only Git status queries run with `GIT_OPTIONAL_LOCKS=0`.

---

## Project Layout

```text
worktree-manager/
├── CMakeLists.txt
├── LICENSE
├── README.md                        # English documentation
├── README.zh-CN.md                  # Chinese documentation
├── scripts/
│   └── build_app.sh                 # Release build + Qt Test runner
├── resources/
│   ├── AppIcon.icns                 # macOS application icon bundle
│   ├── Info.plist.in
│   ├── resources.qrc
│   ├── icons/app_icon.png
│   └── styles/                      # Light & Dark QSS themes
├── src/
│   ├── main.cpp                     # Entrypoint + single-instance IPC (QLocalServer)
│   ├── model/Types.h                # Core data models
│   ├── core/                        # GitRunner, RepoScanner, WorktreeService, IdeLauncher, MetadataStore
│   └── ui/                          # MainWindow, WorktreeCard, TrayManager, QuickSwitcherPopup, Dialogs
└── tests/
    └── test_worktree_core.cpp       # End-to-end core tests using temporary Git repositories
```

---

## License

Licensed under the [Apache License 2.0](LICENSE).
