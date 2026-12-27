# Testing is switched on here and not in the top folder, so ctest sees nothing from there.
enable_testing()
add_executable(sign ../sign.cpp)
add_test(NAME sign COMMAND sign)
add_subdirectory(deeper)
