# SPDX-FileCopyrightText: 2026 David Christensen
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.22)
project(kachet VERSION 0.2.0 LANGUAGES CXX)

set(QT_MIN_VERSION "6.6.0")
set(KF_MIN_VERSION "6.0.0")

find_package(ECM ${KF_MIN_VERSION} REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

include(KDEInstallDirs)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)
include(FeatureSummary)

find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Core Gui Widgets PrintSupport)
find_package(KF6 ${KF_MIN_VERSION} REQUIRED COMPONENTS
    Config
    ConfigWidgets
    CoreAddons
    I18n
    WidgetsAddons
    XmlGui
)

find_package(PkgConfig REQUIRED)
# Poppler draws the pages on screen; qpdf writes the overlays into the file.
pkg_check_modules(POPPLER_QT6 REQUIRED IMPORTED_TARGET poppler-qt6)
pkg_check_modules(QPDF REQUIRED IMPORTED_TARGET libqpdf>=11.2)

add_subdirectory(src)
if(BUILD_TESTING)
    add_subdirectory(autotests)
endif()

# Translations: po/<language>/kachet.po, compiled and installed with the app
# (po/kachet.pot is the template; scripts/extract-messages.sh writes it).
ki18n_install(po)

install(FILES io.github.shorawitz.Kachet.desktop DESTINATION ${KDE_INSTALL_APPDIR})
install(FILES io.github.shorawitz.Kachet.metainfo.xml DESTINATION ${KDE_INSTALL_METAINFODIR})

include(ECMInstallIcons)
ecm_install_icons(ICONS icons/sc-apps-io.github.shorawitz.Kachet.svg DESTINATION ${KDE_INSTALL_ICONDIR})

feature_summary(WHAT ALL INCLUDE_QUIET_PACKAGES FATAL_ON_MISSING_REQUIRED_PACKAGES)
