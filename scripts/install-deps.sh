#!/usr/bin/env bash
# Installs everything needed to build Kachet on Ubuntu 26.04 (KDE Plasma 6 / KF6).
set -euo pipefail
sudo -v || exit 1
sudo apt-get update
sudo apt-get install -y \
  cmake ninja-build g++ gettext extra-cmake-modules \
  qt6-base-dev \
  libkf6coreaddons-dev libkf6i18n-dev libkf6xmlgui-dev libkf6configwidgets-dev libkf6widgetsaddons-dev \
  libpoppler-qt6-dev libqpdf-dev \
  fonts-urw-base35 fonts-liberation
echo "Done. Kachet build dependencies are installed."
