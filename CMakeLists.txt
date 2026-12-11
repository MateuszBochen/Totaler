cmake_minimum_required(VERSION 3.16)
# Wersje mozna podac z zewnatrz (CI ustawia ja z taga, np. v0.2.0 -> 0.2.0)
if(NOT TOTALER_VERSION)
    set(TOTALER_VERSION 0.1.0)
endif()
string(REGEX MATCH "^[0-9]+(\\.[0-9]+)*" TOTALER_VERSION_NUM "${TOTALER_VERSION}")
if(NOT TOTALER_VERSION_NUM)
    message(FATAL_ERROR "Niepoprawna wersja '${TOTALER_VERSION}' - musi zaczynac sie cyfra (np. 0.2.0)")
endif()
project(totaler VERSION ${TOTALER_VERSION_NUM} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt5 5.15 REQUIRED COMPONENTS Widgets Network DBus Concurrent Qml Quick QuickWidgets)
find_package(LibArchive 3.3 REQUIRED)  # archiwa (zip, rar, 7z, tar...) - pakiet libarchive-dev

add_executable(totaler
    src/main.cpp
    src/mainwindow.cpp
    src/filepanel.cpp
    src/panelview.cpp
    src/fileops.cpp
    src/dirmodel.cpp
    src/drivemanager.cpp
    src/drivebar.cpp
    src/appfinder.cpp
    src/settingsdialog.cpp
    src/sshconnect.cpp
    src/remote.cpp
    src/searchdialog.cpp
    src/docker.cpp
    src/terminalwidget.cpp
    src/filemanager1.cpp
    src/vfs/progress.cpp
    src/vfs/vfs.cpp
    src/vfs/localfs.cpp
    src/vfs/remotefs.cpp
    src/vfs/dockerfs.cpp
    src/vfs/transfer.cpp
    src/vfs/adapters.cpp
    src/vfs/archivefs.cpp
    resources.qrc
)
target_link_libraries(totaler PRIVATE Qt5::Widgets Qt5::Network Qt5::DBus Qt5::Concurrent Qt5::Qml Qt5::Quick Qt5::QuickWidgets
                      LibArchive::LibArchive)

# ---- Tlumaczenia: translations/*.ts -> build/translations/*.qm (lrelease z qttools5-dev-tools) ----
find_program(LRELEASE_EXECUTABLE NAMES lrelease
             HINTS /usr/lib/qt5/bin /usr/lib/x86_64-linux-gnu/qt5/bin NO_DEFAULT_PATH)
find_program(LRELEASE_EXECUTABLE NAMES lrelease-qt5 lrelease)
file(GLOB TS_FILES ${CMAKE_CURRENT_SOURCE_DIR}/translations/totaler_*.ts)
set(QM_FILES)
if(LRELEASE_EXECUTABLE)
    foreach(ts ${TS_FILES})
        get_filename_component(name ${ts} NAME_WE)
        set(qm ${CMAKE_CURRENT_BINARY_DIR}/translations/${name}.qm)
        add_custom_command(OUTPUT ${qm}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/translations
            COMMAND ${LRELEASE_EXECUTABLE} -silent ${ts} -qm ${qm}
            DEPENDS ${ts} VERBATIM)
        list(APPEND QM_FILES ${qm})
    endforeach()
    add_custom_target(translations ALL DEPENDS ${QM_FILES})
else()
    message(WARNING "Brak lrelease (sudo apt install qttools5-dev-tools) - program bedzie tylko po polsku")
endif()

include(GNUInstallDirs)
install(TARGETS totaler RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES packaging/totaler.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
if(QM_FILES)
    install(FILES ${QM_FILES} DESTINATION ${CMAKE_INSTALL_DATADIR}/totaler/translations)
endif()

# Ikona: SVG (skalowalna) + PNG w typowych rozmiarach jako zapas
install(FILES packaging/icons/totaler.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
foreach(size 16 22 24 32 48 64 128 256 512)
    install(FILES packaging/icons/totaler-${size}.png
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps
            RENAME totaler.png)
endforeach()

# ---- Paczka .deb (cpack -G DEB) ----
set(CPACK_GENERATOR DEB)
set(CPACK_PACKAGE_NAME totaler)
set(CPACK_PACKAGE_VERSION ${TOTALER_VERSION})
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Dwupanelowy menedzer plikow (Qt5)")
set(CPACK_PACKAGE_CONTACT "Totaler maintainer <maintainer@example.com>")  # zmien na swoje dane
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION utils)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)   # zaleznosci (libqt5...) wykrywane automatycznie
set(CPACK_DEBIAN_PACKAGE_DEPENDS "qml-module-termwidget | qml-module-qmltermwidget, qml-module-qtquick2")  # terminal pod lista plikow
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "libqt5svg5, udisks2, sshfs, openssh-client, qttranslations5-l10n")  # ikona SVG, montowanie dyskow, SSH
include(CPack)
