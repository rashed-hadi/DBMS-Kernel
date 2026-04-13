# DBMS - Database Management System
# Authro - Rashed Hadi
add_library(indexmanager skiplist.cc)
target_link_libraries(indexmanager table file)
