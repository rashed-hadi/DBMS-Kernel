# DBMS - Database Management System
# Author - Rashed Hadi
add_executable(log_manager_test log_manager_test.cc)
target_link_libraries(log_manager_test gtest glog gflags gtest_main pthread logmanager lockmanager)
add_test(NAME log_manager_test COMMAND log_manager_test WORKING_DIRECTORY ${TEST_DATA_DIR})
add_test(NAME log_manager_test_stress COMMAND log_manager_test --gtest_filter=*MultiThread* --gtest_repeat=5 --gtest_shuffle WORKING_DIRECTORY ${TEST_DATA_DIR})
add_custom_target(log_manager_test_custom COMMAND ${CMAKE_CTEST_COMMAND} DEPENDS log_manager_test)
