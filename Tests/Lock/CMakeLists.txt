# DBMS - Database Management System
# Author - Rashed Hadi
add_executable(lock_manager_test lock_manager_test.cc)
target_link_libraries(lock_manager_test gtest glog gflags gtest_main lockmanager pthread logmanager)
add_test(NAME lock_manager_test COMMAND lock_manager_test WORKING_DIRECTORY ${TEST_DATA_DIR})
add_test(NAME lock_manager_test_stress COMMAND lock_manager_test --gtest_filter=LockManager.FIFO:LockManager.DeadlockWaitDie --gtest_repeat=5 --gtest_shuffle WORKING_DIRECTORY ${TEST_DATA_DIR})
add_custom_target(lock_manager_test_custom COMMAND ${CMAKE_CTEST_COMMAND} DEPENDS lock_manager_test)
