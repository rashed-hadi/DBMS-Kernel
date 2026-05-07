# DBMS - Database Management System
# Author - Rashed Hadi

add_executable(skiplist_test skiplist_test.cc)
target_link_libraries(skiplist_test gtest glog gflags gtest_main table indexmanager buffermanager pthread)
add_test(NAME skiplist_test COMMAND skiplist_test WORKING_DIRECTORY ${TEST_DATA_DIR})
add_test(NAME skiplist_test_stress COMMAND skiplist_test --gtest_filter=*Concurrent* --gtest_repeat=5 --gtest_shuffle WORKING_DIRECTORY ${TEST_DATA_DIR})
add_custom_target(skiplist_test_custom COMMAND ${CMAKE_CTEST_COMMAND} DEPENDS skiplist_test)
