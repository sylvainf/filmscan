cmake_minimum_required(VERSION 3.16)
project(FilmScan VERSION 1.0 LANGUAGES CXX)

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
endif()
