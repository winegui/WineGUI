#!/usr/bin/env bash
set -euo pipefail

sudo apt-get update --error-on=any
sudo apt-get install \
  build-essential cmake ninja-build git pkg-config \
  libgtkmm-4.0-dev libadwaita-1-dev nlohmann-json3-dev \
  ccache doxygen graphviz python3 rpm
