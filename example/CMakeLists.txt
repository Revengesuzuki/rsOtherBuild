# A small project with one mistake in it, for trying rsOtherBuild:
#   rsotherbuild example
cmake_minimum_required(VERSION 3.21)
project(example CXX)
enable_testing()

add_executable(count_words count_words.cpp)
add_test(NAME count_words COMMAND count_words)

add_executable(read_settings read_settings.cpp)
add_test(NAME read_settings COMMAND read_settings ${CMAKE_CURRENT_SOURCE_DIR}/settings.txt)
