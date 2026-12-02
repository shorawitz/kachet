# SPDX-FileCopyrightText: 2026 David Christensen
# SPDX-License-Identifier: GPL-3.0-or-later

# PDF work with no window: shared by the app and its tests.
add_library(kachetcore STATIC
    core/overlay.h
    core/datestamp.cpp core/datestamp.h
    core/fieldcalc.cpp core/fieldcalc.h
    core/fieldformat.cpp core/fieldformat.h
    core/incrementalsave.cpp core/incrementalsave.h
    core/pagegeometry.cpp core/pagegeometry.h
    core/overlayreader.cpp core/overlayreader.h
    core/overlaytext.cpp core/overlaytext.h
    core/overlaywriter.cpp core/overlaywriter.h
    core/qpdfbytes.h
    core/pdfinspector.cpp core/pdfinspector.h
    core/signaturelibrary.cpp core/signaturelibrary.h
)
target_include_directories(kachetcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/core)
target_link_libraries(kachetcore PUBLIC Qt6::Gui PkgConfig::QPDF PRIVATE KF6::I18n)
# qpdf reports bad input by throwing; only the core catches, so only it needs exceptions.
kde_target_enable_exceptions(kachetcore PRIVATE)

# The window, the page view and the overlay items.
add_library(kachetui STATIC
    ui/digitalsigning.cpp ui/digitalsigning.h
    ui/formfields.cpp ui/formfields.h
    ui/mainwindow.cpp ui/mainwindow.h
    ui/pageview.cpp ui/pageview.h
    ui/settingsdialog.cpp ui/settingsdialog.h
    ui/signdialog.cpp ui/signdialog.h
    ui/printing.cpp ui/printing.h
    ui/signaturepad.cpp ui/signaturepad.h
    ui/thumbnailpanel.cpp ui/thumbnailpanel.h
    ui/overlayitems.cpp ui/overlayitems.h
    ui/undocommands.cpp ui/undocommands.h
)
kconfig_add_kcfg_files(kachetui kachetsettings.kcfgc)
target_include_directories(kachetui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ui ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(kachetui PUBLIC
    kachetcore
    Qt6::Widgets
    Qt6::PrintSupport
    PkgConfig::POPPLER_QT6
    KF6::ConfigCore
    KF6::ConfigGui
    KF6::ConfigWidgets
    KF6::CoreAddons
    KF6::I18n
    KF6::WidgetsAddons
    KF6::XmlGui
)

add_executable(kachet main.cpp kachet.qrc)
target_compile_definitions(kachet PRIVATE KACHET_VERSION="${PROJECT_VERSION}")
target_link_libraries(kachet PRIVATE kachetui)

install(FILES kachet.kcfg DESTINATION ${KDE_INSTALL_KCFGDIR})
install(TARGETS kachet ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
