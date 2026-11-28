cmake_minimum_required(VERSION 3.16)
set(FILMSCAN_VERSION "1.0.0" CACHE STRING "Version number (x.y.z)")
set(FILMSCAN_BUNDLED_SCANIMAGE "" CACHE FILEPATH
    "scanimage binary from sane/build-sane.sh to ship with the application (optional)")

project(FilmScan VERSION ${FILMSCAN_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets Concurrent)
find_package(Threads REQUIRED)

add_executable(filmscan
    src/main.cpp
    src/mainwindow.cpp src/mainwindow.h
    src/previewwidget.cpp src/previewwidget.h
    src/scanner.cpp src/scanner.h
    src/imageio.cpp src/imageio.h
    src/processing.cpp src/processing.h
)

target_link_libraries(filmscan PRIVATE Qt6::Widgets Qt6::Concurrent Threads::Threads)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(filmscan PRIVATE -Wall -Wextra)
endif()

include(GNUInstallDirs)
install(TARGETS filmscan RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(UNIX AND NOT APPLE)
    install(FILES linux/filmscan.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    if(FILMSCAN_BUNDLED_SCANIMAGE)
        # The application looks for <prefix>/libexec/filmscan/scanimage first.
        install(PROGRAMS ${FILMSCAN_BUNDLED_SCANIMAGE}
                DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/filmscan RENAME scanimage)
        install(FILES linux/60-filmscan-pieusb.rules DESTINATION lib/udev/rules.d)
    endif()
endif()

# Debian package: cmake --build build && (cd build && cpack)
set(CPACK_GENERATOR DEB)
set(CPACK_PACKAGE_NAME filmscan)
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_CONTACT "FilmScan contributors")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Film scanning application for the Reflecta ProScan 7200")
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION graphics)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DEPENDS "qt6-image-formats-plugins")
include(CPack)
