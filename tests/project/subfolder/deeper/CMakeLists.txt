# ctest reaches this folder from the one above, so it is not a second place to start from.
add_executable(ok ../../ok.cpp)
add_test(NAME ok COMMAND ok)
