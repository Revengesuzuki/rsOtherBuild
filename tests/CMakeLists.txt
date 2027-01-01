add_executable(unit unit.cpp)
target_link_libraries(unit PRIVATE rsob)
add_test(NAME unit COMMAND unit)

add_executable(cases cases.cpp)
target_link_libraries(cases PRIVATE rsob)
foreach(name IN ITEMS
    asserts_stay_on behind behind_not_searched behind_precompiled build_fails build_folder_in_source build_timeout ccache chain clean command_line crash cpu_flags_to_blame disk_full drop_objects fast finished_library finished_library_for_the_other folder_behind_a_link folder_in_an_argument folders_for_cmake floods hang ignored_signals json_file killed library_not_found link_as_build_folder links_in_source lto markdown modules
    missing_compiler names_of_the_other_kind no_asserts ninja_gives_up ninja_says_nothing normal_build_failures not_applied nothing_linked nothing_runs_on odd_test_names other_language other_library other_library_not_applied other_machine other_machine_emulator other_machine_hang other_machine_missing other_machine_parts other_machine_starts own_compiler own_flags_are_kept partly_applied package_registry parts_missing parts_missing_elsewhere parts_missing_leftovers parts_missing_wrong_content planted program_in_current_folder programs_in_source repeat_limit
    same_as_normal second_route separate_target tests_in_a_subfolder tests_in_two_subfolders tests_switched_off too_slow two_at_once unreadable_folder unset_member unsteady work_folder writes_elsewhere writes_to_source wrong_way_round)
  add_test(NAME case.${name} COMMAND cases $<TARGET_FILE:rsotherbuild> ${CMAKE_CURRENT_SOURCE_DIR}/project ${CMAKE_CURRENT_BINARY_DIR}/case ${name})
  set_tests_properties(case.${name} PROPERTIES TIMEOUT 600)
endforeach()
