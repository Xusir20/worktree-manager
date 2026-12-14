#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build-release"

echo "开始配置并编译 WorktreeManager (Release)..."
cmake -S "${ROOT_DIR}" -B "${BUILD_DIR}" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "${BUILD_DIR}"

echo "开始运行核心单元测试..."
ctest --test-dir "${BUILD_DIR}" --output-on-failure

APP_PATH="${BUILD_DIR}/WorktreeManager.app"
echo "构建完成: ${APP_PATH}"
echo "可直接运行: open \"${APP_PATH}\""
