# SPDX-FileCopyrightText: 2026 David Christensen
# SPDX-License-Identifier: GPL-3.0-or-later

include(ECMAddTests)
find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Test)

ecm_add_tests(
    datestamptest.cpp
    fieldcalctest.cpp
    pagegeometrytest.cpp
    signaturelibrarytest.cpp
    LINK_LIBRARIES kachetcore Qt6::Test
)

# Acrobat's field formats, and the messages about them.
ecm_add_tests(
    fieldformattest.cpp
    LINK_LIBRARIES kachetcore KF6::I18n Qt6::Test
)

# Checks the written PDF by drawing it with Poppler, the way a viewer would.
ecm_add_tests(
    incrementalsavetest.cpp
    overlayreadertest.cpp
    overlaywritertest.cpp
    LINK_LIBRARIES kachetcore PkgConfig::POPPLER_QT6 Qt6::Test
)

# The editor's text and the saved PDF's text must line up.
ecm_add_tests(
    wysiwygtest.cpp
    LINK_LIBRARIES kachetui Qt6::Test
)

ecm_add_tests(
    signaturepadtest.cpp
    thumbnailtest.cpp
    undotest.cpp
    LINK_LIBRARIES kachetui Qt6::Test
)

# The window, with its real actions and shortcuts.
ecm_add_test(mainwindowtest.cpp
    ${CMAKE_SOURCE_DIR}/src/kachet.qrc
    TEST_NAME mainwindowtest
    LINK_LIBRARIES kachetui PkgConfig::QPDF Qt6::Test
)

# Forms with their own fill-in fields; the fixture builds one with qpdf.
ecm_add_test(formfieldtest.cpp
    ${CMAKE_SOURCE_DIR}/src/kachet.qrc
    TEST_NAME formfieldtest
    LINK_LIBRARIES kachetui PkgConfig::QPDF Qt6::Test
)

ecm_add_tests(
    settingstest.cpp
    printtest.cpp
    LINK_LIBRARIES kachetui Qt6::Test
)

# Fields with Acrobat's formats and checks: numbers, dates, ranges, required.
ecm_add_test(fieldvalidationtest.cpp
    ${CMAKE_SOURCE_DIR}/src/kachet.qrc
    TEST_NAME fieldvalidationtest
    LINK_LIBRARIES kachetui PkgConfig::QPDF Qt6::Test
)

# Calculated fields: totals worked out as the form is filled in.
ecm_add_test(fieldcalculationtest.cpp
    ${CMAKE_SOURCE_DIR}/src/kachet.qrc
    TEST_NAME fieldcalculationtest
    LINK_LIBRARIES kachetui PkgConfig::QPDF Qt6::Test
)

# Real signatures, with a certificate made in a throwaway GnuPG home.
ecm_add_tests(
    digitalsigningtest.cpp
    LINK_LIBRARIES kachetui PkgConfig::QPDF Qt6::Test
)

ecm_add_test(signflowtest.cpp
    ${CMAKE_SOURCE_DIR}/src/kachet.qrc
    TEST_NAME signflowtest
    LINK_LIBRARIES kachetui PkgConfig::QPDF Qt6::Test
)

# A translation is loaded, for text in the code and in the menu file.
ecm_add_test(translationtest.cpp
    ${CMAKE_SOURCE_DIR}/src/kachet.qrc
    TEST_NAME translationtest
    LINK_LIBRARIES kachetui Qt6::Test
)

# Every test runs off-screen: no window ever opens on the desktop, whoever runs ctest.
get_property(KACHET_TESTS DIRECTORY PROPERTY TESTS)
set_tests_properties(${KACHET_TESTS} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Not a test: makes the screenshots in docs/screenshots from made-up documents.
#   build/bin/kachet-screenshots docs/screenshots
add_executable(kachet-screenshots screenshots.cpp ${CMAKE_SOURCE_DIR}/src/kachet.qrc)
target_link_libraries(kachet-screenshots kachetui PkgConfig::QPDF Qt6::Test)
target_compile_definitions(kachet-screenshots PRIVATE KACHET_VERSION="${PROJECT_VERSION}")
