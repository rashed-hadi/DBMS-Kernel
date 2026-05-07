# DBMS Kernel
# Author - Rashed Hadi
add_executable(recovery_test recovery_test.cc)
target_link_libraries(recovery_test gtest glog gflags gtest_main pthread
                      recoverymanager logmanager lockmanager buffermanager file basefile table)
add_test(NAME recovery_test COMMAND recovery_test WORKING_DIRECTORY ${TEST_DATA_DIR})
add_custom_target(recovery_test_custom COMMAND ${CMAKE_CTEST_COMMAND} DEPENDS recovery_test)
