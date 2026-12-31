cmake_minimum_required(VERSION 3.21)
project(rsOtherBuild VERSION 3.0.0 LANGUAGES CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(rsob STATIC
  src/check.cpp src/compile_db.cpp src/json.cpp src/junit.cpp src/locate.cpp src/process.cpp
  src/report.cpp src/settings.cpp src/text.cpp src/tree.cpp src/verdict.cpp)
target_include_directories(rsob PUBLIC src)
target_compile_definitions(rsob PUBLIC RSOB_VERSION="${PROJECT_VERSION}")
target_compile_options(rsob PUBLIC -Wall -Wextra -Wpedantic -Wshadow -Wconversion)

add_executable(rsotherbuild src/main.cpp)
target_link_libraries(rsotherbuild PRIVATE rsob)
option(RSOB_STATIC "Link the program statically, so that one file runs on any distribution" OFF)
if(RSOB_STATIC)
  target_link_options(rsotherbuild PRIVATE -static)
endif()

include(GNUInstallDirs)
install(TARGETS rsotherbuild RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES LICENSE NOTICE README.md DESTINATION ${CMAKE_INSTALL_DOCDIR})

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()

# cmake --build build --target package makes the archive for a release
set(CPACK_GENERATOR TGZ)
set(CPACK_PACKAGE_FILE_NAME "rsotherbuild-${PROJECT_VERSION}-linux-${CMAKE_SYSTEM_PROCESSOR}")
set(CPACK_STRIP_FILES ON)
include(CPack)
