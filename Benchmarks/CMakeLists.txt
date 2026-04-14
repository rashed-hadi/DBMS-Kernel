# DBMS - Database Management System
# Author - Rashed Hadi

add_library(perf perf.cc)
add_executable(skip_locked_bench skip_locked_bench.cc)
target_link_libraries(skip_locked_bench gtest glog gflags perf buffermanager indexmanager lockmanager logmanager)

