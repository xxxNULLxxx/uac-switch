add_executable(flow_tests flow_tests.cpp)
add_test(NAME status_and_review COMMAND flow_tests)

add_executable(placement_tests placement_tests.cpp ../src/placement.cpp)
target_link_libraries(placement_tests PRIVATE user32)
add_test(NAME badge_placement COMMAND placement_tests)

# Compile out the production write entry point. The test owns one volatile
# user key and verifies that unrelated values survive every attempted write.
add_executable(policy_tests policy_tests.cpp ../src/policy.cpp)
target_compile_definitions(policy_tests PRIVATE POLICY_TESTS)
target_link_libraries(policy_tests PRIVATE advapi32)
add_test(NAME policy_validation COMMAND policy_tests)

# The dispatch harness includes the window procedures with a simulated OS.
add_executable(dispatch_tests dispatch_tests.cpp ${ui_sources})
use_app_resources(dispatch_tests)
target_compile_options(dispatch_tests PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/wd4505>")
target_link_libraries(dispatch_tests PRIVATE ${ui_libraries})
add_test(NAME confirmation_and_cancellation COMMAND dispatch_tests)
