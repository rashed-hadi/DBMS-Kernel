# DBMS - Database Management System
# Author - Rashed Hadi
add_executable(basefile_test basefile_test.cc)
target_link_libraries(basefile_test gtest glog gflags basefile pthread)
add_test(NAME basefile_test COMMAND basefile_test WORKING_DIRECTORY ${TEST_DATA_DIR})
add_test(NAME basefile_test_stress COMMAND basefile_test --gtest_filter=*Concurrent*:*MultiThread* --gtest_repeat=5 --gtest_shuffle WORKING_DIRECTORY ${TEST_DATA_DIR})
add_custom_target(basefile_test_custom COMMAND ${CMAKE_CTEST_COMMAND} DEPENDS basefile_test)

add_executable(file_test file_test.cc)
target_link_libraries(file_test gtest glog gflags basefile file pthread)
add_test(NAME file_test COMMAND file_test WORKING_DIRECTORY ${TEST_DATA_DIR})
add_test(NAME file_test_stress COMMAND file_test --gtest_filter=*Concurrent*:*MultiThread* --gtest_repeat=5 --gtest_shuffle WORKING_DIRECTORY ${TEST_DATA_DIR})
add_custom_target(file_test_custom COMMAND ${CMAKE_CTEST_COMMAND} DEPENDS file_test)

add_executable(buffer_manager_test buffer_manager_test.cc)
target_link_libraries(buffer_manager_test gtest glog gflags buffermanager file table)
add_test(NAME buffer_manager_test COMMAND buffer_manager_test WORKING_DIRECTORY ${TEST_DATA_DIR})
add_test(NAME buffer_manager_test_stress COMMAND buffer_manager_test --gtest_filter=*Concurrent* --gtest_repeat=5 --gtest_shuffle WORKING_DIRECTORY ${TEST_DATA_DIR})
add_custom_target(buffer_manager_test_custom COMMAND ${CMAKE_CTEST_COMMAND} DEPENDS buffer_manager_test)

add_executable(table_test table_test.cc)
target_link_libraries(table_test gtest glog gflags buffermanager file table)
add_test(NAME table_test COMMAND table_test WORKING_DIRECTORY ${TEST_DATA_DIR})
add_test(NAME table_test_stress COMMAND table_test --gtest_filter=*Concurrent* --gtest_repeat=5 --gtest_shuffle WORKING_DIRECTORY ${TEST_DATA_DIR})
add_custom_target(table_test_custom COMMAND ${CMAKE_CTEST_COMMAND} DEPENDS table_test)

add_executable(page_test page_test.cc)
target_link_libraries(page_test gtest glog file)
add_test(NAME page_test COMMAND page_test WORKING_DIRECTORY ${TEST_DATA_DIR})
